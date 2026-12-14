#!/usr/bin/env bash
# smoke.sh -- build, selftest, launch headless, drive every shot, verify pixels.
#
# REBUILT IN s6, alongside tools/verify_render.py, after four sessions of the
# tools/ directory failing to arrive in the zip. Checked in so it stops being
# rewritten from memory every time.
#
# THE THIRD CHANNEL. This is stronger than the trace alone and weaker than
# Scott on real hardware (RULES: "Claude builds, Scott accepts"). It catches
# startup crashes, dead actions, silent no-ops, and -- via verify_render.py --
# any disagreement between what the solver computed and what Cairo actually
# put in the framebuffer. It does NOT constitute acceptance.
#
# Deps: xvfb x11-utils xdotool imagemagick python3-pil
set -u

# ANCHORED TO THIS FILE, NOT TO CWD -- same discipline as build.sh, and for the
# same reason: two cwd-relative paths once produced a complete orphan build
# tree beside the project that nobody looked in for two handoffs.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DISP=":99"
FAILED=0

step() { printf '\n=== %s ===\n' "$1"; }

# WHY THIS LINE EXISTS: `tools/__pycache__/` was recorded as deleted in s8, and
# again in s10, and was still in the s11 zip. Nobody failed to delete it -- THIS
# SCRIPT RECREATES IT, every run, the moment python imports verify_render. It is
# in .gitignore, so git never mentioned it and the deletion looked permanent
# while the file kept coming back. Ignored is not deleted, and a thing that
# regenerates has to be stopped at the source rather than removed again.
export PYTHONDONTWRITEBYTECODE=1

step "build"
"$ROOT/build.sh" >/tmp/smoke_build.log 2>&1 || { tail -30 /tmp/smoke_build.log; exit 1; }
tail -1 /tmp/smoke_build.log

step "selftest"
"$ROOT/build/slate_selftest" | tail -3 || FAILED=1

if [ ! -x "$ROOT/build/slate" ]; then
    echo "app target not built (no gtkmm?) -- core checks done, skipping the view"
    exit $FAILED
fi

step "headless launch"
pkill -f 'build/slate' 2>/dev/null
pkill Xvfb 2>/dev/null
sleep 1
setsid nohup Xvfb "$DISP" -screen 0 1400x900x24 >/tmp/xvfb.log 2>&1 </dev/null &
sleep 2
export DISPLAY="$DISP"
export SLATE_PRACTICE=1   # open on the practice table, as these steps expect
export SLATE_DETAILS=1    # and with the readout drawn, as the render checks assume
# WHERE THE MATCH FILE GOES. Set before launch, and under /tmp on purpose: the
# app resolves this path and refuses anything outside $HOME or $TMPDIR (CANON:
# path containment), so a harness that pointed it at /etc would silently get
# the default instead -- which is the behaviour, and is why the step below
# asserts the file it READ rather than the path it asked for.
export SLATE_MATCH=/tmp/slate-smoke/match.slate
# ── s18: DRIVE THE ORACLE, NOT A COIN FLIP ───────────────────────────────────
# The opponent step below asserts the join between "the player planned a pot"
# and "the narrative says a ball dropped". At the default `club` the opponent
# misses about 40% of its called pots, so over the two or three turns this
# harness drives, that assertion is a COIN FLIP WEARING AN ASSERTION'S CLOTHES.
# It passed for a session because the turn ORDER happened to contain a made
# pot, and s16's continuation fix -- a correct change in a different module --
# changed who stays at the table, which changed the order, which turned it red.
#
# The question behind the check is a real one and worth keeping. It is only
# structurally capable of failing FOR THE RIGHT REASON under Perfect, which
# s14 keeps as the test instrument that proves the search works. So the harness
# asks for the instrument by name.
#
# Note what this does NOT do: it does not weaken the assertion to match the
# player. s16's rule is that when a check goes red for a reason outside its
# subject, the first question is what it was measuring -- and the answer here
# was "the opponent's tremor", not "the seam between the planner and the
# adjudicator". Setting the tremor to zero is what puts the subject back.
export SLATE_DIFFICULTY=perfect

# ── s21: AND THE OPPONENT DOES NOT PLAY ITSELF WHILE A SCRIPT IS DRIVING ─────
# The shipped default is auto-play ON: seat 2 is the machine's and it takes its
# own turn off the end of a shot. This harness drives BOTH seats through
# Ctrl+T and grades on the turn counter, so an opponent moving on its own puts
# a press onto a moving table and the count stops meaning what the steps below
# read it as. The switch is for the script; the player keeps the default.
export SLATE_AUTO_OPPONENT=0
rm -rf /tmp/slate-smoke
setsid nohup "$ROOT/build/slate" >/tmp/slate.log 2>&1 </dev/null &
sleep 5
WIN=$(xdotool search --name "Slate" | tail -1)
[ -n "$WIN" ] || { echo "FAIL: no window"; exit 1; }
grep -a 'registered' /tmp/slate.log | tail -1

# THE INSTRUMENT MUST BE THE ONE WE ASKED FOR. Exporting SLATE_DIFFICULTY and
# not checking that it took would leave the opponent step passing or failing on
# a tremor the harness believes it removed -- an assertion resting on an
# assumption about a control surface, which is the same nothing as an assertion
# that is not there. The app publishes the level it started at; this reads it.
if grep -a 'difficulty:' /tmp/slate.log | tail -1 | grep -q 'perfect'; then
    grep -a 'difficulty:' /tmp/slate.log | tail -1 | sed 's/.*difficulty: /  ok    difficulty: /'
