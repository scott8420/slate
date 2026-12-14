#include "game/Player.hpp"

#include "core/Pocket.hpp"
#include "core/Shot.hpp"
#include "core/Strike.hpp"
#include "core/Table.hpp"
#include "core/Units.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>

namespace slate::game {

using core::Ball;
using core::Vec3;

// ── Which balls may be hit first ─────────────────────────────────────────────
//
// One function, both players. Before s11 this lived inside `naive_turn()`, and
// the planner would have needed the same eleven lines -- which is how two
// copies of a rule start, and this project has spent four sessions paying for
// copies of a truth.
bool legal_first_contact(const Position& p, int ball_id) {
    if (ball_id == rules::kCueId) return false;

    const rules::Group mine = p.state.group_for(p.state.player);
    const bool         open = p.state.table_open;
    const bool         on_8 = !open && p.state.cleared(p.state.player);

    if (on_8) return ball_id == rules::kEightId;
    if (open) return ball_id != rules::kEightId;
    return rules::group_of(ball_id) == mine;
}

namespace {

// The nearest legal ball to a point, or the nearest ball of any kind if nothing
// is legal. Both players want this and they want it to agree.
const Ball* nearest_target(const Position& p, const std::vector<Ball>& balls,
                           const Vec3& from) {
    const Ball* best = nullptr;
    double best_d2 = std::numeric_limits<double>::infinity();
    for (const Ball& b : balls) {
        if (b.id == rules::kCueId) continue;
        if (!legal_first_contact(p, b.id)) continue;
        const double dx = b.r.x - from.x, dy = b.r.y - from.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 < best_d2) { best_d2 = d2; best = &b; }
    }
    if (best) return best;

    // Nothing legal to aim at (the 8 is all that is left on an open table, or
    // the position is degenerate): aim at whatever is nearest and take the
    // foul. A player that refused to shoot would produce no turn at all, and a
    // turn is what the caller asked for.
    for (const Ball& b : balls) {
        if (b.id == rules::kCueId) continue;
        const double dx = b.r.x - from.x, dy = b.r.y - from.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 < best_d2) { best_d2 = d2; best = &b; }
    }
    return best;
}

}  // namespace

// ── A player with no screen ──────────────────────────────────────────────────

Turn naive_turn(const Position& p, const rules::RuleSet& rules) {
    (void)rules;
    Turn t;
    t.strike.speed = 2.5;      // medium: enough to reach a rail, short of a break
    t.strike.vert  = 0.0;
    t.strike.side  = 0.0;
    t.call         = rules::Call::none();

    Position work = p;         // for aiming only; never handed back

    if (p.ball_in_hand) {
        // The head spot, or the nearest legal centre to it. Behind the head
        // string by construction, so a restricted grant is satisfied without a
        // special case.
        const Vec3 want{core::table::head_spot_x, 0.0, core::phys::ball_radius};
        t.placement = nearest_placement(p, want);
        t.placed    = true;
        for (Ball& b : work.balls)
            if (b.id == rules::kCueId) b = Ball::at(rules::kCueId,
                                                   t.placement.x, t.placement.y);
        if (!work.cue_up())
            work.balls.push_back(Ball::at(rules::kCueId,
                                          t.placement.x, t.placement.y));
    }

    const Ball* cue = work.find(rules::kCueId);
    if (!cue) return t;        // nothing to shoot with; step() will say so

    const Ball* target = nearest_target(p, work.balls, cue->r);
    if (!target) return t;

    t.strike.aim = std::atan2(target->r.y - cue->r.y, target->r.x - cue->r.x);
    return t;
}

// ── A player that is trying ──────────────────────────────────────────────────

namespace {

// splitmix64, written out for the reason core/Rack gives at length: the
// standard library is not a reproducibility guarantee, so a player that drew
// from `std::normal_distribution` could shake its hand differently on two
// toolchains and produce a match file that does not replay.
struct Rng {
    std::uint64_t s;

