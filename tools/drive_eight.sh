#!/usr/bin/env bash
# drive_eight.sh -- play a game out to the 8 and exercise the s15 call gate.
#
# NOT part of the smoke, and the reason it exists is the finding: the smoke
# drives six turns and stops, so the endgame -- the one place in 8-ball where
# NOT calling is a loss rather than a passed turn -- has never been visited by
# any automated channel. The gate shipped correct and unreachable-by-test until
# something played a whole game.
#
# TWO PHASES, because the first version pressed Space after every opponent turn
# and that WAS the slowdown: each press took a real human turn at whatever aim
# was left over, which fouled constantly and stretched a 16-turn game to 48.
# Phase 1 lets the opponent play cleanly and watches the log; phase 2 starts
# only once a group is off the table.
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DISP=":99"
export PYTHONDONTWRITEBYTECODE=1

pkill -f 'build/slate' 2>/dev/null
pkill Xvfb 2>/dev/null
sleep 1
setsid nohup Xvfb "$DISP" -screen 0 1400x900x24 >/tmp/xvfb2.log 2>&1 </dev/null &
sleep 2
export DISPLAY="$DISP"
export SLATE_PRACTICE=1   # open on the practice table, as these steps expect
export SLATE_DETAILS=1    # and with the readout drawn, as the render checks assume
export SLATE_MATCH=/tmp/slate-eight/match.slate
# ── s18: THE ORACLE, FOR THE SAME REASON tools/smoke.sh USES IT ──────────────
# Fixing the cumulative-log bug below was necessary and NOT sufficient: with
# the loop no longer wedging, forty turns of a CLUB player still never cleared
# a group, so the endgame stayed unreachable and the failure just changed its
# reason. A club player misses about 40% of its called pots, and seven balls at
# that rate is a longer game than this harness has turns for.
#
# s15 got 3/3 here against a player that fouled every break -- games ran long,
# and long games clear groups. s16 fixed the break; the games got shorter and
# sharper and this stopped working. The player this script needs is the one
# that finishes, and that is the instrument s14 kept for exactly this.
export SLATE_DIFFICULTY=perfect

# s21: this script drives both seats with Ctrl+T and counts recorded turns, so
# the shipped auto-play default would put presses onto a moving table. Off for
# the harness only -- see tools/smoke.sh for the full argument.
export SLATE_AUTO_OPPONENT=0
rm -rf /tmp/slate-eight
setsid nohup "$ROOT/build/slate" >/tmp/eight.log 2>&1 </dev/null &
sleep 5
WIN=$(xdotool search --name "Slate" | tail -1)
[ -n "$WIN" ] || { echo "FAIL: no window"; exit 1; }

turns() { grep -ac 'turn [0-9]* recorded' /tmp/eight.log; }

# ── s18: COUNT, DO NOT MATCH. THE LOG IS CUMULATIVE. ─────────────────────────
# What stood here was `grep -aq 'GAME -- player' /tmp/eight.log`, and it was a
# CHECK THAT COULD NOT STOP FIRING. The log is never truncated between games,
# so the first game to end legitimately -- an early 8 at turn 4, which s16's
# legal break made common -- put that string in the file FOREVER. Every
# iteration afterwards read it, declared the game over and pressed New game:
# forty iterations, forty breaks, nothing else.
#
# It is the sibling of a check that cannot fail. `on_the_eight()` twenty lines
# above got this right and always has -- it resets its block on each `event(s)`
# line, so it reads only the LAST turn. One function in this file was written
# carefully about staleness and the one beside it was not.
#
# The cure is a BASELINE, re-taken whenever a new game is started, so only an
# INCREASE is this game ending. Same shape as every other `*_BEFORE` counter in
# tools/smoke.sh, which is where the pattern was already established.
games() { grep -ac 'GAME -- player' /tmp/eight.log; }