else
    echo "  FAIL: SLATE_DIFFICULTY=perfect did not reach the opponent"
    FAILED=1
fi

# s21: SAME ARGUMENT, SAME CHECK. Exporting the off-switch and not verifying it
# took would leave every turn-counting step below resting on an assumption
# about a control surface -- which is the same nothing as no assertion at all.
# The app publishes the state it started in; this reads it.
if grep -a 'auto-play' /tmp/slate.log | tail -1 | grep -q 'OFF'; then
    echo "  ok    opponent: auto-play OFF (the script drives both seats)"
else
    echo "  FAIL: SLATE_AUTO_OPPONENT=0 did not reach the view"
    FAILED=1
fi

# Window geometry once, up front: the cue step needs it to aim.
eval "$(xdotool getwindowgeometry --shell "$WIN")"

step "drive the cue -- Ctrl to aim, then fire by KEY"
# REWRITTEN IN s13, and the rewrite is the milestone. Until now this step
# pressed button 1 on the cloth, dragged four times along the aim line and let
# go, because a strike was reachable ONLY as a pointer gesture. That made the
# harness hold a second copy of the window layout -- the exact thing s9 and s10
# each broke on, twice, when a new row re-seated every widget.
#
# The gesture is gone. Aim is Ctrl + motion, power is a slider, and the shot is
# `win.fire` on Space. So the harness moves the pointer WITH THE MODIFIER to
# choose a line, and then says the verb's NAME. A key is an address; a pixel is
# a guess about where an address is drawn.
#
# The three-channel rule is still why the step exists: the suite asserts every
# mapping in cue::Aim without a screen, and cannot tell you the controller is
# wired to the widget at all. A dead action is the "trace green, nothing
# happened" case the working rules name.
AIM_X=$((WIDTH * 62 / 100))
AIM_Y=$((HEIGHT * 38 / 100))
xdotool keydown ctrl >/dev/null 2>&1
xdotool mousemove --window "$WIN" "$AIM_X" "$AIM_Y" >/dev/null 2>&1
sleep 1
xdotool keyup ctrl >/dev/null 2>&1

# THE AIM MUST SURVIVE THE MODIFIER BEING RELEASED. A player aims, lets go of
# Ctrl, and reaches for Space; if the aim reverted or the cue vanished in
# between, the shot they take is not the shot they set up. Two assertions, not
# one -- that a line was chosen, and that it was still there to fire.
AIMED=$(grep -a 'fire: power' /tmp/slate.log | tail -1)
xdotool mousemove --window "$WIN" $((WIDTH / 2)) $((HEIGHT * 9 / 10)) >/dev/null 2>&1
sleep 0.5

xdotool key space >/dev/null 2>&1
sleep 6
if grep -aq 'strike:' /tmp/slate.log; then
    grep -a 'strike:' /tmp/slate.log | tail -1 | sed 's/.*strike: /  struck: /' | cut -c1-78
    grep -a 'fire: power' /tmp/slate.log | tail -1 | sed 's/.*fire: /  ok    fire: /' | cut -c1-78
else
    echo "  FAIL: Space did not produce a strike"
    FAILED=1
fi

# WHAT THIS MEASURES SEPARATELY: that the pointer does NOT aim without the
# modifier. This is the whole of the report that opened s13 -- with the aim
# tracking every motion there was never a moment at which a player had CHOSEN a
# line. Moving the pointer bare across the cloth must change nothing, and the
# way to see that is that the aim the next fire reports is the aim that was set
# under Ctrl, not the one the last mousemove would imply.
AIM_BEFORE=$(grep -a 'fire: power' /tmp/slate.log | tail -1 | sed 's/.*aim //')
xdotool mousemove --window "$WIN" $((WIDTH * 20 / 100)) $((HEIGHT * 80 / 100)) >/dev/null 2>&1
sleep 0.5
xdotool key space >/dev/null 2>&1
sleep 6
AIM_AFTER=$(grep -a 'fire: power' /tmp/slate.log | tail -1 | sed 's/.*aim //')
if [ -n "$AIM_BEFORE" ] && [ "$AIM_BEFORE" = "$AIM_AFTER" ]; then
    echo "  ok    a bare pointer move did not re-aim: $AIM_AFTER"
else
    echo "  FAIL: the pointer aimed without Ctrl ($AIM_BEFORE -> $AIM_AFTER)"
    FAILED=1
fi

step "drive the ball-face widget -- the third control"
# The tip is the one control that is not about the table, and this is the only
# check that it reaches the STRIKE rather than merely repainting a circle. It
# places the tip high on the face, takes a shot, and asserts that the vert the
# strike carries is the clamped follow the face was asked for -- so the two
# sign conventions, the miscue clamp, the signal wiring and the fire path are
# all in one assertion. The suite proves the arithmetic; only this can prove
# the arithmetic is CONNECTED.
# THE ADDRESS IS COMPUTED, NOT GUESSED -- s10.
#
# This used to be `TIP_X=76; TIP_Y=$((HEIGHT - 125))`, and it worked for one
# session. s10 added a row to the shell's body, every widget re-seated, and the
# click meant for the top of the face landed below its centre: a correct build
# reported "that is not follow". That is s9's button bug a second time, one
# session later, from the same kind of edit -- which is what promotes it from a
# banked observation to a rule. A KEY IS AN ADDRESS; A PIXEL IS A GUESS ABOUT
# WHERE AN ADDRESS IS DRAWN, and a widget that cannot be addressed by key must
# PUBLISH where it is instead of being guessed at.
GEOM=$(grep -a 'tip: geometry' /tmp/slate.log | tail -1)
if [ -z "$GEOM" ]; then
    echo "  FAIL: the tip widget published no geometry"
    FAILED=1
    TIP_CX=76; TIP_CY=$((HEIGHT - 125)); TIP_R=40
