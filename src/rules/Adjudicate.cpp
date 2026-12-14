#include "rules/Rules.hpp"

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// rules/Adjudicate -- the whole of 8-ball as one pure function.
//
// Reads a ShotReport (what happened) against a GameState (where the game was)
// under a RuleSet (which 8-ball), and returns a Verdict while advancing the
// state. No physics, no coordinates, no clock. A game is a list of
// (call, ShotResult) pairs and a replay is a fold over it -- the physics'
// replayability, carried up one layer intact.
//
// ── THE ORDER OF THE QUESTIONS IS THE RULES ──────────────────────────────────
//
// Nearly every 8-ball dispute is really a dispute about the ORDER in which the
// questions were asked. Was the 8 potted legally, or was there a foul on the
// same shot that makes it a loss? Were groups assigned before or after the pot
// that assigned them? So the order below is written out explicitly rather than
// emerging from the control flow:
//
//   1. WHO IS SHOOTING AT WHAT -- read from the state BEFORE the shot, because
//      a shot's legality is judged against the table it was played on, not the
//      one it left behind.
//   2. FOULS, in the order the shot unfolded: contact, then the rail
//      requirement, then the scratch, then a ball off the table. The first
//      failure names the foul; the narrative mentions the rest.
//   3. THE 8. Decided before groups, because a game that ended does not care
//      what the shot would have assigned.
//   4. GROUPS, on a legal shot only.
//   5. CONTINUATION, which depends on the groups question 4 just answered.
//
// ── WHAT THIS FILE DELIBERATELY DOES NOT DO ──────────────────────────────────
//
// It never says WHERE a ball goes. Ball in hand, spotting the 8, and racking
// are placements -- coordinates -- and the moment this module produced one it
// would have to know about the table. It states that ball-in-hand is owed and
// which restriction applies; the game layer puts the ball somewhere.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::rules {

namespace {

Group other_group(Group g) {
    return g == Group::Solids ? Group::Stripes : Group::Solids;
}

// The ball whose group would be assigned by this shot. Under a calling rule
// set that is the CALLED ball if it actually dropped -- a ball that rattled in
// off a bad hit does not get to choose your group. Under slop it is simply the
// first thing that fell.
int assigning_ball(const ShotReport& r, const Call& call, const RuleSet& rules) {
    if (rules.call_shot) {
        if (call.named() && call.ball != kEightId && r.potted(call.ball))
            return call.ball;
        return -1;
    }
    for (const Pot& p : r.pots)
        if (p.ball != kEightId) return p.ball;
    return -1;
}

// ── s16: DID THE SHOOTER PUT DOWN A BALL THAT WAS THEIRS TO PUT DOWN? ────────
//
// One question, one writer. It was asked in two places and answered two
// different ways: the slop branch of continuation walked the pots and checked
// the group, and the s14 call-shot fallback asked only `!report.pots.empty()`
// -- anything dropped, whosever it was. Pot only an opponent's ball under
// `bar_8ball()` and you kept the table, which is wrong under every rule set in
// this file. Reported from play in s15: "I struck my ball but only got an
// opponent's ball in and the game says I should continue."
//
// The comment directly above the fallback is s12 narrating this exact class of
// bug in this exact function -- `potted()` versus `potted_in()`, "one function,
// two definitions of the same word". The s14 line went in underneath that
// paragraph and made the same mistake one flag over. So the repair is not the
// missing clause; it is that there is now nowhere to put the clause twice.
//
// THE GROUP IS READ AFTER ASSIGNMENT, which is what both callers already did.
// On an open table nothing has been assigned, so any object ball but the 8 is
// the shooter's to pot -- and that is the same sentence for a slop table and a
// bar table, which is the point.
//
// The 8 is excluded here rather than at the call sites: it is never "one of
// yours", it is the game, and it is judged in section 3 above.
bool potted_own(const ShotReport& r, const GameState& state, Player shooter) {
    const Group g = state.group[shooter];
    for (const Pot& p : r.pots)
        if (p.ball != kEightId && (g == Group::Open || group_of(p.ball) == g))
            return true;
    return false;
}

}  // namespace

