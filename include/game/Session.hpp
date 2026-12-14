#pragma once
#include "core/Ball.hpp"
#include "core/Shot.hpp"
#include "core/Strike.hpp"
#include "game/Match.hpp"
#include "rules/Rules.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// game/Session -- A MATCH BEING PLAYED, RATHER THAN ONE BEING READ.
//
// s8 made a match a value and s9 put a cue in a person's hand, and between them
// sat the thing neither could do alone: play a game. The head had a table that
// persisted and no idea whose turn it was; `slate_game` had turn order, ball in
// hand and the called pocket, and no way to receive a strike that a person had
// just made. This file is the middle.
//
// ── THE ONE IDEA: THE LIVE GAME **IS** THE REPLAY ────────────────────────────
//
// The obvious way to build this is a `Session` that keeps the game's state as
// a person plays, and a `replay()` that reconstructs it from a file. That is
// two implementations of one thing, and this project has now paid for that
// mistake four times: the rack was scenery until s3, the pockets were scenery
// until s6, the drawn pocket throat was 34 mm too wide until s7, and the aim
// preview was one refactor away from being a straightedge in s9. Every one of
// them was a second copy of a truth, free to drift, and every one of them drew
// something the solver disagreed with.
//
// So there is exactly one function that plays a turn:
//
//     TurnResult step(Position&, const Turn&, const RuleSet&)
//
// `replay()` is a fold of `step()` over a match's turns. `Session::play()` is
// one call to `step()` and an append. A live game and a replayed file cannot
// diverge because there is no second place for either to be computed -- and
// the suite states it as a number anyway: stepping N turns by hand leaves a
// position identical to `replay()`'s after N.
//
// The dividends are not extra work:
//
//   * UNDO IS FREE, and is the fold run one turn shorter. Nothing is
//     remembered, so nothing can be remembered wrongly (HANDOFF loose end 12).
//   * SAVING IS THE SESSION'S OWN MATCH. There is no export step that could
//     write down something other than what was played.
//   * AN AI PLAYER IS THE SAME CITIZEN AS THE MOUSE. The players in
//     game/Player.hpp have no display on their link line and produce match
//     files that are real games. They are players because they end in a
//     `Turn`, which is all a player has ever been in this codebase.
//
// ── WHAT THE HEAD MAY AND MAY NOT DO ─────────────────────────────────────────
//
// The head owns the pointer and the frame clock. It does NOT own whose turn it
// is, whether ball in hand is owed, or whether a placement is legal -- it asks.
// `check_placement()` exists so the head can colour a ghost ball red without
// keeping its own idea of what "red" means: it is the same predicate `step()`
// refuses on, so the picture the player places by cannot disagree with the
// answer they get. Same argument as `cue::play`'s `Extent`, one layer up.
//
// Vocabulary
// ----------
//   Position   -- where a match IS between turns: the arrangement, the rules'
//                 state, and what the incoming player is owed.
//   step()     -- the one place a turn is played.
//   Session    -- a Position, plus the Match that produced it.
//   Placement  -- why a ball-in-hand placement was refused, or Ok.
//   (the players themselves live in game/Player.hpp)
//
// Finding things
// --------------
//   "Where does a turn actually get played?"        -> step(), Session.cpp
//   "Where is 'that placement is illegal' decided?" -> check_placement()
//   "Where does the 8 come back up?"                -> respot_eight(), Session.cpp
//   "Where does a match get saved?"                 -> match_path()/save()
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::game {

// ── Where a match is between turns ───────────────────────────────────────────
//
// Everything the next turn needs and nothing it does not. Note what is ABSENT:
// no history, no shot, no verdict, no player counter. A position is a value,
// and two positions reached by different routes are the same position -- which
// is what makes undo a recomputation and a resumed match indistinguishable
// from one played straight through.
struct Position {
    // Canonical order: cue ball first, then object balls by ascending id.
    // Potted balls are DROPPED rather than kept with a flag, so "on the table"
    // is the vector's membership and not a field anybody has to read. See
    // Match.hpp on why the order is part of the initial condition.
    std::vector<core::Ball> balls;

    rules::GameState state;

    // What the incoming player is owed. The rules say THAT it is owed
    // (rules/Rules.hpp deliberately refuses to say where); this is the game
    // layer carrying that fact forward to the turn that will use it.
    bool ball_in_hand       = false;
    bool behind_head_string = false;

    static Position opening(std::uint64_t rack_seed);

    bool              cue_up() const;
    const core::Ball* find(int id) const;
};

// ── Ball in hand ─────────────────────────────────────────────────────────────
//
// The reasons a placement can be refused, as an enum rather than a bool,
// because the head has to say WHY to the person holding the ball.
enum class Placement {
    Ok,
    NotOwed,          // nobody granted ball in hand
    OffTable,         // the centre is not on the cloth
    InPocket,         // the centre is already through a mouth
    Occupied,         // it would overlap a ball that is already there
    WrongSide,        // in front of the head string, with a restricted grant
};

const char* to_string(Placement p);

// The one predicate. `step()` refuses on exactly this, and the head draws on
// exactly this, so the ghost the player places by and the answer they get are
// the same computation.
Placement check_placement(const Position& p, const core::Vec3& where);

// ── Spots ────────────────────────────────────────────────────────────────────
//
// Is a resting centre a place a ball could legally be? Bounds, pockets and
// overlap, with the clearance the solver's numerics want (core::kRackGap, the
// same 0.2 mm floor the rack carries -- one constant, one truth).
bool spot_free(const std::vector<core::Ball>& balls, const core::Vec3& centre,
               int ignore_id = -1);

// The same question with TWO balls excused, which is what a ghost ball needs:
// the cue ball, because the ghost is where it is going, and the object ball,
// because the ghost is exactly one diameter from it BY CONSTRUCTION and would
// otherwise reject every pot the geometry proposes (game/Player.hpp).
//
// An overload rather than a second predicate. "Is this centre a place a ball
// could be?" is one question, and a player that asked it its own way would be
// a second copy of the clearance rule -- the shape this project has paid for
// four times.
bool spot_free(const std::vector<core::Ball>& balls, const core::Vec3& centre,
               int ignore_a, int ignore_b);

// Where the 8 goes when a rule set sends it back up. The foot spot if it is
// free, and otherwise the nearest free centre ON THE LONG STRING, searched
// towards the foot rail first -- which is what WPA says, and what s8 left
// undone and s9 carried forward as loose end 9.
core::Vec3 respot_eight_at(const std::vector<core::Ball>& balls);

// The nearest legal placement to `desired`, searched outward. Used by the
// naive player and by the head's "just put it somewhere sensible" action; a
// person dragging a ghost ball does not need it, because they can see.
core::Vec3 nearest_placement(const Position& p, const core::Vec3& desired);

// ── One turn, played ─────────────────────────────────────────────────────────
struct TurnResult {
    core::Shot     shot;
    rules::Verdict verdict;

    // A refused turn leaves the position UNTOUCHED. That is asserted rather
    // than promised: a half-applied turn would be a game that could not be
    // replayed from its own file.
    bool        ok = true;
    std::string error;
};

// THE ONE PLACE A TURN IS PLAYED. Advances `p` on success; leaves it alone on
// failure.
TurnResult step(Position& p, const Turn& t, const rules::RuleSet& rules);

// ── A match being played ─────────────────────────────────────────────────────
class Session {
public:
    explicit Session(std::uint64_t rack_seed,
                     rules::RuleSet rules = rules::wpa_8ball());

    // Resume a match from its file: replay it and stand at the end of it. The
    // position this leaves is the fold's, not a reconstruction of one, which
    // is the property that makes "open a saved game and keep playing" the same
    // code path as "keep playing".
    static Session resume(const Match& m, std::string& error);

    // Play a turn AND record it. The recording is not a separate step a caller
    // could forget: a turn the session accepted is in the match by the time
    // this returns, and a turn it refused is not.
    TurnResult play(const Turn& t);

    // Drop the last turn and recompute. Returns false if there is nothing to
    // undo (HANDOFF loose end 12).
    bool undo();

    const Match&          match()     const { return m_match; }
    const Position&       position()  const { return m_pos; }
    const rules::RuleSet& rules()     const { return m_match.rules; }
    std::size_t           turns()     const { return m_match.turns.size(); }

    // The last verdict's sentence, for the HUD. Empty before the first turn.
    const std::string&    narrative() const { return m_narrative; }

private:
    Match       m_match;
    Position    m_pos;
    std::string m_narrative;
};

// ── The players ──────────────────────────────────────────────────────────────
//
// `naive_turn()` and `plan_turn()` moved to game/Player.hpp in s11, because a
// player is not a session: `Session` is a match being played, and it should not
// have to know that anybody is any good at pool. The definition is unchanged
// and is the only one this codebase has ever used -- a player is a function
// that ends in a `Turn`, and the mouse, a replayed file and a search are all
// the same kind of citizen.

// ── The file on disk ─────────────────────────────────────────────────────────
//
// One well-known path, deliberately, and no file chooser. A match is a few
// hundred bytes of text meant to be read, diffed and shared; a dialog is a UI
// session's work and would be the only part of this milestone that taught the
// project nothing. The path is published in the log and on the HUD so that a
// person can find the file with a shell, which is how they would want to share
// it anyway.
//
//   $SLATE_MATCH            if set
//   $XDG_DATA_HOME/slate/match.slate
//   $HOME/.local/share/slate/match.slate
//
// CONTAINED to $HOME or $TMPDIR, resolved first (CANON: path containment for
// sensitive verbs). The env var is the only caller-supplied path in Slate, and
// the containment rule is six lines whether it guards one verb or twenty.
std::string match_path();

// Exposed so the rule is assertable rather than merely applied. A refused
// `SLATE_MATCH` is not honoured and not fatal: `match_path()` falls back to
// the default, and the head publishes the path it actually used, so "not where
// I asked" is visible rather than silent.
bool path_is_contained(const std::string& path);

bool save(const Match& m, const std::string& path, std::string& error);
bool load(Match& m, const std::string& path, std::string& error);

}  // namespace slate::game