else
    TIP_CX=$(echo "$GEOM" | sed -n 's/.*centre \([0-9.]*\) \([0-9.]*\) r \([0-9.]*\).*/\1/p' | cut -d. -f1)
    TIP_CY=$(echo "$GEOM" | sed -n 's/.*centre \([0-9.]*\) \([0-9.]*\) r \([0-9.]*\).*/\2/p' | cut -d. -f1)
    TIP_R=$(echo  "$GEOM" | sed -n 's/.*centre \([0-9.]*\) \([0-9.]*\) r \([0-9.]*\).*/\3/p' | cut -d. -f1)
    echo "  face published at ($TIP_CX, $TIP_CY) r $TIP_R"
fi

# WHAT THIS MEASURES: the OFFSET between the coordinates a script clicks in
# (xdotool's, relative to the X window) and the coordinates the app draws in
# (GTK's, relative to the root widget). They differ by the client-side
# decoration inset, and the honest way to handle a constant nobody published is
# to MEASURE it rather than to hardcode it: click the published centre, read
# back the face coordinate that produced, and the difference is the inset.
#
# This is verify_render.py's discipline applied to input instead of output --
# that harness recovers the viewport mapping from a rendered frame rather than
# assuming it. A calibration derived from the app's own numbers is not a guess;
# a number typed into the script is.
xdotool mousemove --window "$WIN" "$TIP_CX" "$TIP_CY" click 1 >/dev/null 2>&1
sleep 1
CAL=$(python3 - "$(grep -a 'tip: face' /tmp/slate.log | tail -1)" "$TIP_R" <<'PYEOF'
import re, sys
m = re.search(r'fx (-?[0-9.eE+]+) fy (-?[0-9.eE+]+)', sys.argv[1])
if not m:
    print("ERR the face centre click reported nothing")
    raise SystemExit(0)
fx, fy, r = float(m.group(1)), float(m.group(2)), float(sys.argv[2])
dx, dy = -fx * r, -fy * r          # push the click back onto the centre
if abs(dx) > 20 or abs(dy) > 20:
    print(f"ERR clicking the published centre landed {dx:+.0f},{dy:+.0f} px away "
          f"-- too far to be a decoration inset")
    raise SystemExit(0)
print(f"OK {round(dx)} {round(dy)}")
PYEOF
)
set -- $CAL
if [ "$1" != "OK" ]; then
    shift; echo "  FAIL: $*"; FAILED=1
    TIP_OX=0; TIP_OY=0
else
    TIP_OX=$2; TIP_OY=$3
    echo "  ok    window-to-widget inset measured at ($TIP_OX, $TIP_OY) px"
fi

# Deliberately well outside the miscue circle, so this one click exercises the
# mapping AND the clamp: the head must project it onto the limit rather than
# producing a strike whose outcome the physics does not model. Computed from
# the published radius and the measured inset, so it stays high on the face
# whatever the widget's allocation turns out to be.
# 0.9 of the radius above centre: outside the miscue limit (0.5 R) so the clamp
# is exercised, and inside the widget's own allocation so the click actually
# reaches it. The first version of this line used 1.5 R, which is off the top
# of the widget -- the click landed on a sibling, the face reported nothing,
# and the comparison below silently used the STALE centre-click line and
# passed. A check that reads a stale value is worse than one that fails, so the
# assertion pair below now measures the address and the mapping separately.
TIP_WANT_FY="-0.9"
xdotool mousemove --window "$WIN" $((TIP_CX + TIP_OX)) \
        $((TIP_CY + TIP_OY - TIP_R * 9 / 10)) click 1 >/dev/null 2>&1
sleep 1

# BACK TO THE KNOWN TABLE FIRST. The previous step left the balls wherever the
# shot put them, and a backswing is a direction, not a distance -- dragging left
# from an arbitrary arrangement can be a push forward through the ball, which
# correctly fires nothing. Reset re-racks and logs that it did, so the harness
# stands on a table it can name. The tip offset deliberately SURVIVES the reset:
# racking the balls is not the player putting their chalk down.
RESETS_BEFORE=$(grep -ac 'reset: table re-racked' /tmp/slate.log)
xdotool key --window "$WIN" ctrl+r >/dev/null 2>&1
sleep 1
[ "$(grep -ac 'reset: table re-racked' /tmp/slate.log)" -gt "$RESETS_BEFORE" ] \
    || { echo "  FAIL: ctrl+r did not reset the table"; FAILED=1; }