    std::uint64_t next() {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    double uniform() {         // [0, 1), 53 bits
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }

    double gaussian() {        // Box-Muller, one of the pair
        const double u1 = std::max(uniform(), 1e-300);
        const double u2 = uniform();
        return std::sqrt(-2.0 * std::log(u1)) *
               std::cos(2.0 * 3.14159265358979323846 * u2);
    }
};

// The stream a turn shakes on. THE POSITION IS PART OF THE SEED, so consecutive
// turns of one game do not share a draw while the whole thing stays a pure
// function of its inputs -- the same trick core/Rack uses to be random-looking
// and perfectly replayable at once.
std::uint64_t stream_for(const Position& p, std::uint64_t seed) {
    std::uint64_t h = seed * 0x9E3779B97F4A7C15ULL + 0x243F6A8885A308D3ULL;
    h ^= static_cast<std::uint64_t>(p.balls.size()) * 0x100000001B3ULL;
    h ^= static_cast<std::uint64_t>(p.state.player + 1) * 0xC2B2AE3D27D4EB4FULL;
    for (const Ball& b : p.balls) {
        std::uint64_t bits;
        static_assert(sizeof(bits) == sizeof(b.r.x), "");
        std::memcpy(&bits, &b.r.x, sizeof(bits)); h = h * 0x100000001B3ULL ^ bits;
        std::memcpy(&bits, &b.r.y, sizeof(bits)); h = h * 0x100000001B3ULL ^ bits;
    }
    return h;
}

// One thing the search might do.
struct Candidate {
    int    ball   = -1;
    int    pocket = -1;
    Vec3   ghost;            // where the cue ball must be at contact
    Vec3   cue;              // where it is shot from
    bool   placed = false;   // ball in hand was used to put it there
    double aim    = 0.0;
    double cut    = 0.0;     // radians between the cue's line and the pot line
    double speed  = 1.0;
    double score  = 0.0;     // search ORDER only; never a claim about the shot
};

// Declared here and defined below, next to the search that is its other caller.
std::vector<Candidate> propose(const Position& p, double max_cut);

// The cue ball at `where`, ahead of the object balls, which is the canonical
// order step() will rebuild anyway (game/Match.hpp on why order is part of the
// initial condition).
std::vector<Ball> table_with_cue(const std::vector<Ball>& balls, const Vec3& where) {
    std::vector<Ball> out;
    out.reserve(balls.size() + 1);
    out.push_back(Ball::at(rules::kCueId, where.x, where.y));
    for (const Ball& b : balls)
        if (b.id != rules::kCueId) out.push_back(b);
    return out;
}

std::vector<Ball> struck(const std::vector<Ball>& balls, const core::Strike& s) {
    std::vector<Ball> out = balls;
    for (Ball& b : out)
        if (b.id == rules::kCueId) b = core::strike_ball(b, s);
    return out;
}

core::Strike strike_of(double aim, double speed) {
    core::Strike s;
    s.aim   = aim;
    s.speed = speed;
    s.vert  = 0.0;         // centre ball. Position play is not in this session.
    s.side  = 0.0;
    return s;
}

// ── THE SCREEN ───────────────────────────────────────────────────────────────
// "Is the line clear?" means "does the cue ball actually arrive at that ball?",
// and the only honest answer comes from the contact condition itself. This is
// the same call the head draws its aim line with (core/Shot.hpp), so the
// player's idea of a clear line and the picture a person sees cannot disagree.
bool reaches(const std::vector<Ball>& balls, const core::Strike& s, int target) {
    const core::Shot pre = core::simulate_to_first_contact(
        struck(balls, s), rules::kCueId, core::wpa_table());
    for (const core::Event& e : pre.result.events) {
        if (!core::is_contact(e.type)) continue;
        if (e.type != core::EventType::BallBall) return false;   // a rail first
        return (e.ball_a == rules::kCueId && e.ball_b == target) ||
               (e.ball_b == rules::kCueId && e.ball_a == target);
    }
    return false;    // nothing touched at all
}

// ── THE CONFIRM ──────────────────────────────────────────────────────────────
// The candidate's own event list, read by `read_shot()` and judged by
// `adjudicate()` against a COPY of the game state. The player therefore has no
// opinion of its own about a foul, a scratch or a lost game: it asks the module
// that owns the question, which is the same module that will judge the turn for
// real a moment later.
struct Judged {
    bool           legal = false;
    bool           potted_call = false;
    rules::Verdict verdict;