Verdict adjudicate(GameState& state, const ShotReport& report,
                   const Call& call, const RuleSet& rules) {
    Verdict v;

    if (state.over) {
        v.game_over = true;
        v.winner    = state.winner;
        v.narrative = "the game is already over";
        return v;
    }

    // ── 1. Who is shooting at what ───────────────────────────────────────────
    const Player shooter  = state.player;
    const bool   is_break = !state.broken;
    const Group  mine     = state.group[shooter];

    // "Shooting at the 8" is a fact about the table BEFORE this shot. Read it
    // now, because the pots below are about to change the answer.
    const bool shooting_eight = !state.table_open && state.cleared(shooter);

    // ── 2. Fouls, in the order the shot unfolded ─────────────────────────────
    bool first_contact_legal = true;
    if (report.any_contact()) {
        if (is_break) {
            first_contact_legal = true;              // any ball in the rack
        } else if (shooting_eight) {
            first_contact_legal = (report.first_contact == kEightId);
        } else if (state.table_open) {
            // On an open table every ball is fair game EXCEPT the 8 -- the one
            // ball that has no group and therefore cannot be "yours" yet.
            first_contact_legal = (report.first_contact != kEightId);
        } else {
            first_contact_legal = (group_of(report.first_contact) == mine);
        }
    }

    // A legal break needs four balls to a cushion OR a ball pocketed. The
    // ordinary rail requirement is the same shape with a threshold of one,
    // which is why the report carries the COUNT rather than a bool.
    const int  rail_needed = is_break ? 4 : 1;
    const bool rail_met    = !report.pots.empty() || report.balls_to_rail >= rail_needed;

    if (!report.any_contact())        v.foul = Foul::NoContact;
    else if (!first_contact_legal)    v.foul = Foul::WrongBallFirst;
    else if (!rail_met)               v.foul = Foul::NoRail;
    else if (report.cue_pocketed)     v.foul = Foul::Scratch;
    else if (report.ball_left_table)  v.foul = Foul::BallOffTable;

    // A scratch is a foul however the shot got there, so it is checked again
    // outside the chain above: the chain names the FIRST failure, not the only
    // one, and a cue ball in a pocket is owed ball-in-hand regardless of what
    // else went wrong.
    const bool fouled = !v.legal() || report.cue_pocketed || report.ball_left_table;

    // ── Balls leave the table ────────────────────────────────────────────────
    // Applied before the 8 is judged, so that "cleared their group" is asked of
    // the table the shot produced.
    for (const Pot& p : report.pots)
        if (p.ball >= 1 && p.ball <= 15) state.on_table[p.ball] = false;

    // ── 3. The 8 ─────────────────────────────────────────────────────────────
    if (report.eight_pocketed) {
        if (is_break) {
            if (rules.eight_on_break_wins) {
                v.game_over = true;
                v.winner    = shooter;
            } else {
                // Not a foul and not a loss: the ball comes back up. WPA gives
                // the shooter the choice of a re-rack; expressing that choice
                // is the game layer's, so the rules state the simpler of the
                // two outcomes and let the layer above offer the other.
                v.respot_eight     = true;
                state.on_table[8]  = true;
            }
        } else {
            const bool called_it = !rules.call_shot ||
                                   (call.ball == kEightId &&
                                    call.pocket == report.eight_pocket);
            const bool legal_eight = !fouled && shooting_eight && called_it;

            v.game_over = true;
            v.winner    = legal_eight ? shooter : (1 - shooter);
        }
    }

    // ── 4. Groups ────────────────────────────────────────────────────────────
    const bool may_assign = state.table_open && !fouled &&
                            (!is_break || rules.break_assigns_groups);
    if (may_assign && !v.game_over) {
        const int ball = assigning_ball(report, call, rules);
        if (ball > 0 && group_of(ball) != Group::Open) {
            state.group[shooter]     = group_of(ball);
            state.group[1 - shooter] = other_group(group_of(ball));
            state.table_open         = false;
            v.groups_assigned        = true;
        }
    }

    // ── 5. Continuation ──────────────────────────────────────────────────────
    if (fouled) {
        v.continues          = false;
        v.ball_in_hand       = true;
        v.behind_head_string = is_break && report.cue_pocketed &&
                               rules.break_scratch_restricted;
    } else if (!v.game_over) {
        if (is_break) {
            // Anything down on a legal break keeps the shooter at the table.
            v.continues = !report.pots.empty();
        } else if (rules.call_shot) {
            // Make what you called and you stay, whatever else fell with it.
            // Miss the call and the turn ends even though the balls stay down
            // -- which is the rule `uncalled_pot_ends_turn` names, and the one
            // real difference a slop table feels.
            //
            // THE POCKET IS PART OF THE CALL. Until s12 this line read
            // `report.potted(call.ball)` and credited a call whose ball went
            // down somewhere else entirely, while the 8's own branch a dozen
            // lines above compared `call.pocket` to `report.eight_pocket`. One
            // function, two definitions of the same word.
            v.continues = call.named() && report.potted_in(call.ball, call.pocket);

            // s16: `!report.pots.empty()` stood here and never asked WHOSE
            // ball it was. `!uncalled_pot_ends_turn` and `!call_shot` are two
            // spellings of one rule -- "a legal pot you did not call keeps you
            // at the table" -- so they now ask the same question of the same
            // function rather than two questions that happened to disagree.
            if (!v.continues && !rules.uncalled_pot_ends_turn &&
                potted_own(report, state, shooter))
                v.continues = true;
        } else {
            v.continues = potted_own(report, state, shooter);
        }
    }

    state.broken = true;
    if (v.game_over) {
        state.over   = true;
        state.winner = v.winner;
    } else if (!v.continues) {
        state.player = 1 - shooter;
    }

    // ── The sentence only this layer can write ───────────────────────────────
    {
        // ── s14: PLAYERS ARE NUMBERED FROM ONE, EVERYWHERE ──────────────────
        // This sentence counted from zero while the window counts from one, so
        // a finished game showed "GAME -- player 1 wins" in the corner and
        // "GAME OVER -- Player 2 wins" in the status box AT THE SAME TIME. Both
        // were right about who won and neither said so in the same language,
        // which is worse than one of them being wrong: a reader has to know
        // which layer wrote which line to reconcile them, and the whole point
        // of this string is that a reader should not have to.
        //
        // The INDEX stays zero-based, because that is what indexes a two-element
        // array. Only the sentence counts from one.
        std::string s = "player " + std::to_string(shooter + 1);
        s += is_break ? " broke" : " shot";
        if (!v.legal())            s += ": FOUL (" + std::string(to_string(v.foul)) + ")";
        else if (report.pots.empty()) s += ": nothing down";
        else {
            s += ": " + std::to_string(report.pots.size()) + " down";
            if (report.cue_pocketed) s += " and scratched";
        }
        if (v.respot_eight)    s += "; the 8 goes back up";
        if (v.groups_assigned) s += "; " + std::string(to_string(state.group[shooter])) +
                                    " to player " + std::to_string(shooter + 1);
        if (v.game_over)       s += "; GAME -- player " + std::to_string(v.winner + 1) + " wins";
        else if (v.ball_in_hand)
            s += std::string("; ball in hand") +
                 (v.behind_head_string ? " behind the head string" : "");
        else s += v.continues ? "; stays at the table" : "; turn passes";
        v.narrative = s;
    }

    return v;
}

}  // namespace slate::rules