# s13: aim under Ctrl, fire by name. No drag, no pixel guess about where a
# shot lives.
xdotool keydown ctrl >/dev/null 2>&1
xdotool mousemove --window "$WIN" "$AIM_X" "$AIM_Y" >/dev/null 2>&1
sleep 1
xdotool keyup ctrl >/dev/null 2>&1
xdotool key space >/dev/null 2>&1
sleep 6
# WHAT THIS MEASURES, in words, before it is written: that the face coordinate
# the widget REPORTED becomes the tip offset the STRIKE carries -- both sign
# conventions, the miscue clamp, the signal wiring and the fire path, in one
# comparison. NOT a number the harness guessed.
#
# The first two versions of this check did guess, and both failed on correct
# strikes: the widget's allocated width is wider than its content width, so the
# face centre and radius are not where a script can assume. So the widget now
# PUBLISHES its face, exactly as TableView publishes the pocket geometry for
# verify_pockets.py, and the harness computes what the click must produce.
STRIKE=$(grep -a 'strike:' /tmp/slate.log | tail -1)
FACE=$(grep -a 'tip: face' /tmp/slate.log | tail -1)
python3 - "$STRIKE" "$FACE" "$TIP_WANT_FY" <<'EOF' || FAILED=1
import math, re, sys
strike, face, want_fy = sys.argv[1], sys.argv[2], float(sys.argv[3])
def grab(text, key):
    m = re.search(r'\b' + key + r' (-?[0-9.eE+]+)', text)
    return float(m.group(1)) if m else None
vert, side = grab(strike, 'vert'), grab(strike, 'side')
fx,   fy   = grab(face, 'fx'),     grab(face, 'fy')
if None in (vert, side, fx, fy):
    print("  FAIL: no published face or no fired strike to compare")
    raise SystemExit(1)
# MEASURES THE ADDRESS, separately from the mapping below: did the click land
# where the harness aimed it? Without this, a click that missed the widget
# entirely leaves the previous face line in the log and every assertion after
# it measures a stale value.
if abs(fy - want_fy) > 0.15 or abs(fx) > 0.15:
    print(f"  FAIL: the click was aimed at (0.00, {want_fy:+.2f}) on the face and "
          f"landed at ({fx:+.4f}, {fy:+.4f}) -- the address is wrong, so nothing "
          f"below this line is measuring what it says")
    raise SystemExit(1)
# cue::tip_from_face, restated: up on screen is follow, left on screen is left
# english, and the RIM of the face is the miscue limit under a squared curve.
#
# ── s21: THIS RESTATEMENT WAS A SESSION OUT OF DATE ──────────────────────────
# What stood here was the pre-s20 map -- `want_v, want_s = -fy, -fx` with a
# clamp at 0.5 -- which read the face coordinate AS the offset. s20 remapped
# the widget so the rim is the limit and the response is squared, and did not
# update this file, because s20 did not run this channel. The step then failed
# on a CORRECT strike: it wanted 0.500000 and the app produced 0.398597, which
# is exactly 0.5 * 0.8929^2.
#
# The lesson is the one the project keeps paying for and it is not "remember to
# update the harness": a restatement of a mapping is a SECOND COPY of it, free
# to drift, and this one drifted the moment the first copy moved.
f = min(1.0, math.hypot(fx, fy))
off = 0.5 * f * f                     # miscue_limit * f^2
want_v, want_s = (-fy / f * off, -fx / f * off) if f > 0.0 else (0.0, 0.0)
if abs(want_v - vert) > 1e-9 or abs(want_s - side) > 1e-9:
    print(f"  FAIL: face ({fx:.4f}, {fy:.4f}) should have fired "
          f"(vert {want_v:.6f}, side {want_s:.6f}); the strike carried "
          f"(vert {vert:.6f}, side {side:.6f})")
    raise SystemExit(1)
if vert <= 0.0:
    print(f"  FAIL: a tip high on the face fired vert {vert}, which is not follow")
    raise SystemExit(1)
# s21: NOT a miscue check any more, and saying so rather than leaving it to
# look like one. Under the squared map the offset is 0.5 * f^2 with f clamped
# to 1, so it CANNOT exceed the limit and a check that it does not is a check
# incapable of failing. What is still worth asserting is that the rim reaches
# the limit -- that the outer half of the control stopped being dead travel,
# which is the thing s20 actually changed.
if f > 0.999 and abs(math.hypot(vert, side) - 0.5) > 1e-9:
    print(f"  FAIL: the rim should BE the miscue limit; it fired "
          f"{math.hypot(vert, side):.6f}")
    raise SystemExit(1)
print(f"  ok    the face reached the strike exactly: fy {fy:+.4f} -> vert "
      f"{vert:+.4f}, fx {fx:+.4f} -> side {side:+.4f} "
      f"(f {f:.4f}, squared to offset {off:.4f})")
EOF

step "drive every shot"
# BY ACCELERATOR, not by pixel. Until s9 this loop clicked coordinates guessed
# from the window width, and adding one row to the body silently re-seated every
# button -- the click meant for Reset landed on Pot and the step after it was
# aiming across a table it thought had just been re-racked. A key is an address;
# a pixel is a guess about where an address is drawn.
for K in ctrl+1 ctrl+2 ctrl+3 ctrl+4 ctrl+5 ctrl+6 ctrl+b; do
    xdotool key --window "$WIN" "$K" >/dev/null 2>&1
    sleep 1
done
sleep 6
grep -a 'shot:' /tmp/slate.log | sed 's/.*shot: /  fired: /' | cut -c1-64