    // ── s12: THE TABLE THE TURN LEAVES ──────────────────────────────────────
    // The whole point of the session. s11 returned the three fields above and
    // let the `core::Shot` -- `final_balls` and all -- go out of scope at the
    // closing brace, which is why its player could choose WHICH pot and never
    // where the cue ball finished.
    bool     ok = false;      // the turn was well-formed; step() accepted it
    Position after;
};

// ── THE CONFIRM: PLAY IT, AGAINST A COPY ─────────────────────────────────────
//
// s11 ran `simulate`, `read_shot` and `adjudicate` here by hand. That was HALF
// A COPY of `Session::step()`, which does those three and then four more it did
// not: drops potted balls, respots the 8, canonicalises the order, and carries
// `ball_in_hand` forward from the verdict. A player scoring a position that
// `step()` would have built differently is a player planning for a table that
// will not be there.
//
// So the candidate is PLAYED, through the one place a turn is played, against a
// COPY of the position. Nothing here advances a game: `after` starts as a copy
// and `step()` writes it exactly once. What comes back is not an extract from
// the shot -- it is the position, built by the function that will build it for
// real a moment later.
Judged judge(const Position& p, const Turn& t, const rules::RuleSet& rules) {
    Judged out;
    out.after = p;                          // a copy: `p` is never touched
    const TurnResult res = step(out.after, t, rules);

    out.ok = res.ok;
    if (!res.ok) return out;                // a refused turn is a rejected candidate

    out.verdict = res.verdict;
    out.legal   = res.verdict.legal();

    // Whether the call was FILLED is a fact about the event list, and
    // `read_shot` is the function that reads event lists. Asking it twice is
    // two evaluations of one truth, which is the opposite of the two
    // descriptions this file exists to avoid.
    if (t.call.named()) {
        const rules::ShotReport rep = rules::read_shot(res.shot.result);
        for (const rules::Pot& pot : rep.pots)
            if (pot.ball == t.call.ball && pot.pocket == t.call.pocket)
                out.potted_call = true;
    }
    return out;
}

// ── THE LOOKAHEAD: IS THERE A POT FROM THERE ─────────────────────────────────
//
// One ply, and SCREENS ONLY. The question "what does this position offer" is
// the question `propose()` answers, so the lookahead is the search's own first
// two stages run against the table the candidate leaves -- not a new mechanism
// and not a second opinion about what a clear line is.
//
// Budgeted, because a sweep is not a screen. Measured in the Debug build on 24
// mid-game tables: one screen costs 0.12 ms, but a full sweep is 17.5 of them
// and costs 2.04 ms -- about two complete simulations. Scoring six candidates
// with an unbudgeted sweep would put ~12 ms on every turn against the 1.8 ms a
// whole plan costs today. So the lookahead screens the best `budget` proposals
// and stops, which is affordable precisely because `propose()` returns them in
// the order the top-level search would try them.
struct Look {
    bool   pot   = false;    // a proposal survived the screen: there IS a shot
    double cut   = 0.0;      // the straightest one, radians
    double reach = 0.0;      // to the nearest legal ball, when there is no pot
    int    shots = 0;        // how many reachable pots, within the budget
    int    screens = 0;
};

Look look_ahead(const Position& p, double max_cut, int budget) {
    Look out;

    const std::vector<Candidate> next = propose(p, max_cut);
    for (const Candidate& c : next) {
        if (out.screens >= budget) break;
        const std::vector<Ball> balls = c.placed ? table_with_cue(p.balls, c.cue)
                                                 : p.balls;
        ++out.screens;
        if (!reaches(balls, strike_of(c.aim, c.speed), c.ball)) continue;

        // `propose()` sorted straight-before-thin, so the FIRST survivor is the
        // straightest reachable pot. The loop does not stop there, because how
        // MANY shots a position offers is the other half of what makes it good:
        // one thin pot and nothing else is a position one bad roll from a
        // safety, and the count is free once the screens are being spent
        // anyway.
        if (!out.pot) { out.pot = true; out.cut = c.cut; }
        ++out.shots;
    }

    // No pot from here. How far the cue ball is from anything it is allowed to
    // hit is the honest remainder: it separates "left safe on the wrong side of
    // the table" from "left with nothing but a tap-in that happens to be
    // blocked", and it costs no simulation at all.
    const Ball* cue = p.find(rules::kCueId);
    if (!cue) return out;
    double best = std::numeric_limits<double>::infinity();
    for (const Ball& b : p.balls)
        if (b.id != rules::kCueId && legal_first_contact(p, b.id))
            best = std::min(best, std::hypot(b.r.x - cue->r.x, b.r.y - cue->r.y));
    out.reach = std::isfinite(best) ? best : 0.0;
    return out;
}

// ── THE SCORE ────────────────────────────────────────────────────────────────
//
// Three bands, and the ordering between them matters more than the arithmetic
// inside any of them:
//
//   WON          nothing beats ending the game. A candidate that wins is taken
//                whatever it leaves, because there is no "after" to leave.
//   A POT        the cue ball finishes where another pot exists. Straighter is
//                better, which is the one thing every pool player agrees on.
//   NOTHING      no pot from there. Nearer to a legal ball beats further, so a
//                bad position still ranks against other bad positions.
//
// Deliberately NOT tuned. The bands are separated by construction rather than
// by weights that would need calibrating, and the only comparison inside a band
// is a single measured quantity. A scoring function with four terms and four
// coefficients would be a thing nobody could later say was wrong.
double score_of(const Judged& j, const Position& me, double max_cut, int budget,
                int& screens_out, Look& look_out) {
    if (j.verdict.game_over)
        return j.verdict.winner == me.state.player ? 1e9 : -1e9;

    // The rules did not keep the shooter here, so the position being scored is
    // the OPPONENT's. Giving up the table is worse than any table kept.
    if (!j.verdict.continues) return -1e6;

    const Look la = look_ahead(j.after, max_cut, budget);
    screens_out += la.screens;
    look_out = la;
    // Straightness of the best reachable pot, and NOTHING ELSE in the band.
    //
    // The obvious richer scalar -- how many pots the position offers, then how
    // straight the best one is -- was written, measured over 40 seeds against
    // this one, and is not shipped: it finished at 673 turns against this
    // scalar's 657, having cost the same. `la.shots` is still counted and still
    // reported on the `Plan`, because "what did it leave itself" is worth
    // answering even when it is not worth scoring, and because a number that
    // has been measured is a better inheritance than one that has not.
    if (la.pot) return 1000.0 - la.cut;
    return -la.reach;                        // metres, so always below the pot band
}

// ── PROPOSE, AS A FUNCTION ───────────────────────────────────────────────────
// Lifted out of `plan()` in s12 because the LOOKAHEAD asks the same question of
// a different table: "what pots does this position offer?". Two copies of that
// loop would be two answers free to drift -- the exact shape this file's header
// spends thirty lines refusing -- so there is one, and the search and the
// lookahead are two callers of it.
//
// Returned SORTED, straight before thin and near before far, because that order
// is what makes a budget meaningful: a caller that can only afford four screens
// should spend them on the four most promising proposals rather than the first
// four the loops happened to emit.
std::vector<Candidate> propose(const Position& p, double max_cut) {
    const double R = core::phys::ball_radius;
    const Ball*  cue_now = p.find(rules::kCueId);
    std::vector<Candidate> cands;

    for (const Ball& b : p.balls) {
        if (b.id == rules::kCueId) continue;
        if (!legal_first_contact(p, b.id)) continue;

        for (const core::Pocket& q : core::pockets()) {
            const double px = q.centre.x - b.r.x, py = q.centre.y - b.r.y;
            const double d2 = std::hypot(px, py);
            if (d2 < 1e-9) continue;
            const Vec3 dir{px / d2, py / d2, 0.0};
            const Vec3 ghost{b.r.x - 2.0 * R * dir.x, b.r.y - 2.0 * R * dir.y, R};

            // The ghost has to be a place a ball could BE, and that question
            // belongs to the game layer's own clearance predicate with the cue
            // ball and the target excused (game/Session.hpp).
            if (!spot_free(p.balls, ghost, rules::kCueId, b.id)) continue;

            // Where the cue ball shoots from. Ball in hand is the interesting
            // case: rather than the head spot, the planner puts it ON THE POT
            // LINE, which is a straight-in shot and the strongest use a player
            // has for the ball in their hand.
            std::vector<std::pair<Vec3, bool>> froms;
            if (p.ball_in_hand) {
                for (double back : {0.30, 0.50, 0.75, 0.15}) {
                    const Vec3 c{ghost.x - back * dir.x, ghost.y - back * dir.y, R};
                    if (check_placement(p, c) == Placement::Ok) {
                        froms.emplace_back(c, true);
                        break;               // the first legal stand-off will do
                    }
                }
            } else if (cue_now) {
                froms.emplace_back(cue_now->r, false);
            }
            if (froms.empty()) continue;

            for (const auto& [from, placed] : froms) {
                const double gx = ghost.x - from.x, gy = ghost.y - from.y;
                const double d1 = std::hypot(gx, gy);
                if (d1 < 1e-6) continue;

                // The cut angle, which is the whole of what makes a pot easy or
                // silly: the angle between the line the cue ball travels and
                // the line the object ball must leave on.
                const double cosc = (gx * dir.x + gy * dir.y) / d1;
                const double cut  = std::acos(std::clamp(cosc, -1.0, 1.0));
                if (!(cut < max_cut)) continue;

                Candidate c;
                c.ball   = b.id;
                c.pocket = q.index;
                c.ghost  = ghost;
                c.cue    = from;
                c.placed = placed;
                c.aim    = std::atan2(gy, gx);
                c.cut    = cut;
                // Enough to carry the object ball to the mouth and no more.
                // mu_roll is small, so under-hitting is rarely the failure;
                // over-hitting is, because a fast cue ball finds a pocket of
                // its own. The cut divisor is the energy the tangent takes
                // away, and the whole expression is a STARTING POINT the
                // confirm either accepts or throws out.
                c.speed  = std::clamp((0.55 + 0.30 * (d1 + d2)) /
                                          std::max(std::cos(cut), 0.35),
                                      0.9, 3.2);
                // Search order: straight before thin, near before far. A
                // heuristic about which candidate to TRY, never about which is
                // good -- the solver settles that.
                c.score  = cut + 0.12 * (d1 + d2);
                cands.push_back(c);
            }
        }
    }

    std::sort(cands.begin(), cands.end(),
              [](const Candidate& a, const Candidate& b) { return a.score < b.score; });
    return cands;
}

}  // namespace

Plan plan(const Position& p, const rules::RuleSet& rules, const PlanOptions& opt) {
    Plan out;
    out.turn.strike = strike_of(0.0, 2.0);
    out.turn.call   = rules::Call::none();

    const double R = core::phys::ball_radius;   // the fallback's placement uses it

    // ── s16: THE BREAK IS A NAMED SHOT, NOT A SEARCH ────────────────────────
    //
    // Open since s11: the AI fouled the opening turn of EVERY game. Measured
    // before this branch was written -- 20 seeds, 20 breaks, 20 fouls, all
    // `NoRail`, all at speed 2.00. That number is the tell: 2.0 is the SAFETY
    // fallback's speed. The player was reaching the rack, finding no pot,
    // finding no safety either, and tapping the apex ball at two metres a
    // second, which drives nobody to a cushion.
    //
    // It could not have gone otherwise, and that is the finding rather than
    // the bug. Both existing searches ask questions a rack cannot answer:
    // `propose()` wants a clear line from a ball to a mouth and a rack has
    // none, and the safety search wants ONE ball to a rail where a legal
    // break needs FOUR. A search over the wrong question does not fail
    // loudly; it returns nothing and the fallback takes the foul.
    //
    // So the break is not searched for. It is the shot every player on earth
    // already knows -- cue ball behind the head string, square into the apex,
    // hard -- and the only open question is WHERE ALONG THE STRING, which is
    // a handful of offsets rather than a search space.
    //
    // THE THREE STAGES ARE UNCHANGED, and that is the point of writing it
    // here rather than as a special case somewhere else. Geometry proposes
    // the offsets; `reaches()` screens that the cue ball actually arrives at
    // the rack; `judge()` confirms with the adjudicator. The player still
    // cannot assert its own break is legal -- it asks the module that owns
    // the question, exactly as the pot search does.
    if (!p.state.broken) {
        // Straight first, then increasingly cut, alternating sides. A square
        // break spreads the rack best; the offsets are what is tried when the
        // pose leaves the apex badly presented.
        //
        // THE FIRST LEGAL BREAK IS TAKEN, and there is no scoring loop here on
        // purpose. s12's argument for scoring was that the first pot in a
        // sorted order says nothing about the table it leaves -- true of a pot
        // and false of a break, because a break's whole job is to leave a
        // table nobody can predict. A score would be a number with no question
        // behind it, and this file has a field (`took_first`) that exists
        // precisely because a scoring search that changes nothing is worse
        // than none.
        // A HARD NUMBER RATHER THAN `cue::max_speed`, because `slate_game`
        // does not link `slate_cue` and must not start: the cue is a head's
        // idea of a stick and a player has no stick. 7.5 m/s is the firm break
        // the suite's own rack section uses to assert four balls to a rail --
        // the same shot, from the same authority, rather than a second number.
        constexpr double kBreakSpeed = 7.5;
        static const double kOffsets[] = { 0.0, 0.06, -0.06, 0.12, -0.12, 0.18 };

        for (const double dy : kOffsets) {
            if (out.confirmed >= opt.max_breaks) break;

            // Behind the head string BY CONSTRUCTION -- the head spot is the
            // string -- so a restricted grant is satisfied without a special
            // case, the same argument the safety fallback's placement makes.
            const Vec3 want{core::table::head_spot_x, dy, R};
            const Vec3 where = nearest_placement(p, want);

            std::vector<Ball> balls = table_with_cue(p.balls, where);
            const Ball* cue = nullptr;
            for (const Ball& b : balls) if (b.id == rules::kCueId) cue = &b;
            if (!cue) break;

            const Ball* t = nearest_target(p, balls, cue->r);
            if (!t) break;

            // Full-blooded. A break is the one shot in 8-ball where speed is
            // the whole of the intent, and the rail requirement is written in
            // fours precisely to say so.
            const double aim = std::atan2(t->r.y - cue->r.y, t->r.x - cue->r.x);
            const core::Strike s = strike_of(aim, kBreakSpeed);

            ++out.screened;
            if (!reaches(balls, s, t->id)) continue;   // the rack is not there

            Turn cand;
            cand.strike    = s;
            cand.call      = rules::Call::none();   // nobody calls a break
            cand.placed    = true;
            cand.placement = where;

            ++out.confirmed;
            const Judged j = judge(p, cand, rules);
            if (!j.ok || !j.legal) continue;

            out.turn  = cand;
            out.broke = true;
            out.safe  = true;
            // What the break did, read off the table the SESSION built rather
            // than counted here -- one authority for "how many went down".
            out.break_pots = static_cast<int>(p.balls.size()) -
                             static_cast<int>(j.after.balls.size());
            break;
        }

        if (!out.broke) {
            // Nothing confirmed legal. Take the square break anyway: a foul on
            // a break the player MEANT is a different thing from a tap it fell
            // into, and the caller asked for a turn.
            const Vec3 want{core::table::head_spot_x, 0.0, R};
            const Vec3 where = nearest_placement(p, want);
            std::vector<Ball> balls = table_with_cue(p.balls, where);
            const Ball* cue = nullptr;
            for (const Ball& b : balls) if (b.id == rules::kCueId) cue = &b;
            const Ball* t = cue ? nearest_target(p, balls, cue->r) : nullptr;
            if (cue && t) {
                out.turn.strike = strike_of(
                    std::atan2(t->r.y - cue->r.y, t->r.x - cue->r.x), kBreakSpeed);
                out.turn.placed    = true;
                out.turn.placement = where;
            }
        }

        // The tremor still applies -- a break is a shot a hand plays.
        if (opt.aim_error > 0.0) {
            Rng rng{stream_for(p, opt.seed)};
            out.turn.strike.aim += opt.aim_error * rng.gaussian();
        }
        return out;
    }

    // ── PROPOSE ─────────────────────────────────────────────────────────────
    // Geometry, and geometry only, and shared with the lookahead below.
    std::vector<Candidate> cands = propose(p, opt.max_cut);
    out.proposals = static_cast<int>(cands.size());

    // ── SCREEN, THEN CONFIRM, THEN CHOOSE ───────────────────────────────────
    //
    // s11 broke out of this loop at the first candidate that confirmed. That is
    // the whole of why its longest run was six: the first pot in a search order
    // sorted straight-before-thin is a fine pot and says nothing at all about
    // what the table looks like afterwards.
    //
    // s12 keeps going, scores each survivor by the position it leaves, and
    // takes the best. `max_confirms` therefore changes meaning -- from "give up
    // after six" to "look at up to six and choose" -- which is a real cost
    // change and is named here rather than discovered in a profile.
    bool   have_best = false;
    double best      = 0.0;
    int    survivors = 0;
    Turn   best_turn;
    const Candidate* best_c = nullptr;

    for (const Candidate& c : cands) {
        if (out.confirmed >= opt.max_confirms) break;

        const std::vector<Ball> balls = c.placed ? table_with_cue(p.balls, c.cue)
                                                 : p.balls;
        const core::Strike s = strike_of(c.aim, c.speed);

        ++out.screened;
        if (!reaches(balls, s, c.ball)) continue;   // something else is in the way

        Turn cand;
        cand.strike      = s;
        cand.call.ball   = c.ball;
        cand.call.pocket = c.pocket;
        cand.placed      = c.placed;
        if (c.placed) cand.placement = c.cue;

        ++out.confirmed;
        const Judged j = judge(p, cand, rules);
        if (!j.ok || !j.legal || !j.potted_call) continue;
        // A legal verdict already excludes a scratch (Foul::Scratch), so the
        // player cannot confirm a pot that puts the cue ball down. Losing the
        // game on the 8 is not a foul, so it is refused separately.
        if (j.verdict.game_over && j.verdict.winner != p.state.player) continue;

        ++survivors;

        // `max_lookahead == 0` is s11's player, exactly: the first pot that
        // confirms is taken and nothing is scored. It is kept reachable because
        // it is the BASELINE the sweep compares against, and a baseline that
        // quietly acquires position play is a comparison that measures nothing.
        if (opt.max_lookahead <= 0) {
            have_best        = true;
            best             = 0.0;
            best_turn        = cand;
            best_c           = &c;
            out.after        = j.after;
            out.predicted    = true;
            out.took_first   = true;
            break;
        }

        ++out.scored;
        Look la;
        const double sc = score_of(j, p, opt.max_cut, opt.max_lookahead,
                                   out.screened, la);

        if (!have_best || sc > best) {
            if (have_best) out.runner_up = best;   // what the new leader beat
            have_best       = true;
            best            = sc;
            best_turn       = cand;
            best_c          = &c;
            out.left_shots  = la.shots;
            out.left_cut    = la.cut;
            out.after       = j.after;
            out.predicted   = true;
            out.took_first  = (survivors == 1);
        } else if (sc > out.runner_up || out.scored == 1) {
            out.runner_up = sc;
        }
    }

    if (have_best && best_c) {
        out.potting     = true;
        out.ball        = best_c->ball;
        out.pocket      = best_c->pocket;
        out.cut         = best_c->cut;
        out.score       = best;
        if (out.scored <= 1) out.runner_up = best;
        out.turn.strike = best_turn.strike;
        out.turn.call   = best_turn.call;
        out.turn.placed = best_turn.placed;
        if (best_turn.placed) out.turn.placement = best_turn.placement;
    }

    // ── NO POT: A LEGAL SHOT, IF ONE CAN BE FOUND ───────────────────────────
    if (!out.potting) {
        // Ball in hand still has to be spent somewhere, and with no pot on the
        // table the naive answer -- the nearest legal centre to the head spot
        // -- is the right one: it is behind the head string by construction,
        // so a restricted grant is satisfied without a special case.
        Position work = p;
        if (p.ball_in_hand) {
            const Vec3 want{core::table::head_spot_x, 0.0, R};
            out.turn.placement = nearest_placement(p, want);
            out.turn.placed    = true;
            work.balls = table_with_cue(p.balls, out.turn.placement);
        }

        const Ball* cue = work.find(rules::kCueId);
        if (!cue) return out;      // nothing to shoot with; step() will say so

        // Every legal ball, nearest first, at a speed that reaches a rail. The
        // first one the adjudicator calls legal is taken. This is not a safety
        // -- it does not think about where the cue ball finishes -- it is the
        // difference between a miss and a foul, which is worth four candidates
        // of search.
        std::vector<const Ball*> targets;
        for (const Ball& b : work.balls)
            if (b.id != rules::kCueId && legal_first_contact(p, b.id))
                targets.push_back(&b);
        std::sort(targets.begin(), targets.end(),
                  [&](const Ball* a, const Ball* b) {
                      return std::hypot(a->r.x - cue->r.x, a->r.y - cue->r.y) <
                             std::hypot(b->r.x - cue->r.x, b->r.y - cue->r.y);
                  });

        int tried = 0;
        for (const Ball* t : targets) {
            if (tried >= opt.max_safeties) break;
            const double aim = std::atan2(t->r.y - cue->r.y, t->r.x - cue->r.x);
            const core::Strike s = strike_of(aim, 2.0);
            ++out.screened;
            if (!reaches(work.balls, s, t->id)) continue;
            ++tried;
            ++out.confirmed;

            // The same `step()` the pot search uses, carrying the placement on
            // the turn rather than pre-applying it to a ball vector -- so the
            // fallback and the pot search agree about what a turn IS.
            Turn cand;
            cand.strike    = s;
            cand.call      = rules::Call::none();
            cand.placed    = out.turn.placed;
            cand.placement = out.turn.placement;

            const Judged j = judge(p, cand, rules);
            if (!j.ok || !j.legal) continue;
            out.safe        = true;
            out.turn.strike = s;
            out.turn.call   = rules::Call::none();
            break;
        }

        if (!out.safe) {
            // Nothing legal was found. Take the naive aim and the foul: a turn
            // is what the caller asked for, and a player that returned no turn
            // would stall a game rather than lose a point.
            const Ball* t = nearest_target(p, work.balls, cue->r);
            if (t) out.turn.strike =
                strike_of(std::atan2(t->r.y - cue->r.y, t->r.x - cue->r.x), 2.0);
        }
    }

    // ── THE HAND ────────────────────────────────────────────────────────────
    // Applied LAST, on purpose. The player has already chosen the shot and
    // named the pocket; the tremor is what happens between deciding and
    // striking, which is where a real miss lives. The call is NOT re-derived
    // afterwards, so a shaky player misses pots it called -- the branch of the
    // rules nothing in Slate had ever walked.
    if (opt.aim_error > 0.0) {
        Rng rng{stream_for(p, opt.seed)};
        out.turn.strike.aim += opt.aim_error * rng.gaussian();
    }

    return out;
}

Turn plan_turn(const Position& p, const rules::RuleSet& rules,
               const PlanOptions& opt) {
    return plan(p, rules, opt).turn;
}

}  // namespace slate::game