# A GROUP IS CLEARED WHEN ITS SEVEN BALLS ARE ALL OFF THE TABLE, and the app
# already publishes exactly that every turn -- `final ball N ON|POCKETED` for
# all sixteen. Reading the state out of the app's own published lines rather
# than inferring it from the narrative is verify_render.py's discipline:
# recover it from what the app said, never from a second model of the game.
on_the_eight() {
    python3 - <<'PYEOF'
import re, sys
block = {}
for line in open('/tmp/eight.log', errors='ignore'):
    m = re.search(r'final ball (\d+) (ON|POCKETED)', line)
    if m:
        block[int(m.group(1))] = m.group(2)
    elif 'event(s)' in line:
        block = {}
if not block:
    sys.exit(1)
solids  = [b for b in range(1, 8)  if block.get(b) == 'ON']
stripes = [b for b in range(9, 16) if block.get(b) == 'ON']
sys.exit(0 if (not solids or not stripes) else 1)
PYEOF
}

xdotool key --window "$WIN" ctrl+g >/dev/null 2>&1
sleep 2

echo "=== phase 1: the opponent plays until a group is off the table ==="
CLEARED=0
GAMES=$(games)
for I in $(seq 1 40); do
    BEFORE=$(turns)
    xdotool key --window "$WIN" ctrl+t >/dev/null 2>&1
    for W in $(seq 1 90); do
        sleep 0.3
        [ "$(turns)" -gt "$BEFORE" ] && break
    done
    if on_the_eight; then
        echo "  a group is clear after $I turn(s)"
        CLEARED=1
        break
    fi
    if [ "$(games)" -gt "$GAMES" ]; then
        echo "  (game ended at turn $I without a group clearing -- new game)"
        xdotool key --window "$WIN" ctrl+g >/dev/null 2>&1
        sleep 2
        GAMES=$(games)
    fi
done
[ "$CLEARED" = 1 ] || { echo "NOT REACHED in 40 turns"; exit 1; }

echo "=== phase 2: the human fire verb, on the 8 ==="
FAILED=0
GATED=0
for I in $(seq 1 8); do
    xdotool key space >/dev/null 2>&1
    sleep 2
    if grep -aq 'the 8 needs a called pocket' /tmp/eight.log; then GATED=1; break; fi
    BEFORE=$(turns)
    xdotool key --window "$WIN" ctrl+t >/dev/null 2>&1
    for W in $(seq 1 90); do
        sleep 0.3
        [ "$(turns)" -gt "$BEFORE" ] && break
    done
done

if [ "$GATED" = 1 ]; then
    echo "  ok    the gate refused an uncalled 8"
    grep -a 'refused -- the 8' /tmp/eight.log | tail -1 | sed 's/.*refused/        refused/' | cut -c1-90
else
    echo "  FAIL: the 8 was reachable and fire never demanded a pocket"
    FAILED=1
fi

# NAMING THE POCKET MUST OPEN IT. This half failed on the first run: the gate
# fired, the message said press Ctrl+K, and Ctrl+K built `call: -1 into pocket
# 0` because it named its ball from the PREVIEW's first contact and nothing was
# aimed at anything. An instruction pointing at a control that cannot satisfy it
# is worse than no instruction, so this half is asserted and not assumed.
xdotool key --window "$WIN" ctrl+k >/dev/null 2>&1
sleep 1
CALL=$(grep -a 'call: [0-9-]* into pocket' /tmp/eight.log | tail -1)
echo "        $(echo "$CALL" | sed 's/.*call:/call:/')"
case "$CALL" in
    *"call: 8 into pocket"*) echo "  ok    Ctrl+K named the 8" ;;
    *) echo "  FAIL: Ctrl+K did not name the 8"; FAILED=1 ;;
esac

FIRES=$(grep -ac 'fire: power' /tmp/eight.log)
xdotool key space >/dev/null 2>&1
sleep 4
if [ "$(grep -ac 'fire: power' /tmp/eight.log)" -gt "$FIRES" ]; then
    echo "  ok    the gate opened once a pocket was named"
    grep -a 'fire: power' /tmp/eight.log | tail -1 | sed 's/.*fire:/        fire:/' | cut -c1-80
else
    echo "  FAIL: naming a pocket did not open the gate"
    grep -a 'fire: refused' /tmp/eight.log | tail -1 | sed 's/.*refused/        refused/' | cut -c1-90
    FAILED=1
fi

pkill -f 'build/slate' 2>/dev/null
pkill Xvfb 2>/dev/null
exit $FAILED