step "verify the drawn pockets against the boundary"
# NEW IN s7. Cheap, and it runs on the IDLE table because the pocket geometry
# does not depend on a shot -- so it is checked before any ball is in flight.
import -window "$WIN" /tmp/smoke_idle.png 2>/dev/null
python3 "$ROOT/tools/verify_pockets.py" /tmp/smoke_idle.png /tmp/slate.log | tail -4
[ "${PIPESTATUS[0]:-0}" = "0" ] || FAILED=1

step "verify the framebuffer against the solver"
# Each verified frame must be captured while the log's LAST shot is the one on
# screen, or the harness compares a picture to the wrong shot's positions.
for K in ctrl+6 ctrl+b; do     # Pot, then Break
    xdotool key --window "$WIN" "$K" >/dev/null 2>&1
    sleep 10
    import -window "$WIN" /tmp/smoke_frame.png 2>/dev/null
    python3 "$ROOT/tools/verify_render.py" /tmp/smoke_frame.png /tmp/slate.log | tail -3
    [ "${PIPESTATUS[0]:-0}" = "0" ] || FAILED=1
done

step "play a match -- new game, a human strike, a recorded turn"
# NEW IN s10, and these four steps are the only ones that exercise the surface
# this milestone added. Every one of them drives an ACTION by name; not one
# clicks a button, which is s9's lesson applied on the way in rather than after
# a harness broke.
#
# WHAT THIS MEASURES: that ctrl+g dispatched and a session exists. Not that
# anything was drawn -- a new match is a log line and a seed, and the seed is
# half of what the file will contain.
xdotool key --window "$WIN" ctrl+r >/dev/null 2>&1     # leave whatever was on
sleep 1
xdotool key --window "$WIN" ctrl+g >/dev/null 2>&1
sleep 2
if grep -aq 'game: new match' /tmp/slate.log; then
    grep -a 'game: new match' /tmp/slate.log | tail -1 | sed 's/.*game: /  /'
else
    echo "  FAIL: ctrl+g started no match"
    FAILED=1
fi

# THE BREAK OWES A PLACEMENT -- NEW IN s14 m3, AND THIS STEP WAS WRITTEN IN s13.
#
# s14 m3 granted ball in hand behind the head string at the break, which WPA
# gives and Slate did not. This step predates it: it pressed Ctrl+G and fired,
# and the app correctly answered `fire: refused -- there is a cue ball to place
# first`. Four checks failed off that one omission -- the strike, the undo, the
# playback and the played-vs-watched comparison -- and none of them was a bug in
# the app. The harness was a milestone behind the game.
#
# The opponent path never noticed, because `plan()` places the cue ball when it
# is owed (game/Player.cpp). So a whole session shipped with the AI walking a
# path the human side could not, which is the s8/s10 shape again: correct,
# asserted-about, and unreachable through the route nobody walked.
#
# BY ACTION, NOT BY CLICK. `take_ball_in_hand()` exists for this and says why in
# its own comment: a harness that has to click a ghost ball into place is a
# harness holding a second copy of the layout. Ctrl+H is an address; the cloth
# is a guess about where an address is drawn.
#
# Two assertions, not one -- the verb is registered, AND a ball actually landed.
# s11's lesson: an unregistered address is silence, and silence reads exactly
# like a dead verb.
grep -a 'actions:' /tmp/slate.log | tail -1 | grep -q 'ball-in-hand' \
    && echo "  ok    the window holds win.ball-in-hand" \
    || { echo "  FAIL: the placement verb was never registered"; FAILED=1; }

PLACED_BEFORE=$(grep -ac 'place: cue ball at' /tmp/slate.log)
xdotool key --window "$WIN" ctrl+h >/dev/null 2>&1
sleep 2
if [ "$(grep -ac 'place: cue ball at' /tmp/slate.log)" -gt "$PLACED_BEFORE" ]; then
    grep -a 'place: cue ball at' /tmp/slate.log | tail -1 \
        | sed 's/.*place: /  ok    /' | cut -c1-78
else
    echo "  FAIL: Ctrl+H placed no cue ball, so the strike below cannot fire"
    FAILED=1
fi

# WHAT THIS MEASURES: that a strike a PERSON made became a recorded TURN --
# the seam s10 exists to close. A shot on screen would not prove it: the check
# is for the turn number and the rules' own sentence about it, which only
# slate_game and slate_rules can produce.
xdotool keydown ctrl >/dev/null 2>&1
xdotool mousemove --window "$WIN" "$AIM_X" "$AIM_Y" >/dev/null 2>&1
sleep 1
xdotool keyup ctrl >/dev/null 2>&1
xdotool key space >/dev/null 2>&1
sleep 8
if grep -aq 'turn 1 recorded' /tmp/slate.log; then
    grep -a 'turn 1 recorded' /tmp/slate.log | tail -1 | sed 's/.*turn 1 recorded -- /  turn 1: /' | cut -c1-78
else
    echo "  FAIL: a human strike did not become a recorded turn"
    FAILED=1
fi

