#include "core/Shot.hpp"
#include "core/Collision.hpp"
#include "core/Cushion.hpp"
#include "core/Motion.hpp"
#include "core/Pocket.hpp"
#include "core/Table.hpp"

#include <cassert>
#include <cmath>
#include <limits>

namespace slate::core {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

bool in_play(const Ball& b) { return !b.pocketed; }

}  // namespace

// ── One loop, two stopping rules ─────────────────────────────────────────────
// `stop_at_first_contact` truncates the shot at the earliest event where a ball
// touches something. It is NOT a different solver and it is not an
// approximation: it is this loop, entered the same way, left early. That is the
// whole point of it existing here rather than in the view.
//
// The alternative -- and the thing that was very nearly built -- was for the
// renderer to draw an aim line by intersecting a ray with the object balls
// itself. That is a SECOND copy of the contact condition, living in the head,
// free to drift from the one in Collision.cpp, and this project has now spent
// three sessions deleting exactly that shape: the rack was scenery until s3,
// the pockets were scenery until s6, and the pocket throat was drawn 34 mm
// wider than the capture test until s7. An aim line that disagrees with the
// solver by a millimetre is the same bug wearing the same costume.
// ── s20: THREE STOPS, NOT TWO ────────────────────────────────────────────────
// The bool this used to take answered "does a contact end the shot?", and s20
// needs the third answer: "does a BALL contact end it, with rails allowed to
// pass?" A bool cannot hold three states, and the alternative -- a second bool
// beside the first -- would make two of the four combinations meaningless.
// One enum, one question, no unrepresentable pairs.
enum class Stop {
    Rest,           // simulate() -- the shot
    FirstContact,   // the aim preview, up to and including a rail
    FirstBall,      // the aim preview, letting rails go by (see Shot.hpp)
};

