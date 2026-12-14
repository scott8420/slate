#include "game/Session.hpp"

#include "core/Pocket.hpp"
#include "core/Rack.hpp"
#include "core/Table.hpp"
#include "core/Units.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>

namespace slate::game {

using core::Ball;
using core::Vec3;

namespace {

// ── The canonical table order ────────────────────────────────────────────────
// Cue ball first, then object balls by ascending id. simulate() breaks exact
// ties on pair index, so the order the balls are handed over in is part of the
// initial condition (core/Rack states it as a contract). Potting a ball would
// otherwise renumber everything behind it and a match resumed from the middle
// would not agree with one played from the start.
void canonicalise(std::vector<Ball>& balls) {
    std::sort(balls.begin(), balls.end(),
              [](const Ball& a, const Ball& b) { return a.id < b.id; });
}

bool behind_head_string(const Vec3& p) {
    return p.x <= core::table::head_string_x;
}

// The rectangle of centres that are unambiguously on the cloth. Conservative
// at the mouths BY CONSTRUCTION and not by accident: the pocket test below
// removes the corner and side openings, and what is left is a subset of the
// legal region. Slate is already "slightly stingy at the pocket lip" (HANDOFF
// loose end 5); a placement rule that is stingy in the same direction is the
// consistent answer, and the alternative -- point-in-polygon against the
// twelve-edge boundary loop -- would be a second reading of a shape the core
// already owns.
bool on_cloth(const Vec3& p) {
    const double R = core::phys::ball_radius;
    return std::abs(p.x) <= core::table::half_length - R &&
           std::abs(p.y) <= core::table::half_width  - R;
}

}  // namespace

// ── Position ─────────────────────────────────────────────────────────────────

Position Position::opening(std::uint64_t rack_seed) {
    Position p;
    p.state = rules::GameState::fresh();

    // ── s14: THE BREAK IS BALL IN HAND BEHIND THE HEAD STRING ───────────────
    // WPA gives the breaker the cue ball in hand behind the head string, and
    // until s14 Slate did not: `opening()` set the ball on the head spot and
    // owed nothing, so `check_placement` answered NotOwed and a click on the
    // table did nothing at all. Reported from play -- "there is no way to move
    // the cue ball" -- which is the report that finds a rule, not a bug.
    //
    // Every other piece already existed: `behind_head_string()`, the
    // WrongSide verdict, `nearest_placement`'s snap, the ghost ball coloured
    // by the predicate, the head string drawn on the cloth. Only the GRANT was
    // missing, and it was missing because the comment that used to live here
    // reasoned about replay honesty rather than about the rulebook.
    //
    // The head spot is still where the ball STARTS, because a position has to
    // put it somewhere and the head spot is legal. What changes is that the
    // breaker may now move it, and that the move is RECORDED -- which is the
    // point. A break played from a placement the player chose and a break
    // played from wherever the ball happened to sit are different games, and
    // only one of them replays.
    //
    // The cost is deliberate and is the reason this was a decision rather than
    // a fix: `step()` refuses a turn that owes a placement and records none, so
    // any match file whose first turn predates this line no longer replays.
    // That is s8's strictness working, aimed at the archive.
    p.ball_in_hand       = true;
    p.behind_head_string = true;
    p.balls.push_back(Ball::at(0, core::table::head_spot_x, 0.0));
    for (const Ball& b : core::rack_8ball(core::human_rack(rack_seed)))
        p.balls.push_back(b);
    canonicalise(p.balls);
    return p;
}

bool Position::cue_up() const { return find(rules::kCueId) != nullptr; }

const Ball* Position::find(int id) const {
    for (const Ball& b : balls)
        if (b.id == id) return &b;
    return nullptr;
}

// ── Placement ────────────────────────────────────────────────────────────────

const char* to_string(Placement p) {
    switch (p) {
        case Placement::Ok:        return "ok";
        case Placement::NotOwed:   return "no ball in hand was owed";
        case Placement::OffTable:  return "the placement is off the cloth";
        case Placement::InPocket:  return "the placement is in a pocket";
        case Placement::Occupied:  return "the placement overlaps a ball already there";
        case Placement::WrongSide: return "in front of the head string, and ball in "
                                          "hand is restricted behind it";
    }
    return "?";
}

bool spot_free(const std::vector<Ball>& balls, const Vec3& centre,
               int ignore_a, int ignore_b) {
    if (!on_cloth(centre))        return false;
    if (core::in_pocket(centre))  return false;

    // The clearance is core::kRackGap -- the same 0.2 mm floor the rack
    // carries, and for the same reason: two centres at exactly 2R are in
    // contact, and a contact at t = 0 is the one initial condition the solver
    // is entitled to reject. One constant, one truth (core/Rack.hpp).
    const double d_min = 2.0 * core::phys::ball_radius + core::kRackGap;
    for (const Ball& b : balls) {
        if (b.id == ignore_a || b.id == ignore_b || b.pocketed) continue;
        const double dx = b.r.x - centre.x, dy = b.r.y - centre.y;
        if (dx * dx + dy * dy < d_min * d_min) return false;
    }
    return true;
}

bool spot_free(const std::vector<Ball>& balls, const Vec3& centre, int ignore_id) {
    // -1 is not a ball id, so excusing it twice excuses nothing extra. One
    // implementation, and the single-ignore caller is a special case of it
    // rather than a copy.
    return spot_free(balls, centre, ignore_id, -1);
}

Placement check_placement(const Position& p, const Vec3& where) {
    if (!p.ball_in_hand)                      return Placement::NotOwed;
    if (!on_cloth(where))                     return Placement::OffTable;
    if (core::in_pocket(where))               return Placement::InPocket;
    if (p.behind_head_string && !behind_head_string(where))
                                              return Placement::WrongSide;
    // The cue ball does not block itself: ball in hand after a foul that was
    // not a scratch moves a ball that is already on the table.
    if (!spot_free(p.balls, where, rules::kCueId))
        return Placement::Occupied;
    return Placement::Ok;
}

// ── Spots ────────────────────────────────────────────────────────────────────

// WPA: the 8 goes on the foot spot; if that is occupied it goes on the long
// string as near as possible BELOW the spot -- towards the foot rail -- and
// above it only if there is no room below.
//
// s8 shipped the first half of that sentence and named the second as a
// simplification; s9 carried it forward as loose end 9. It is here because
// ball in hand made the search necessary anyway, and a respot that lands on
// top of another ball is an initial condition the solver may reject -- which
// would turn a rule into a crash.
Vec3 respot_eight_at(const std::vector<Ball>& balls) {
    const double R    = core::phys::ball_radius;
    const Vec3   spot = Vec3{core::table::foot_spot_x, 0.0, R};
    if (spot_free(balls, spot, rules::kEightId)) return spot;

    const double step = 0.001;                       // 1 mm
    const double span = core::table::half_length;    // the whole long string
    for (double d = step; d <= span; d += step) {
        const Vec3 down{spot.x + d, 0.0, R};         // towards the foot rail
        if (spot_free(balls, down, rules::kEightId)) return down;
        const Vec3 up{spot.x - d, 0.0, R};
        if (spot_free(balls, up, rules::kEightId)) return up;
    }
    return spot;   // unreachable on a table with sixteen balls; not asserted away
}

Vec3 nearest_placement(const Position& p, const Vec3& desired) {
    if (check_placement(p, desired) == Placement::Ok) return desired;

    const double R = core::phys::ball_radius;
    // Rings outward from where the player asked for. The step is a ball
    // radius, so the search cannot slip between two balls it should have
    // rejected, and the ring count covers the whole table.
    for (double rad = R; rad <= 3.0; rad += R) {
        for (int k = 0; k < 32; ++k) {
            const double a = k * (2.0 * M_PI / 32.0);
            const Vec3 c{desired.x + rad * std::cos(a),
                         desired.y + rad * std::sin(a), R};
            if (check_placement(p, c) == Placement::Ok) return c;
        }
    }
    return desired;   // nothing legal anywhere: the caller's problem, not a lie
}

// ── The one place a turn is played ───────────────────────────────────────────

TurnResult step(Position& p, const Turn& t, const rules::RuleSet& rules) {
    TurnResult out;
    auto fail = [&](const std::string& why) {
        out.ok    = false;
        out.error = why;
        return out;
    };

    if (p.state.over) return fail("the game was already over");

    if (!t.strike.on_ball())
        return fail("the tip is off the ball -- this is not a strike");

    // Everything below works on a COPY, and `p` is written exactly once, at
    // the end. A refused turn therefore leaves the position untouched by
    // construction rather than by care -- there is no partial write to undo.
    std::vector<Ball> balls = p.balls;

    // ── Ball in hand ────────────────────────────────────────────────────────
    if (t.placed) {
        const Placement why = check_placement(p, t.placement);
        if (why != Placement::Ok)
            return fail(std::string("cue ball placement refused: ") + to_string(why));

        // THE CUE BALL MAY NOT BE ON THE TABLE AT ALL. This is the line s8 and
        // s9 did not have: the inherited replay() overwrote an existing cue
        // ball and did nothing if there was none, so a match containing a
        // SCRATCH -- the one situation ball in hand exists for -- failed to
        // replay with "no cue ball on the table". Nothing caught it because
        // nothing had ever played a real game: both inherited placement
        // assertions measured a REFUSAL, and neither measured the feature
        // working.
        bool replaced = false;
        for (Ball& b : balls)
            if (b.id == rules::kCueId) {
                b = Ball::at(rules::kCueId, t.placement.x, t.placement.y);
                replaced = true;
                break;
            }
        if (!replaced)
            balls.push_back(Ball::at(rules::kCueId, t.placement.x, t.placement.y));
        canonicalise(balls);
    }

    bool cue_up = false;
    for (const Ball& b : balls)
        if (b.id == rules::kCueId) cue_up = true;

    // ── s14: THE REFUSAL BELONGS TO THE AMBIGUITY, NOT TO THE OWING ─────────
    // s8 refused ANY turn that owed ball in hand and recorded no placement:
    // "a match that says ball in hand and does not say where is not a match
    // with a default; it is a match that lost the shot." The reasoning is
    // right and the scope was too wide, and granting ball in hand at the
    // opening (above) is what exposed it.
    //
    // The thing being guarded against is a replay INVENTING a coordinate. That
    // can only happen when there is no cue ball to shoot -- after a scratch,
    // where the ball is off the table and the file is the only record of where
    // it came back. When the cue ball IS on the table, a turn that records no
    // placement is not missing information: the position is exactly where the
    // last shot left it, and the player declined to move. Declining is legal --
    // ball in hand says a player MAY place, not that they must -- so refusing
    // it was the rules layer inventing a requirement the rulebook does not
    // have, and it would have made the break unplayable the moment the break
    // started owing a placement.
    //
    // The message keeps the words "ball in hand" because that is what the
    // caller is being told about, and because the suite reads for them.
    if (!cue_up) {
        if (p.ball_in_hand)
            return fail("ball in hand was owed, no placement was recorded, "
                        "and there is no cue ball on the table");
        return fail("no cue ball on the table");
    }

    // ── The shot ────────────────────────────────────────────────────────────
    std::vector<Ball> shot_balls = balls;
    for (Ball& b : shot_balls)
        if (b.id == rules::kCueId) b = core::strike_ball(b, t.strike);

    out.shot = core::simulate(shot_balls, rules::kCueId);

    const rules::ShotReport rep = rules::read_shot(out.shot.result);
    rules::GameState after = p.state;
    out.verdict = rules::adjudicate(after, rep, t.call, rules);

    // ── The table, after ────────────────────────────────────────────────────
    std::vector<Ball> next;
    for (const Ball& b : out.shot.final_balls)
        if (!b.pocketed) next.push_back(b);

    if (out.verdict.respot_eight) {
        // The rules said the 8 comes back up; WHERE is this layer's business,
        // because a spot is a coordinate (rules/Rules.hpp says so explicitly).
        const Vec3 at = respot_eight_at(next);
        next.push_back(Ball::at(rules::kEightId, at.x, at.y));
    }

    canonicalise(next);

    p.balls              = std::move(next);
    p.state              = after;
    p.ball_in_hand       = out.verdict.ball_in_hand;
    p.behind_head_string = out.verdict.behind_head_string;

    return out;
}

// ── Session ──────────────────────────────────────────────────────────────────

Session::Session(std::uint64_t rack_seed, rules::RuleSet rules)
    : m_pos(Position::opening(rack_seed)) {
    m_match.rack_seed = rack_seed;
    m_match.rules     = rules;
}

Session Session::resume(const Match& m, std::string& error) {
    Session s(m.rack_seed, m.rules);
    for (const Turn& t : m.turns) {
        const TurnResult r = s.play(t);
        if (!r.ok) {
            error = "turn " + std::to_string(s.turns()) + ": " + r.error;
            return s;
        }
    }
    error.clear();
    return s;
}

TurnResult Session::play(const Turn& t) {
    TurnResult r = step(m_pos, t, m_match.rules);
    if (!r.ok) return r;

    // Recorded only on success, and recorded HERE rather than by the caller.
    // A match that could be missing a turn its position already reflects would
    // replay into a different game, which is the one thing the file format's
    // whole argument rests on not happening.
    m_match.turns.push_back(t);
    m_narrative = r.verdict.narrative;
    return r;
}

bool Session::undo() {
    if (m_match.turns.empty()) return false;
    m_match.turns.pop_back();

    // The fold, run one turn shorter. Nothing is remembered, so nothing can be
    // remembered wrongly: the position after undo is not a restored copy, it
    // is the same computation that produced it the first time.
    m_pos = Position::opening(m_match.rack_seed);
    m_narrative.clear();
    for (const Turn& t : m_match.turns) {
        const TurnResult r = step(m_pos, t, m_match.rules);
        if (r.ok) m_narrative = r.verdict.narrative;
    }
    return true;
}

// ── The file on disk ─────────────────────────────────────────────────────────

namespace {

std::string env_or(const char* key, const std::string& fallback) {
    const char* v = std::getenv(key);
    return (v && *v) ? std::string(v) : fallback;
}

std::string default_match_path() {
    const std::string home = env_or("HOME", "/tmp");
    const std::string xdg  = env_or("XDG_DATA_HOME", home + "/.local/share");
    return xdg + "/slate/match.slate";
}

}  // namespace

// CANON: path containment for sensitive verbs. Resolve first, then check the
// prefix -- symlink resolution before the comparison is the whole rule, because
// otherwise it has a one-line bypass. `weakly_canonical` resolves what exists
// and leaves the rest lexical, which is what a file that has not been written
// yet needs.
bool path_is_contained(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(fs::absolute(fs::path(path), ec), ec);
    if (ec) return false;

    const std::string home = env_or("HOME", "");
    const std::string tmp  = env_or("TMPDIR", "/tmp");

    auto under = [&](const std::string& root) {
        if (root.empty()) return false;
        const fs::path r = fs::weakly_canonical(fs::path(root), ec);
        if (ec) return false;
        auto ri = r.begin(), ai = abs.begin();
        for (; ri != r.end() && ai != abs.end(); ++ri, ++ai)
            if (*ri != *ai) return false;
        return ri == r.end();
    };

    return under(home) || under(tmp);
}

std::string match_path() {
    const char* env = std::getenv("SLATE_MATCH");
    if (env && *env && path_is_contained(env)) return env;
    // A refused path is not honoured and not fatal: the default is used, and
    // the head publishes which path it wrote, so "not where I asked" is
    // visible rather than silent.
    return default_match_path();
}

bool save(const Match& m, const std::string& path, std::string& error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);

    std::ofstream os(path, std::ios::trunc);
    if (!os) { error = "cannot open " + path + " for writing"; return false; }
    write(m, os);
    os.flush();
    if (!os) { error = "write failed to " + path; return false; }
    error.clear();
    return true;
}

bool load(Match& m, const std::string& path, std::string& error) {
    std::ifstream is(path);
    if (!is) { error = "cannot open " + path; return false; }
    return read(m, is, error);
}

}  // namespace slate::game