step "save the match -- and read the file back off disk"
# WHAT THIS MEASURES: the FILE, not the intention to write one. A save that
# logs success and writes nothing passes every other check in this harness.
# The parse is deliberately independent of slate_game's reader: it is the
# format's own claim -- a header, a seed, and one line per turn -- checked by
# something that has never linked against the code that wrote it.
xdotool key --window "$WIN" ctrl+s >/dev/null 2>&1
sleep 2
SAVED=$(grep -a 'save: ' /tmp/slate.log | tail -1)
echo "  $(echo "$SAVED" | sed 's/.*save: //' | cut -c1-72)"
python3 - "$SAVED" <<'PYEOF' || FAILED=1
import re, sys
line = sys.argv[1]
m = re.search(r'save: (\d+) turn\(s\) written to (\S+)', line)
if not m:
    print("  FAIL: the app never reported a successful save")
    raise SystemExit(1)
want_turns, path = int(m.group(1)), m.group(2)
# A CHECK THAT PASSES ON NOTHING IS NOT A CHECK. Everything below compares the
# file's turn count against the number the app reported, and when the strike
# above failed to record a turn both were zero -- so this step printed `ok` over
# a 41-byte file with no game in it while four other steps were failing. Zero
# equals zero is the same nothing as an assertion that is not there.
#
# The opponent's save check, two hundred lines below, has guarded this since
# s11. This one never did, and the two have been out of step ever since: one
# function, two definitions of what a saved match is. Same shape as the
# `potted()` / `potted_in()` split s12 found in the adjudicator.
if want_turns == 0:
    print("  FAIL: the match saved zero turns -- there was no game to write")
    raise SystemExit(1)
try:
    text = open(path).read()
except OSError as e:
    print(f"  FAIL: the app reported writing {path}, and it is not there: {e}")
    raise SystemExit(1)
lines = [l for l in text.splitlines() if l.strip()]
if not lines or not lines[0].startswith("slate-match "):
    print(f"  FAIL: {path} does not start with a slate-match header")
    raise SystemExit(1)
seeds = [l for l in lines if l.startswith("seed ")]
turns = [l for l in lines if l.startswith("turn ")]
if len(seeds) != 1:
    print(f"  FAIL: expected exactly one seed line, found {len(seeds)}")
    raise SystemExit(1)
if len(turns) != want_turns:
    print(f"  FAIL: the app said {want_turns} turn(s); the file holds {len(turns)}")
    raise SystemExit(1)
print(f"  ok    {path}: {len(text)} bytes, {seeds[0]}, {len(turns)} turn(s) on disk")
PYEOF

step "undo, then watch the saved match back"
# WHAT THIS MEASURES (undo): that the verb dispatches and the fold runs one
# turn shorter. It also puts the live session and the file out of step on
# purpose, so the playback below is demonstrably reading the FILE.
xdotool key --window "$WIN" ctrl+z >/dev/null 2>&1
sleep 2
grep -aq 'undo: 0 turn(s) remain' /tmp/slate.log \
    && echo "  ok    undo left the match one turn shorter" \
    || { echo "  FAIL: ctrl+z did not undo the turn"; FAILED=1; }

# WHAT THIS MEASURES: the round trip END TO END, through the head. The final
# ball positions the app published while PLAYING the turn must equal the ones
# it publishes while WATCHING the same turn back off disk. This is the
# milestone's headline claim, and neither the suite nor the render check can
# see it: the suite never opens a window, and verify_render.py compares a
# picture to a log rather than a log to itself.
xdotool key --window "$WIN" ctrl+p >/dev/null 2>&1
sleep 12
if grep -aq 'playback: finished' /tmp/slate.log; then
    grep -a 'playback: [0-9]' /tmp/slate.log | tail -1 | sed 's/.*playback: /  played back: /'
else
    echo "  FAIL: the saved match did not play back"
    FAILED=1
fi
python3 - <<'PYEOF' || FAILED=1
import re
played, watched, mode = [], [], None
for line in open('/tmp/slate.log', errors='ignore'):
    if re.search(r'\bturn: \d+ event', line):    mode = played;  continue
    if re.search(r'\bwatched: \d+ event', line): mode = watched; continue
    m = re.search(r'final ball (\d+) (ON|POCKETED) (-?[0-9.]+) (-?[0-9.]+)', line)
    if m and mode is not None:
        mode.append((int(m.group(1)), m.group(2), m.group(3), m.group(4)))
        continue
    if 'final ball' not in line:
        mode = None
if not played or not watched:
    print(f"  FAIL: nothing to compare (played {len(played)}, watched {len(watched)})")
    raise SystemExit(1)
if played != watched:
    print("  FAIL: the match played and the match watched do not agree")
    for a, b in zip(played, watched):
        if a != b: print(f"        played {a}  watched {b}")
    raise SystemExit(1)
print(f"  ok    {len(played)} final position(s) identical, played vs watched back")
PYEOF