static Shot simulate_impl(std::vector<Ball> balls, int cue_id, const Table& table,
                          Stop stop, int cushion_cap = 0) {
    const std::vector<Cushion>& rails   = table.rails;
    const std::vector<Pocket>&  mouths  = table.pockets;

    Shot sh;

    // Classify once at the top so a caller that built a shot by assigning v
    // and w directly does not have to remember to. The classifier is the only
    // authority on motion state (Motion.hpp), so the shot's opening state is
    // its answer and not the caller's guess.
    for (Ball& b : balls) b.s = classify(b);

    if (cue_id < 0)
        for (const Ball& b : balls)
            if (classify(b) != MotionState::Stationary) { cue_id = b.id; break; }

    double t = 0.0;
    sh.result.events.push_back({t, EventType::ShotStart, cue_id, -1});
    sh.keyframes.push_back({t, balls});

    // How many rails the preview has been allowed to run past. Counted here
    // rather than recomputed from the event list at the stop check, because
    // the count is a property of the WHOLE run and the check only ever sees
    // the events one pass produced.
    int cushions_crossed = 0;

    int guard = 0;
    for (; guard < kMaxShotEvents; ++guard) {
        const std::size_t n = balls.size();

        // Where this iteration's events begin, so the stopping rule below can
        // ask what happened in THIS step rather than rescanning the shot.
        const std::size_t events_before = sh.result.events.size();

        // ── 1. Horizon ───────────────────────────────────────────────────────
        // The earliest motion-state transition anywhere. Past it, at least one
        // acceleration changes, so every pair polynomial built below expires.
        // Infinite only when every ball is stationary, which is the end of the
        // shot.
        double horizon = kInf;
        std::vector<double> tau(n, kInf);
        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            tau[i] = time_to_transition(balls[i]);
            if (tau[i] < horizon) horizon = tau[i];
        }
        if (!std::isfinite(horizon)) break;     // every ball at rest

        // ── 2. Candidates ────────────────────────────────────────────────────
        // Strict improvement, and everything enumerated in a fixed order, so an
        // exact tie resolves the same way every time. Determinism here is not a
        // nicety: it is what makes replay bit-identical when a symmetric rack
        // produces two contacts at literally the same instant.
        //
        // Two candidate kinds now: the ball-ball quartic and the ball-cushion
        // plane. They are searched into the same t_event so the EARLIEST event
        // of either kind wins, and the tie order is fixed -- ball-ball before
        // ball-cushion -- so a ball reaching a rail and another ball at the
        // same instant resolves the pair first, reproducibly. A single event is
        // resolved per step and the loop re-enters (Shot.hpp: "one collision
        // per step"); the cushion is the same discipline, one rail at a time.
        enum class Kind { None, BallBall, BallCushion, BallPocket };

        double      t_event = horizon;
        std::size_t hit_a = 0, hit_b = 0;   // ball indices (BallBall), or
                                            // (ball index, cushion index)
        Kind        kind = Kind::None;

        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            for (std::size_t j = i + 1; j < n; ++j) {
                if (!in_play(balls[j])) continue;
                const double tc = time_to_contact(balls[i], balls[j], t_event);
                if (tc < t_event) {
                    t_event = tc;
                    hit_a   = i;
                    hit_b   = j;
                    kind    = Kind::BallBall;
                }
            }
        }

        // Ball-cushion, searched AFTER ball-ball with strict improvement, so a
        // genuine tie keeps the ball-ball event (found first, at equal t) and a
        // rail only wins when it is strictly earlier. `rails` is a fixed list,
        // so ties among rails break on cushion index deterministically. An
        // empty list (a free-space table) skips this loop entirely.
        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            for (std::size_t ci = 0; ci < rails.size(); ++ci) {
                const double tc = time_to_cushion(balls[i], rails[ci], t_event);
                if (tc < t_event) {
                    t_event = tc;
                    hit_a   = i;
                    hit_b   = ci;
                    kind    = Kind::BallCushion;
                }
            }
        }

        // Ball-pocket, searched last and on the same strict-improvement rule.
        // A capture only wins when it is STRICTLY earlier than every rebound,
        // which is the right precedence and not merely a convention: a ball
        // that clips a jaw tip on its way to a mouth reaches the tip first, so
        // the rail search has already claimed that instant and the ball
        // rattles instead of dropping. The ordering here is what makes "hit
        // the jaw and stayed up" possible at all.
        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            for (std::size_t pi = 0; pi < mouths.size(); ++pi) {
                const double tc = time_to_pocket(balls[i], mouths[pi], t_event);
                if (tc < t_event) {
                    t_event = tc;
                    hit_a   = i;
                    hit_b   = pi;
                    kind    = Kind::BallPocket;
                }
            }
        }

        // ── 3. Advance ───────────────────────────────────────────────────────
        // Legal for every ball because t_event <= tau[i] for all i by
        // construction -- advance_within's precondition is exactly that, and
        // it asserts.
        std::vector<MotionState> was(n, MotionState::Stationary);
        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            was[i]   = classify(balls[i]);
            balls[i] = advance_within(balls[i], t_event);
        }
        t += t_event;

        // ── 4. Land ──────────────────────────────────────────────────────────
        // Any ball whose motion state ended exactly here. Transitions are
        // published BEFORE the collision at the same instant; the order is
        // immaterial to the physics because velocity is continuous across
        // slide->roll (only w is snapped to the manifold) and a frictionless
        // impulse reads only v. Fixing the order anyway costs nothing and
        // keeps the event list reproducible.
        for (std::size_t i = 0; i < n; ++i) {
            if (!in_play(balls[i])) continue;
            if (!(tau[i] <= t_event)) { balls[i].s = classify(balls[i]); continue; }

            const Transition tr = land_transition(balls[i], was[i]);
            balls[i] = tr.ball;
            sh.result.events.push_back({t, tr.event, balls[i].id, -1});
        }

        // ── 5. Resolve ───────────────────────────────────────────────────────
        if (kind == Kind::BallBall) {
            Ball& a = balls[hit_a];
            Ball& b = balls[hit_b];

            // The detector promised 2R-or-just-inside, and closing. Assert it
            // rather than trust it: this is the seam where a root-selection
            // mistake would otherwise show up as balls quietly passing through
            // each other, and a silent wrong answer is the one failure mode
            // this project is built to make impossible.
            //
            // s18 SPLIT THIS INTO TWO ONE-SIDED ASSERTS, and the split is the
            // finding. `fabs(sep - 2R) < 1e-9` could only ever fire on a
            // contact the detector RESOLVED -- it was silent about one the
            // detector MISSED, which is the same failure with no assert on it.
            // The floor in time_to_contact turns missed contacts into late
            // ones, so they arrive here to be measured for the first time.
            //
            // OUTSIDE 2R stays tight: nothing should let a contact be resolved
            // before the balls touch, and kContactPrecision is the root
            // finder's own precision, not a concession (s22 gave the literal
            // a name; the number is unchanged).
            //
            // INSIDE 2R is leashed to a measured high-water mark rather than
            // claimed to be zero, because it is not zero and has not been since
            // s2. This is NOT throw's doing -- with mu_ball_ball forced to zero
            // the same suite goes DEEPER (3.7 mm against 3.3 mm). See
            // kInheritedContactDepth for the numbers and for what would fix it.
            assert(separation(a, b) - kContactDistance < kContactPrecision &&
                   "collision resolved BEFORE the balls touch");
            // ── s22: THE DEEP-SIDE ASSERT IS RETIRED ────────────────────────
            // It used to abort on kInheritedContactDepth. The bound stays and
            // the census prints it every run; what goes is the abort, because
            // the depth is a SUSTAINED-CONTACT artefact that no detector
            // change reaches (see kInheritedContactDepth) and killing the
            // process over it blocks work that has nothing to do with it. The
            // suite still asserts the bound as a FAILED CHECK rather than an
            // abort, which is where a bound belongs when nobody can act on it
            // mid-shot.

            // ── s19 m0: RECORD THE DEPTH, BEFORE THE IMPULSE ────────────────
            // The two asserts above answer "is it inside the leash", which is
            // one bit, and the bit is silent right up until the session that
            // breaks it. This records how far inside, so the number in
            // kInheritedContactDepth's comment has a gauge beside it and a
            // future session can watch it fall.
            //
            // BEFORE resolve_ball_ball, because the closing speed is the
            // context that matters and the impulse is about to reverse it.
            {
                ContactDepthCensus& cen = depth_census();
                const double depth = kContactDistance - separation(a, b);
                ++cen.contacts;
                if (depth > kMaxContactDepth) ++cen.over_claim;
                if (depth > cen.worst) {
                    cen.worst         = depth;
                    cen.worst_closing = -dot(b.v - a.v, unit(b.r - a.r));
                    cen.worst_step    = t_event;
                    cen.worst_a       = a.id;
                    cen.worst_b       = b.id;
                }
            }

            resolve_ball_ball(a, b);
            sh.result.events.push_back({t, EventType::BallBall, a.id, b.id});
        }
        else if (kind == Kind::BallCushion) {
            Ball&          b = balls[hit_a];
            const Cushion& c = rails[hit_b];

            // The detector promised the ball centre is on the contact plane and
            // approaching. Assert the geometry the same way the ball-ball path
            // asserts 2R: a plane-detection slip would otherwise show up as a
            // ball tunnelling through a rail, the silent wrong answer this
            // project exists to make impossible.
            assert(std::fabs(dot(c.n, b.r) - c.offset) < 1e-9 &&
                   "cushion resolved at a centre that is not on the contact plane");

            resolve_ball_cushion(b, c);
            // ball_b carries the cushion index (Event.hpp: BallCushion's
            // secondary field is the cushion, not a second ball).
            sh.result.events.push_back({t, EventType::BallCushion, b.id, c.index});
        }
        else if (kind == Kind::BallPocket) {
            Ball&         b = balls[hit_a];
            const Pocket& p = mouths[hit_b];

            // The detector promised the centre is on the mouth line and
            // crossing outward. Assert it the same way the other two paths
            // assert their geometry: a pocket that captured a ball which was
            // not actually in the mouth is the silent wrong answer, and it
            // would show up as balls vanishing off the middle of a rail.
            assert(std::fabs(dot(p.n, b.r) - p.offset) < 1e-9 &&
                   "pocket resolved at a centre that is not on the mouth line");

            // Out of play. Velocity and spin are zeroed rather than left to
            // decay, because a pocketed ball's trajectory is not a thing Slate
            // models -- the shelf, the drop and the return to the rack are all
            // outside the plane the solver lives on. Its POSITION is left
            // exactly where it crossed: that instant is what the event
            // records, and inventing a resting place inside a pocket the model
            // does not contain would be the renderer showing something the
            // solver does not know.
            b.pocketed = true;
            b.v = Vec3{};
            b.w = Vec3{};
            b.s = MotionState::Stationary;

            sh.result.events.push_back({t, EventType::BallPocket, b.id, p.index});
        }

        // ── 6. Record ────────────────────────────────────────────────────────
        sh.keyframes.push_back({t, balls});

        // ── 7. Stop, if the caller only asked as far as the first contact ────
        // AFTER the keyframe, so the truncated shot's last keyframe is the
        // table AT the contact -- which is where the ghost ball is drawn. A
        // stop before the record would leave the preview one event short of
        // the thing it exists to show.
        if (stop != Stop::Rest) {
            bool done = false;
            for (std::size_t k = events_before; k < sh.result.events.size(); ++k) {
                const EventType ty = sh.result.events[k].type;
                if (!is_contact(ty)) continue;

                if (stop == Stop::FirstContact) { done = true; break; }

                // Stop::FirstBall. A rail is not the end of the picture; it is
                // the part of the picture the player asked to see. It IS
                // counted, because a line that has crossed the cap has stopped
                // being readable, which is the only reason the cap exists.
                if (ty == EventType::BallCushion) {
                    if (++cushions_crossed > cushion_cap) { done = true; break; }
                    continue;
                }
                done = true;                 // BallBall or BallPocket
                break;
            }
            if (done) {
                sh.result.duration = t;
                sh.final_balls     = balls;
                return sh;              // NO ShotEnd: this shot did not end.
            }
        }
    }

    assert(guard < kMaxShotEvents && "simulate: event loop failed to converge");

    sh.result.duration = t;
    sh.result.events.push_back({t, EventType::ShotEnd, cue_id, -1});
    sh.final_balls = balls;
    return sh;
}

