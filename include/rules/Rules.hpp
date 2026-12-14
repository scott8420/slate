#pragma once
#include "core/Event.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// rules -- 8-ball, read off the physics seam.
//
// THIS MODULE TOUCHES NO COORDINATE. Its whole input is `core::ShotResult`: an
// ordered list of what happened and when, with no position, velocity or spin
// in it (see core/Event.hpp). That is not a discipline anyone has to maintain
// by attention -- `ShotResult` does not CONTAIN a coordinate, so the rules
// cannot reach one. The keyframes the renderer samples live in `core::Shot`,
// deliberately outside the type the rules are handed.
//
// The reason the seam is a LIST and not a state diff is legality: "the cue
// ball struck the 3 before it touched a cushion" is a statement about ORDER,
// and no before/after comparison can recover it. Everything below is a
// question about order, and every one of them is answered by a single forward
// pass over the events.
//
// Vocabulary
// ----------
//   ShotReport  -- what the PHYSICS says happened, in the rules' words.
//                  Derived from the event list alone; knows no game state,
//                  no players, no groups. `read_shot()`. src/rules/Report.cpp
//   RuleSet     -- WHICH 8-ball. The places real rule sets disagree, as data.
//                  src/rules/Rules.cpp
//   GameState   -- whose turn, which group is whose, what is still on.
//   Verdict     -- what the RULES say about a report, given a state.
//                  `adjudicate()`. src/rules/Adjudicate.cpp
//
// Finding things
// --------------
//   "Where is 'did the cue hit a rail after contact' decided?" -> Report.cpp
//   "Where is 'that was a foul' decided?"                      -> Adjudicate.cpp
//   "Where does WPA differ from house rules?"                  -> RuleSet, below
//
// ── WHY THE SPLIT IS REPORT / VERDICT AND NOT ONE PASS ───────────────────────
//
// A single function could read the events and hand back "foul: no rail". It
// would also be the place every future rule set, every future game (nine-ball
// is the same seam) and every future diagnostic had to be threaded through.
// Splitting them means the physics-reading half is written ONCE and is
// game-agnostic: `ShotReport` says a ball was struck first and a cushion came
// after it, which is true regardless of who was shooting or what the rules
// make of it. Only the second half knows it is playing 8-ball.
//
// It also makes the module testable in the shape the project already uses: a
// report can be asserted against a staged shot with no game in progress, and a
// verdict can be asserted against a hand-built report with no physics at all.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::rules {

// The cue ball's id, fixed by core/Rack's contract that the cue leads the
// vector. Named here so the rules never spell a bare 0.
inline constexpr int kCueId   = 0;
inline constexpr int kEightId = 8;

// A ball's group follows from its NUMBER alone -- which is why the view could
// already sort the potted tray by group before this module existed, and why
// s7 adds a label and a colour there rather than a rewrite.
enum class Group { Open, Solids, Stripes };

const char* to_string(Group g);
Group       group_of(int ball_id);      // Open for the cue and the 8

// ── What the physics did ─────────────────────────────────────────────────────

// One ball going in one pocket. Ordered as they happened, because "the 8 went
// in before the last of my group" is a different game from the reverse.
struct Pot {
    int    ball   = -1;
    int    pocket = -1;
    double t      = 0.0;
};

// Everything about a shot that any 8-ball rule set could need, and nothing
// about who was shooting. Every field is a fact about the event list.
struct ShotReport {
    // The first OBJECT ball the cue ball touched, or -1 for a total miss.
    // Legality's first question in every rule set there is.
    int first_contact = -1;

    // Did any ball reach a cushion AFTER the cue ball's first contact? The
    // second question in every rule set: a shot that neither pots nor drives a
    // ball to a rail is a foul, and the ORDER is what makes it answerable.
    bool cushion_after_contact = false;