step "the opponent takes turns -- a player with no screen, on screen"
# NEW IN s11. Driven ENTIRELY by accelerator: ctrl+g for a fresh match, then
# ctrl+t per turn. Not one pixel is guessed, which is the s9/s10 lesson applied
# on the way in -- adding the Opponent button to the game bar re-seated every
# widget in that row, and no step in this harness had to move.
#
# WHAT THIS MEASURES, and it is deliberately THREE assertions rather than one:
#
#   1. THE VERB IS THERE. s11 shipped `win.opponent-turn` with an accelerator,
#      a button and a handler and no add_action, and the symptom was silence --
#      indistinguishable from a verb that ran and did nothing. The window
#      publishes its action list now, so the harness can tell those apart.
#   2. THE PLAN WAS MADE. A `plan:` line naming a ball and a pocket.
#   3. THE POT ARRIVED. The turn's own recorded narrative says it dropped.
#
# 2 and 3 are separate because they are separate properties, and because s10
# lost three attempts to a check that graded a stale line: an assertion that
# reads "the opponent did something" would pass on a plan that was made and
# then refused.
xdotool key --window "$WIN" ctrl+g >/dev/null 2>&1
sleep 2
grep -a 'actions:' /tmp/slate.log | tail -1 | grep -q 'opponent-turn' \
    && echo "  ok    the window holds win.opponent-turn" \
    || { echo "  FAIL: the opponent's verb was never registered"; FAILED=1; }

PLANS_BEFORE=$(grep -ac 'plan:' /tmp/slate.log || true)
for _ in 1 2 3 4 5 6; do
    xdotool key --window "$WIN" ctrl+t >/dev/null 2>&1
    sleep 3
done
sleep 2

python3 - <<'PYEOF' || FAILED=1
import re
plans, turns = [], []
for line in open('/tmp/slate.log', errors='ignore'):
    m = re.search(r'plan: calling ball (\d+) into pocket (\d+)', line)
    if m:
        plans.append((int(m.group(1)), int(m.group(2))))
        continue
    m = re.search(r'turn (\d+) recorded -- (.*)$', line)
    if m:
        turns.append((int(m.group(1)), m.group(2).strip()))

if not plans:
    print("  FAIL: the opponent never planned a pot")
    raise SystemExit(1)
print(f"  ok    the opponent named a pocket {len(plans)} time(s): "
      f"ball {plans[0][0]} into pocket {plans[0][1]}, and on")

# s12: THE SEARCH SAID WHY. The plan line carries what the chosen shot LEAVES
# -- how many pots the lookahead found from the resting position and how
# straight the best of them is -- and whether the search passed over a pot it
# had already confirmed. A player whose reasoning is invisible on screen is one
# nobody can watch go wrong, which is the whole argument for the harness.
leaves = []
for line in open('/tmp/slate.log', errors='ignore'):
    m = re.search(r'leaves (\d+) shot\(s\), best cut ([\d.]+) deg'
                  r' \(score ([-\d.]+) over ([-\d.]+), (\d+) scored, took (\w+)\)', line)
    if m:
        leaves.append((int(m.group(1)), float(m.group(2)), float(m.group(3)),
                       float(m.group(4)), int(m.group(5)), m.group(6)))

if len(leaves) != len(plans):
    print(f"  FAIL: {len(plans)} pot(s) planned but {len(leaves)} said what they leave")
    raise SystemExit(1)
scored = [l for l in leaves if l[4] > 0]
if not scored:
    print(f"  FAIL: the opponent confirmed pots and scored none of them")
    raise SystemExit(1)
print(f"  ok    and said what each leaves: {scored[0][0]} shot(s) at"
      f" {scored[0][1]:.1f} deg, {scored[0][4]} candidate(s) scored,"
      f" took the {scored[0][5]}")

# The pot ARRIVED -- read off the rules' own sentence, which is the only thing
# in the log that knows what the shot meant. A plan is an intention; a
# narrative that says a ball went down is the outcome, and the two are checked
# separately on purpose.
# A COUNT, NOT A SUBSTRING. This read `' down' in t[1]` and the adjudicator
# writes BOTH `: 3 down` and `: nothing down` -- so a miss matched, and the step
# printed "3 of 4 recorded turn(s) put a ball down" while naming as its own
# example a turn whose narrative says nothing went down. The check reported the
# proof of its own wrongness on the same line and passed for three sessions.
#
# Third instance in this file of one mistake: the `call` token that graded every
# match as fully called (fixed s11), the zero-turn save that graded an empty
# file as written (fixed above), and this. A harness assertion has to match the
# thing, not a string the thing happens to contain.
down = [t for t in turns if re.search(r':\s*\d+ down\b', t[1])]
if not down:
    print(f"  FAIL: {len(plans)} pot(s) planned and no turn recorded one dropping")
    for n, txt in turns[-4:]:
        print(f"        turn {n}: {txt[:70]}")
    raise SystemExit(1)
print(f"  ok    {len(down)} of {len(turns)} recorded turn(s) put a ball down: "
      f"turn {down[0][0]} -- {down[0][1][:52]}")

kept = [t for t in turns if 'stays at the table' in t[1]]
if not kept:
    print("  FAIL: no turn kept the shooter at the table -- calling bought nothing")
    raise SystemExit(1)
print(f"  ok    and {len(kept)} of them kept the shooter at the table")
PYEOF

# WHAT THIS MEASURES: that a turn a MACHINE played is the same kind of thing as
# a turn a person played -- it lands in the same file, through the same
# Session::play(). The count on disk is the count the app reported, checked by
# a parser that has never linked against the code that wrote it.
xdotool key --window "$WIN" ctrl+s >/dev/null 2>&1
sleep 2
SAVED=$(grep -a 'save: ' /tmp/slate.log | tail -1)
python3 - "$SAVED" <<'PYEOF' || FAILED=1
import re, sys
m = re.search(r'save: (\d+) turn\(s\) written to (\S+)', sys.argv[1])
if not m:
    print("  FAIL: the app never reported a successful save of the opponent's game")
    raise SystemExit(1)