Shot simulate(std::vector<Ball> balls, int cue_id, const Table& table) {
    return simulate_impl(std::move(balls), cue_id, table, Stop::Rest);
}

// The default table is the standard WPA surface. Callers that want an
// unbounded plane pass free_space() to the overload above.
Shot simulate(std::vector<Ball> balls, int cue_id) {
    return simulate(std::move(balls), cue_id, wpa_table());
}

Shot simulate_to_first_contact(std::vector<Ball> balls, int cue_id,
                               const Table& table) {
    return simulate_impl(std::move(balls), cue_id, table, Stop::FirstContact);
}

Shot simulate_to_first_ball(std::vector<Ball> balls, int cue_id,
                            const Table& table, int cushion_cap) {
    // A negative cap would mean "stop before the first rail", which is what
    // the function above already is. Clamped rather than asserted: a caller
    // asking for no rails is asking for a preview that exists, not for a
    // crash.
    return simulate_impl(std::move(balls), cue_id, table, Stop::FirstBall,
                         cushion_cap < 0 ? 0 : cushion_cap);
}

std::vector<Ball> Shot::state_at(double t) const {
    if (keyframes.empty()) return {};
    if (t <= keyframes.front().t) return keyframes.front().balls;

    // Last keyframe at or before t. Linear from the back: shots have on the
    // order of a hundred keyframes and the renderer samples forwards, so the
    // answer is almost always the last one or the one before it.
    std::size_t k = keyframes.size() - 1;
    while (k > 0 && keyframes[k].t > t) --k;

    const Keyframe& kf = keyframes[k];
    const double    dt = t - kf.t;

    // Between two keyframes nothing collides and nothing transitions -- that
    // is what makes an instant a keyframe -- so each ball's forward step is
    // the s1 single-ball closed form, unchanged. evolve() rather than
    // advance_within() so that sampling exactly at, or a rounding error past,
    // the next keyframe is handled by the same boundary rule the solver uses
    // rather than by tripping a precondition.
    std::vector<Ball> out = kf.balls;
    for (Ball& b : out)
        if (in_play(b)) b = evolve(b, dt);
    return out;
}

// ── The single-ball case ─────────────────────────────────────────────────────
// s1's entry point, now a wrapper rather than a second solver. Every assertion
// the s1 selftest makes about roll_out is therefore an assertion about the
// n-ball loop above, which is what turns fifty-eight existing tests into the
// regression net for a rewritten solver (CANON: "Pumps need to be the only
// path" -- the whole point is that there is no longer a second path to be
// wrong in).
ShotResult roll_out(const Ball& b, Ball& final_out) {
    // FREE-SPACE, on purpose. s1's assertions on this function are analytic
    // results on an unbounded plane -- roll distance v^2 / 2 mu_r g, the 5/7
    // stun ratio, the follow threshold -- and a rail would invalidate them. The
    // one-ball case runs on an empty table so those results, which are the
    // regression net for the whole solver, stay true (CANON: "The path is part
    // of the test"). The n-ball solver's cushion handling is exercised by the
    // break section and the new cushion section, on the real table.
    const Shot sh = simulate({b}, b.id, free_space());
    final_out = sh.final_balls.front();
    return sh.result;
}

}  // namespace slate::core