    // How many DISTINCT balls reached a cushion after contact. The ordinary
    // rail requirement only needs "any", but a legal break under WPA needs
    // FOUR, so the count is carried rather than recovered -- recovering it
    // would mean a second pass over events the report exists to replace.
    int balls_to_rail = 0;

    // Pots, in the order they happened.
    std::vector<Pot> pots;

    bool cue_pocketed  = false;    // a scratch
    bool eight_pocketed = false;
    int  eight_pocket   = -1;

    // EventType::BallLeftTable is unreachable today -- s6 closed the boundary
    // and swept 144 shots without one -- but a rule set that could not express
    // "you drove a ball off the table" would be the wrong shape the moment
    // jumps land. Read, not assumed absent.
    bool ball_left_table = false;

    bool any_contact() const { return first_contact >= 0; }
    bool potted(int ball) const;

    // Did that ball go down IN THAT POCKET. A call is a ball AND a pocket --
    // `Call::named()` refuses to be true without both -- so this is the
    // question a called shot actually asks, and `potted()` above answers only
    // half of it.
    //
    // s12 found the gap by playing: a shaky hand called the 9 in pocket 5, the
    // tremor put it in pocket 4, and the shooter kept the table. The 8 was
    // already judged this way twelve lines further up in `adjudicate()`, so the
    // function disagreed with itself about what a call means, and no assertion
    // owned the question -- while the SUITE's own definition of "made the call"
    // had been pocket-aware since s11.
    bool potted_in(int ball, int pocket) const;
};

// The single forward pass. `cue_id` is which ball the striker hit; it defaults
// to the cue ball and is a parameter only so the reader is not a special case
// nobody can test in isolation.
ShotReport read_shot(const core::ShotResult& r, int cue_id = kCueId);

// ── Which 8-ball ─────────────────────────────────────────────────────────────
//
// There is no such thing as "the" rules of 8-ball. WPA is the tournament
// standard; bar and house rules differ in a small, well-known set of places,
// and they are the places below. Carried as DATA so that a second rule set is
// a value rather than a branch through the module -- the s5 handoff named this
// decision as cheap now and expensive as a retrofit, so it is made now even
// though only one value ships as the default.
struct RuleSet {
    const char* name = "WPA";

    // Must a shot name its ball AND pocket? WPA: yes, every shot but the
    // break. House ("slop"): no, anything that drops counts.
    bool call_shot = true;

    // An uncalled ball that drops on an otherwise legal shot. WPA: it stays
    // down but the turn ends. House with slop off: same. This is separate from
    // call_shot because some houses call the 8 only.
    bool uncalled_pot_ends_turn = true;

    // The 8 on the break. WPA: no penalty, the shooter re-racks or spots it.
    // Many houses: instant win.
    bool eight_on_break_wins = false;

    // Scratching on the break. WPA: foul, incoming player takes ball in hand
    // behind the head string. Some houses: ball in hand anywhere.
    bool break_scratch_restricted = true;

    // Are groups decided by the break itself, or by the first called pot after
    // it? WPA: the table stays OPEN after the break even if balls dropped.
    bool break_assigns_groups = false;
};

RuleSet wpa_8ball();
RuleSet house_8ball();

// ── s14: WPA, except that potting a legal ball you did not call keeps you at
// the table. Reported from play as "player 1 sinks a valid ball and the game
// says player 2 is up", which is what strict WPA does and what no window ever
// told the player: `Call::named()` needs a ball AND a pocket, and the head
// only ever defaults the ball, so every human shot was uncalled and every pot
// ended a turn. `house_8ball()` would fix it by flipping four rules at once --
// the 8 on the break, break scratches, group assignment -- which is three more
// than were asked for. This flips the one.
//
// Calling still matters where every house agrees it does: the 8. `call_shot`
// stays true, so the game is still won by naming the pocket.
RuleSet bar_8ball();

