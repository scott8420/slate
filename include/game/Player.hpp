#pragma once
#include "game/Match.hpp"
#include "game/Session.hpp"
#include "rules/Rules.hpp"

#include <cstdint>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// game/Player -- PLAYERS. Functions from a Position to a Turn, and nothing else.
//
// A player has meant exactly one thing in this codebase since s9 named it: a
// function that ends in a `Turn`. The mouse is one. A match file being replayed
// is another. This file holds the two that need no display at all, and it is
// its own translation unit because a player is not a session -- `Session` is a
// match being played, and it should not have to know that anybody is any good
// at pool.
//
// ── THE ONE IDEA: GEOMETRY PROPOSES, THE SOLVER DISPOSES, THE RULES JUDGE ────
//
// `plan()` wants to pot a ball. The obvious build is the one every pool AI
// tutorial describes: compute the ghost-ball position, intersect the two lines
// against every other ball to check they are clear, and shoot. That is a SECOND
// MODEL OF THE TABLE living inside the player -- a ray-and-circle copy of the
// contact condition, free to disagree with the one that decides what actually
// happens. It is the exact shape that made the rack scenery until s3, the
// pockets scenery until s6, the drawn throat 34 mm too wide until s7, and the
// aim preview one refactor from being a straightedge in s9.
//
// So the search is three stages and each stage is answered by the authority
// that owns the question:
//
//   PROPOSE   geometry, and geometry only. The ghost-ball centre is one ball
//             diameter back along the line from the object ball to a mouth;
//             the cut angle falls out of it. Cheap, and TRUSTED ABOUT NOTHING:
//             a proposal is a place to point the solver, not a claim.
//
//   SCREEN    `core::simulate_to_first_contact` -- the same call the head draws
//             its aim line with. It answers "does the cue ball actually arrive
//             at that ball?", which is what "the line is clear" MEANS, and it
//             answers it with the contact condition rather than a copy of it.
//             0.098 ms against a full shot's 2.6 ms, measured in the Debug
//             build before this design was chosen.
//
//   CONFIRM   a full `core::simulate`, then `rules::read_shot` and
//             `rules::adjudicate` against a copy of the game state. The player
//             judges its candidate with THE ADJUDICATOR, so "is this shot
//             legal, does it pot what I am calling, does it scratch, does it
//             lose me the game" are one question asked of the module that owns
//             it. A player with its own opinion about a foul is a second copy
//             of the rules, and this project has enough of those in its past.
//
// The call recorded on the returned `Turn` is therefore a call the simulation
// MADE. The player cannot name a pocket it did not put the ball in.
//
// ── WHICH MAKES IT AN ORACLE, AND THAT IS NAMED RATHER THAN HIDDEN ──────────
//
// The engine is exact and the player has the engine, so at `aim_error == 0`
// this player never misses a shot it decided to take. That is a fine test
// instrument and a poor opponent: a game against it is a game against the
// solver's own arithmetic. The honest fix is not to blunt the search but to
// give the hand a tremor -- `PlanOptions::aim_error`, applied AFTER the
// candidate is chosen, which is where a real miss happens. The player still
// commits to the call it planned, so a shaky player MISSES CALLED POTS, and
// that is the branch of the rules ("you called it and it did not drop") that
// nothing in Slate had ever walked.
//
// The tremor is a written-out splitmix64 seeded from the options and the
// position, for the reason core/Rack gives at length: the standard library is
// not a reproducibility guarantee, and a player that draws a number nobody
// handed it produces match files that do not replay.
//
// ── s12: AND THE SESSION SAYS WHAT IS LEFT ──────────────────────────────────
//
// s11's search took the first candidate that confirmed and stopped. It chose
// WHICH pot and never WHERE THE CUE BALL FINISHES, so after every pot the next
// shot was luck and the longest run was six. Potting and position are two
// skills and only one of them was in that session.
//
// The machinery was already paid for -- the candidate was simulated in full
// before it was played -- but the resting position was a value the search
// computed and threw away. s11's `judge()` ran `simulate`, `read_shot` and
// `adjudicate` against a copy of the game state and returned three booleans;
// the `core::Shot` died at the closing brace.
//
// What that function was, on inspection, is HALF A COPY of `Session::step()`,
// which does those same three things and then four more it did not: drops
// potted balls, respots the 8, canonicalises, and writes `ball_in_hand` from
// the verdict. So s12 does not extract `final_balls` from the shot. It plays
// the candidate through `step()` -- the one place a turn is played -- against
// a COPY of the position, and the table the turn leaves is what the call
// returns. One function decides what a turn does, for the player and for the
// game, and the suite asserts that the position the search predicted is the
// position the session actually reaches.
//
// The s11 sentence gains a clause:
//
//     GEOMETRY PROPOSES, THE SOLVER DISPOSES, THE RULES JUDGE,
//     AND THE SESSION SAYS WHAT IS LEFT.
//
// Scoring that position is then one ply of the search the player already has:
// PROPOSE and SCREEN against the resting table, asking "is there a pot from
// there, and how straight is it". No new mechanism, and no second model of the
// table -- the lookahead's opinion of a clear line is `simulate_to_first_contact`,
// the same authority the top-level screen and the head's aim line both use.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::game {

