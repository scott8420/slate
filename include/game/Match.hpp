#pragma once
#include "core/Ball.hpp"
#include "core/Shot.hpp"
#include "core/Strike.hpp"
#include "rules/Rules.hpp"

#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// game/Match -- A WHOLE GAME OF POOL, AS A FEW HUNDRED BYTES.
//
// The one idea: a match does not store what happened. It stores what was DONE,
// and recomputes what happened.
//
//     a rack seed  +  an ordered list of (Strike, Call)  =  the entire match
//
// That works because every layer beneath this one is already pure. The solver
// reads no clock, draws no random number it was not handed, and uses no
// integrator, so the same initial condition produces the same event list bit
// for bit (core/Shot). The rack is a function of its seed (core/Rack). The
// strike is a value (core/Strike). And `adjudicate()` is a fold (rules/Rules).
// Nothing in the stack has a memory that a file would have to capture.
//
// So a `ShotResult` is never written down. Writing one would be storing a
// DERIVED quantity beside the thing it derives from -- two copies of one truth,
// free to drift, which is the shape of bug that made the rack scenery until s3
// and the pockets scenery until s6. A stored result could disagree with the
// solver. A recomputed one cannot.
//
// What this buys, and none of it is extra work:
//
//   * SHAREABLE MATCHES. A full game is a few hundred bytes of text.
//   * A REPLAY SCRUBBER FOR FREE. `Shot::state_at(t)` was already pure, so
//     scrubbing inside a shot costs nothing; `replay()` gives the shot list to
//     scrub across.
//   * REGRESSION TESTS THAT ARE REAL GAMES rather than staged shots.
//   * THE COUNTERFACTUAL. Perturb one strike by a degree, replay, and compare
//     the trace you got against the trace you wanted -- on the same table,
//     from the same rack. A real table can never do that.
//   * THE POOLTOOL ORACLE in its most useful form: diff two implementations
//     over an identical MATCH rather than over a staged shot.
//
// ── WHY THIS IS A THIRD LIBRARY ──────────────────────────────────────────────
//
// `slate_core` knows no game. `slate_rules` knows no coordinate -- deliberately
// and structurally, because `ShotResult` does not contain one. But a match must
// hold both: a rack seed and a ball-in-hand PLACEMENT are coordinates, and a
// call and a rule set are not.
//
// This is where they meet, and it is a separate library so that the meeting is
// visible in the build graph rather than in a review comment. `slate_game`
// links `slate_rules` and `slate_core`; neither links back. That is the same
// argument s7 used to make `slate_rules` a library rather than more files in
// the core, and it is the reason the rules module can still be trusted not to
// have grown a coordinate: it has nowhere to get one from.
//
// Still no GTK on this link line either. A match can be played, replayed and
// diffed with no screen attached, which is the AI player's whole requirement.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::game {

// ── One turn ─────────────────────────────────────────────────────────────────
// What a player did, and nothing about what came of it.
struct Turn {
    core::Strike strike;
    rules::Call  call;

    // Ball in hand. The rules can say the incoming player HAS it (Verdict
    // carries `ball_in_hand` and whether it is restricted behind the head
    // string) but not WHERE they put it, because where is a coordinate. So the
    // placement rides here, on the turn that used it.
    //
    // `placed == false` means the cue ball stayed where the last shot left it.
    // A replay that finds ball-in-hand owed and no placement recorded is a
    // malformed match, not a match with a default -- see replay().
    bool       placed = false;
    core::Vec3 placement;
};

// ── The match ────────────────────────────────────────────────────────────────
struct Match {
    // Version of the on-disk shape, not of the physics. A match that replays
    // differently under a different Slate is a bug in Slate; a match that
    // cannot be PARSED by a different Slate is a format change, and only the
    // second one is what this number is for.
    static constexpr int kFormat = 1;

    std::uint64_t  rack_seed = 0;
    rules::RuleSet rules     = rules::wpa_8ball();
    std::vector<Turn> turns;

    // Human-facing, optional, and deliberately not load-bearing: nothing in
    // replay() reads it.
    std::string note;
};

// ── What replaying one produces ──────────────────────────────────────────────
// The derived half, recomputed on demand and never written to a file.
struct Playback {
    // One entry per turn, in order. `shots[i]` is the full timeline of turn i,
    // so a scrubber has everything it needs: which shot, and `state_at(t)`
    // inside it.
    std::vector<core::Shot>     shots;
    std::vector<rules::Verdict> verdicts;

    rules::GameState state;         // where the game ended up

    // Replay stops at the first malformed turn rather than inventing a
    // recovery. `ok` false means the match asked for something it did not
    // record -- ball in hand with no placement, or a strike after the game was
    // already over. `error` says which.
    bool        ok = true;
    std::string error;
    std::size_t turns_played = 0;
};

// Play the match from the seed forward, recomputing every shot.
//
// DETERMINISM DEPENDS ON BALL ORDER, and this is the one non-obvious thing in
// the file. `simulate()` breaks exact ties on pair index, so the same
// arrangement handed over in a different vector order is not guaranteed to
// produce the same event list (core/Rack states this as a contract). Between
// shots, balls are potted and leave the table, which would renumber the
// indices. So the table is rebuilt into a CANONICAL order before every shot --
// cue ball first, then object balls by ascending id -- rather than being
// carried forward as whatever `final_balls` happened to be. Same order every
// time, from any starting point, so a replay from turn 0 and a replay resumed
// mid-match agree.
Playback replay(const Match& m);

// ── The file ─────────────────────────────────────────────────────────────────
// Line-based text, one turn per line. Text and not binary on purpose: a match
// is meant to be shared, diffed and read, and the whole file is a few hundred
// bytes so nothing is bought by packing it.
//
// Doubles are written with 17 significant digits, which is exactly enough to
// round-trip an IEEE-754 double through decimal without loss. That is not
// belt-and-braces: the claim this format makes is that a match reproduces BIT
// FOR BIT, and at 15 digits it would very nearly do so -- which is worse than
// failing, because the divergence would appear thirty collisions into a break
// and look like a physics bug.
void  write(const Match& m, std::ostream& os);
bool  read(Match& m, std::istream& is, std::string& error);

std::string to_string(const Match& m);
bool        from_string(Match& m, const std::string& text, std::string& error);

}  // namespace slate::game