// ── s14: THE RULES, WRITTEN BY THE RULES ────────────────────────────────────
// A sentence per flag, GENERATED from the struct the adjudicator reads. Not a
// hand-written page kept alongside: that is a second copy of the rules, and a
// second copy drifts. If a flag changes meaning, this changes with it, and if
// somebody adds a flag and forgets this function, the description is short by
// exactly the line nobody wrote -- which is a visible failure rather than a
// silent lie.
std::string describe(const RuleSet& r);

// ── Where the game is ────────────────────────────────────────────────────────

// Players are 0 and 1. Not an enum, because "the other player" is `1 - p` and
// a two-value enum would buy nothing but a conversion.
using Player = int;

// ── s21: WHICH SEAT THE MACHINE OWNS ─────────────────────────────────────────
// Player 0 breaks (GameState::fresh) and player 0 is the person. Seat 1 is the
// opponent's, always.
//
// The fact was missing rather than wrong. `opponent_turn()` has been seat-blind
// since s11 -- it plans for whoever is at the table and plays it -- so Ctrl+T
// on your own turn takes YOUR shot for you. The keypress was standing in for
// this constant: it was the only thing in the app that meant "this turn is the
// machine's". Naming the seat is what lets the trigger be the end of a shot
// instead of a person's finger.
inline constexpr Player machine_seat = 1;

struct GameState {
    Player player = 0;              // whose turn it is to shoot
    Group  group[2] = {Group::Open, Group::Open};

    // Which object balls are still on the table. Index by ball id; [0] is the
    // cue ball and is true unless it is mid-scratch.
    bool on_table[16] = {};

    bool table_open = true;         // groups not yet assigned
    bool broken     = false;        // the break has been played
    bool over       = false;
    Player winner   = -1;

    static GameState fresh();       // sixteen balls up, player 0 to break

    Group  group_for(Player p) const { return group[p]; }
    bool   cleared(Player p) const;  // p's group is off the table
    int    remaining(Group g) const;
};

// ── What the rules made of it ────────────────────────────────────────────────

enum class Foul {
    None,
    Scratch,            // cue ball pocketed
    NoContact,          // cue ball touched nothing
    WrongBallFirst,     // first contact was not a legal ball
    NoRail,             // nothing potted and no ball reached a cushion
    BallOffTable,
};

const char* to_string(Foul f);

// A shot's call. `ball == -1` means "no call", which is legal on the break and
// a foul-free miss anywhere else under a slop rule set.
struct Call {
    int ball   = -1;
    int pocket = -1;

    static Call none() { return Call{}; }
    bool named() const { return ball >= 0 && pocket >= 0; }
};

struct Verdict {
    Foul foul = Foul::None;
    bool legal() const { return foul == Foul::None; }

    bool continues = false;         // the shooter stays at the table
    bool groups_assigned = false;
    bool game_over = false;
    Player winner = -1;

    // Ball in hand for the incoming player, and whether it is restricted to
    // behind the head string (a break scratch under WPA).
    bool ball_in_hand = false;
    bool behind_head_string = false;

    // The 8 went down on the break under a rule set that does not make that a
    // win. It is not a foul and it is not a loss: the ball comes back up. WHERE
    // it comes back up is a coordinate, so it is the game layer's business and
    // not stated here.
    bool respot_eight = false;

    // A one-line human account, for the log and the HUD. The rules module is
    // the only layer that can write this sentence, because it is the only one
    // that knows what the shot MEANT.
    std::string narrative;
};

// The whole of 8-ball, as a pure function: a state, a shot, a call, and which
// rules. Returns the verdict and advances `state` in place.
//
// Pure in the sense that matters here: same inputs, same outputs, no clock, no
// hidden state. A game is therefore a list of (call, ShotResult) pairs, and a
// replay is a fold over it -- the same property the physics has, carried up.
Verdict adjudicate(GameState& state, const ShotReport& report,
                   const Call& call, const RuleSet& rules);

}  // namespace slate::rules