// ── Which balls may be hit first ─────────────────────────────────────────────
//
// One function, both players. It is the difference between a player and a foul
// generator, and it is the one thing the rules can answer that no amount of
// geometry can -- so it is asked once and shared, rather than written out in
// each player where the two copies could drift.
bool legal_first_contact(const Position& p, int ball_id);

// ── A player with no screen ──────────────────────────────────────────────────
//
// Aim at the nearest legal object ball, medium speed, centre ball, and place
// the cue ball on the nearest free spot when it is owed. It is not a good
// player -- it does not attempt a pot and it calls nothing -- and being bad is
// not the point. The point is that it is a PLAYER by the only definition this
// codebase has ever used: a function that ends in a `Turn`. It produces match
// files that are real games, and the suite plays hundreds of them, which was
// the first time anything in Slate was tested over inputs nobody staged.
//
// It stays, and it stays exactly as bad as it was, because it is the BASELINE:
// s11's sweep asserts the planner beats it, and a baseline that improves is a
// comparison that measures nothing.
Turn naive_turn(const Position& p, const rules::RuleSet& rules);

// ── A player that is trying ──────────────────────────────────────────────────

struct PlanOptions {
    // The hand. Standard deviation of the aim error, in radians, applied after
    // the shot is chosen. Zero is the oracle.
    double aim_error = 0.0;

    // The tremor's stream. Mixed with the position, so consecutive turns of one
    // game do not share a draw.
    std::uint64_t seed = 0;

    // Proposals thinner than this are not proposed. A cut this side of 70
    // degrees is a shot a person would take; past it the ghost ball is barely
    // on the object ball and the margin for error collapses. It is a SEARCH
    // BOUND rather than a physical limit -- the solver would happily confirm a
    // 89-degree cut, and at zero aim error the player would make it, which is
    // precisely the sort of shot that makes an oracle unbearable to play.
    double max_cut = 1.204;         // 69 degrees

    // How many candidates may be simulated in full. The screen is 26 times
    // cheaper than the confirm, so these two numbers are what set the cost of a
    // turn (see Player.cpp).
    //
    // TWO budgets rather than one, because they buy different things and a
    // single number would let a fruitless pot search spend the whole turn and
    // leave the fallback with nothing -- which is a player that fouls because
    // it ran out of thinking, and the worst way to lose a turn.
    int max_confirms = 6;     // spent looking for a pot
    int max_safeties = 4;     // spent looking for a legal shot when there is none

    // ── s16: spent on the BREAK, and a fourth budget for the same reason
    // there are three. The break is not a pot search and not a safety search:
    // there is no clear line to a pocket in a rack, and the rail requirement
    // is FOUR balls rather than one. Sharing either pool would mean a break
    // whose cost is set by a number chosen for a different question.
    //
    // Small because the candidates are cheap and few: the break is a NAMED
    // SHOT with a handful of offsets, not a search over the table.
    int max_breaks = 6;