want, path = int(m.group(1)), m.group(2)
if want == 0:
    print("  FAIL: the opponent's match saved zero turns")
    raise SystemExit(1)
turns = [l for l in open(path) if l.startswith("turn ")]
if len(turns) != want:
    print(f"  FAIL: the app said {want} turn(s); the file holds {len(turns)}")
    raise SystemExit(1)
# A NAMED call, not the token. Every turn line carries `call <ball> <pocket>`
# and an uncalled turn writes `call -1 -1`, so counting the word would grade
# every match ever written as fully called -- a check that cannot fail, which
# is the same nothing as a check that is not there. Caught by reading the
# harness's own output against the format, one run after it was written.
named = 0
for l in turns:
    f = l.split()
    if "call" in f:
        i = f.index("call")
        if len(f) > i + 2 and int(f[i + 1]) >= 0:
            named += 1
if named == 0:
    print(f"  FAIL: {len(turns)} machine-played turn(s) and not one named a pocket")
    raise SystemExit(1)
print(f"  ok    {path}: {len(turns)} machine-played turn(s) on disk, "
      f"{named} naming a pocket")
PYEOF


step "the strike has an ADDRESS -- win.fire, and Space reaches it"
# WHAT THIS MEASURES: that the verb EXISTS, separately from whether it works.
# s11 shipped `win.opponent-turn` with an accelerator, a button and a handler
# and no `add_action`, so Ctrl+T was silence -- and silence is indistinguishable
# from a dead verb, because the code that would have logged never ran. The
# window publishes its own action list at startup; this reads it.
#
# Two assertions, not one: the address is registered, AND pressing the key
# actually reaches the handler. The first without the second is s11's bug; the
# second without the first cannot tell a missing action from a broken one.
if grep -a 'actions:' /tmp/slate.log | tail -1 | grep -qw 'fire'; then
    echo "  ok    the window holds win.fire"
else
    echo "  FAIL: win.fire is not in the published action list"
    FAILED=1
fi

FIRES_BEFORE=$(grep -ac 'fire: ' /tmp/slate.log)
xdotool key space >/dev/null 2>&1
sleep 3
if [ "$(grep -ac 'fire: ' /tmp/slate.log)" -gt "$FIRES_BEFORE" ]; then
    grep -a 'fire: ' /tmp/slate.log | tail -1 | sed 's/.*fire: /  ok    Space reached it: /' | cut -c1-78
else
    echo "  FAIL: Space did not reach win.fire"
    FAILED=1
fi

step "a game driven past five turns -- by key alone"
# WHAT THIS MEASURES: the thing loose end 9 said the harness could not reach.
# A run longer than five turns needs a shot to be a KEYSTROKE; while a strike
# was a four-step pointer drag, every driven turn cost a staged gesture against
# a table whose arrangement the harness could not predict, so the smoke drove
# five and stopped. Now a turn is Ctrl-aim plus Space, and the opponent answers
# on Ctrl+T, so a whole game is a loop.
#
# The assertion is the TURN COUNT in the app's own record, not the number of
# keys sent: keys the app ignored would otherwise grade as turns.
xdotool key --window "$WIN" ctrl+g >/dev/null 2>&1
sleep 2
# WAIT ON THE SIGNAL, NOT ON A GUESS. The first version of this loop pressed
# Ctrl+T every two seconds and got five turns out of twelve presses -- because a
# shot takes five or six seconds to play out and `take_turn` correctly refuses
# one while the table is still moving. The app was right and the harness was
# early, which reads as a FAIL against the app (CANON: send, wait, gather -- the
# wait is signal-determined, and the observable "done" here is the turn line the
# session itself writes).
turns_recorded() { grep -ac 'turn [0-9]* recorded' /tmp/slate.log; }
for I in 1 2 3 4 5 6 7 8 9 10 11 12; do
    BEFORE=$(turns_recorded)
    xdotool key --window "$WIN" ctrl+t >/dev/null 2>&1
    # The ceiling is a SANITY BOUND, not the wait. Set at 12 s it was shorter
    # than a turn actually takes under Xvfb's software rendering (~12.5 s), so
    # the loop broke out early, pressed again mid-playback, and lost every
    # second turn -- twelve presses, six turns. A ceiling that trips on healthy
    # work is a ceiling measuring the machine.
    for WAIT in $(seq 1 100); do         # ceiling only, ~30 s
        sleep 0.3
        [ "$(turns_recorded)" -gt "$BEFORE" ] && break
    done
done
DRIVEN=$(grep -a 'turn [0-9]* recorded' /tmp/slate.log | tail -1 \
         | sed 's/.*turn \([0-9]*\) recorded.*/\1/')
if [ -n "$DRIVEN" ] && [ "$DRIVEN" -gt 5 ]; then
    echo "  ok    $DRIVEN turn(s) driven and recorded, past the five the harness could reach"
    grep -a 'turn [0-9]* recorded' /tmp/slate.log | tail -1 \
        | sed 's/.*recorded -- /  last: /' | cut -c1-78
else
    echo "  FAIL: only ${DRIVEN:-0} turn(s) recorded; the harness still cannot reach a long game"
    FAILED=1
fi

pkill -f 'build/slate' 2>/dev/null
pkill Xvfb 2>/dev/null
exit $FAILED