    // How many proposals the LOOKAHEAD may screen from a candidate's resting
    // position. A THIRD budget for the same reason there are two: it buys
    // something different from the other two and must not share their pool.
    //
    // The number was measured rather than guessed (see Player.cpp): one screen
    // is 0.12 ms, but a whole sweep of a mid-game table is 17.5 of them and
    // costs about two full simulations. An unbudgeted lookahead would make the
    // cheap stage the expensive one -- so the lookahead screens only the best
    // few proposals, ranked by the same order the top-level search tries.
    //
    // Zero disables it, which is s11's player exactly: the first pot that
    // confirms is taken. That is what the suite compares against.
    int max_lookahead = 4;
};

// What the search decided, and what it cost. Returned alongside the turn
// because a player that cannot be asked why is a player that cannot be
// debugged -- and because the suite asserts on the counts.
struct Plan {
    Turn turn;

    bool potting = false;      // a pot was found, confirmed and called
    int  ball    = -1;         // what it is trying for; -1 when it is not
    int  pocket  = -1;
    double cut   = 0.0;        // the accepted cut angle, radians

    // The search, as three numbers. Proposals are free, screens are cheap and
    // confirms are not.
    int proposals = 0;
    int screened  = 0;
    int confirmed = 0;

    // ── WHERE THE CUE BALL FINISHES ─────────────────────────────────────────
    //
    // s11 took the first pot that confirmed and broke out of the loop. It
    // therefore chose WHICH pot and never where the cue ball ended up, and its
    // longest run was six: after each pot the next shot was luck.
    //
    // s12 confirms up to `max_confirms` candidates and takes the BEST, where
    // best is a question about the position the turn leaves. The two numbers
    // below are that judgement, kept so the player can be asked why: a player
    // that cannot be asked why is a player that cannot be debugged, and a
    // scoring search that reports only its winner is indistinguishable from
    // one whose scoring does nothing.
    // THE TABLE THE CHOSEN TURN LEAVES, as `Session::step()` built it.
    //
    // Published rather than kept private because it is the claim s12 makes and
    // therefore the claim s12 has to be able to fail: the suite plays the turn
    // for real and asserts that the position the search predicted is the
    // position the session reaches. A player whose predicted table drifted
    // from the played one would still pot every ball it called and would be
    // planning for a table that was never going to be there.
    //
    // Valid only at `aim_error == 0`. The tremor is applied after the choice,
    // so a shaky hand plays a different strike from the one that was scored --
    // which is the point of it.
    bool     predicted = false;
    Position after;

    // What the chosen shot LEAVES: how many reachable pots the lookahead found
    // from the resting position, and how straight the best of them is. The
    // player's answer to "and then what?", kept because it is the only part of
    // the score that means anything on its own.
    int    left_shots = 0;
    double left_cut   = 0.0;

    double score     = 0.0;    // the chosen candidate's
    double runner_up = 0.0;    // the best one it beat; equal to `score` if alone
    int    scored    = 0;      // how many candidates got a lookahead

    // Was the chosen shot the first one that confirmed? s11's answer was always
    // yes, by construction. If s12's is also always yes then the lookahead is
    // costing time and changing nothing, which is the failure mode this field
    // exists to make visible rather than plausible.
    bool took_first = false;

    // A shot with no pot in it. `safe` means the fallback found a shot the
    // adjudicator called legal; false means it could not and took the naive
    // aim anyway, which is a turn rather than a refusal for the reason
    // naive_turn gives: the caller asked for a turn.
    bool safe = false;

    // ── s16: THIS TURN WAS A BREAK ──────────────────────────────────────────
    // Published for the same reason `safe` is: a break that quietly fell
    // through to the safety fallback and a break that was chosen as a break
    // are two different players, and until s16 only the first existed. It is
    // how the suite asks "did the break branch run", which is a different
    // question from "was the break legal" and the one that fails silently.
    bool broke = false;
    int  break_pots = 0;       // how many went down, from the table step() built
};

Plan plan(const Position& p, const rules::RuleSet& rules,
          const PlanOptions& opt = {});

// The player, for callers that only want the turn.
Turn plan_turn(const Position& p, const rules::RuleSet& rules,
               const PlanOptions& opt = {});

}  // namespace slate::game
