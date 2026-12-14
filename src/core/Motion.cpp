#include "core/Motion.hpp"

#include <cassert>
#include <limits>

// ─────────────────────────────────────────────────────────────────────────────
// Motion.cpp -- THE ONLY PLANAR FILE IN core/.
//
// Every other file carries full 3D quantities. The assumption that balls stay
// on the cloth lives here and nowhere else, so adding the airborne state later
// is a new branch in this file rather than a dimensional rewrite of the
// project (Units.hpp: "3D by construction, planar by solver").
// ─────────────────────────────────────────────────────────────────────────────

namespace slate::core {

namespace {

// w.z(t) = w.z(0) - sign * (5 mu_spin g / 2R) t, FLOORED AT ZERO.
//
// The floor is what makes this the exact closed form rather than an
// approximation of one: past the moment the ball stops spinning, the true
// answer is zero, and an unfloored line would have the ball spinning back up
// the other way with ever-increasing energy. Kiefl notes the same trap for the
// spinning->stationary transition. Clamping here rather than subdividing the
// motion state is right because reaching w.z == 0 mid-slide is NOT a state
// change -- the ball is still sliding, and nothing else about its trajectory
// notices.
double decay_spin(double wz, double dt) {
    const double drop = spin_decay_rate() * dt;
    if (wz >  drop) return wz - drop;
    if (wz < -drop) return wz + drop;
    return 0.0;
}

}  // namespace

const char* to_string(MotionState s) {
    switch (s) {
        case MotionState::Stationary: return "stationary";
        case MotionState::Sliding:    return "sliding";
        case MotionState::Rolling:    return "rolling";
        case MotionState::Spinning:   return "spinning";
        case MotionState::Airborne:   return "airborne";
    }
    return "?";
}

const char* to_string(EventType t) {
    switch (t) {
        case EventType::SlideToRoll:   return "slide->roll";
        case EventType::RollToStop:    return "roll->stop";
        case EventType::RollToSpin:    return "roll->spin";
        case EventType::SpinToStop:    return "spin->stop";
        case EventType::BallBall:      return "ball-ball";
        case EventType::BallCushion:   return "ball-cushion";
        case EventType::BallPocket:    return "ball-pocket";
        case EventType::BallAirborne:  return "airborne";
        case EventType::BallLand:      return "land";
        case EventType::BallLeftTable: return "left-table";
        case EventType::ShotStart:     return "shot-start";
        case EventType::ShotEnd:       return "shot-end";
    }
    return "?";
}

// ── Classification ───────────────────────────────────────────────────────────
MotionState classify(const Ball& b) {
    // THE PLANARITY GUARD. Slate's solver is planar: advance_within pins r.z to
    // the cloth every step, so a ball handed an out-of-plane velocity has its
    // z-motion silently discarded from its POSITION -- while the ball-ball and
    // ball-cushion polynomials, which are written in full 3D, keep the z term
    // and therefore describe a different trajectory than the one the ball
    // actually takes. The two disagree, and the visible symptom is a collision
    // resolved at a separation that is not 2R: balls interpenetrating by
    // millimetres, silently.
    //
    // Found in s6 from a test that aimed a cue ball at a pocket mouth by
    // subtracting a ball centre (z = R) from a boundary point (z = 0), which
    // tilts the aim into the slate. That is an easy mistake and it produced no
    // error of any kind -- exactly the silent wrong answer this project exists
    // to make impossible. MotionState::Airborne already asserts rather than
    // pretending; this is the same discipline applied to the velocity that
    // would get a ball there.
    assert(std::fabs(b.v.z) < 1e-12 &&
           "a ball has out-of-plane velocity: the solver is planar (see Ball.hpp)");

    // s1's assert against b.w.z came out here in s4 m2a. It was a correct
    // guard for as long as nothing could act on english; now the Spinning
    // state below is exactly what acts on it, and the ordering is what keeps
    // the classifier total: u decides slide, then v decides roll, and w.z is
    // only consulted once both are zero -- which is precisely the region where
    // w.z is the ONLY thing left moving.
    const double u = contact_velocity(b).norm();
    if (u > kRestEpsilon) return MotionState::Sliding;
    if (b.v.norm() > kRestEpsilon) return MotionState::Rolling;
    if (std::fabs(b.w.z) > kSpinRestEpsilon) return MotionState::Spinning;
    return MotionState::Stationary;
}

// ── Transition times ─────────────────────────────────────────────────────────
double time_to_transition(const Ball& b) {
    switch (classify(b)) {
        case MotionState::Sliding: {
            // The contact-point velocity u decays in a STRAIGHT LINE at a
            // constant rate. Differentiating u = v + R (z x w) and substituting
            // the linear and angular accelerations gives
            //
            //     du/dt = -(7/2) mu_slide g u_hat
            //
            // -- the direction of u never changes during a slide, which is
            // precisely why the linear acceleration is constant and the path is
            // a parabola. So the slide ends at
            //
            //     tau = 2 |u0| / (7 mu_slide g)
            const double u = contact_velocity(b).norm();
            return 2.0 * u / (7.0 * phys::mu_slide * phys::g);
        }
        case MotionState::Rolling: {
            // Constant deceleration mu_roll g along v.
            return b.v.norm() / (phys::mu_roll * phys::g);
        }
        case MotionState::Spinning: {
            // Linear decay of w.z at 5 mu_spin g / 2R (core/Ball.hpp), so the
            // ball stops spinning at 2R |w.z| / (5 mu_spin g). This is the
            // analytic result the selftest asserts, and like the 5/7 stun
            // ratio it is worth stating in closed form rather than searched
            // for: nothing here converges on anything.
            return spin_down_time(b.w.z);
        }
        case MotionState::Stationary:
            return std::numeric_limits<double>::infinity();

        case MotionState::Airborne:
            assert(false && "airborne: documented hole, see Ball.hpp");
            return std::numeric_limits<double>::infinity();
    }
    return std::numeric_limits<double>::infinity();
}

// ── Acceleration -- the one authority ────────────────────────────────────────
// Constant throughout a motion state, which is the fact the whole solver rests
// on: constant acceleration means the path is a quadratic in t, and a quadratic
// path is what makes the collision search a QUARTIC rather than something with
// no closed form at all. See Collision.cpp.
Vec3 acceleration(const Ball& b) {
    switch (classify(b)) {
        case MotionState::Sliding:
            // Friction opposes the CONTACT POINT's motion, not the ball's, and
            // u_hat is constant through a slide (see time_to_transition), so
            // this vector does not change until the slide ends.
            return -(phys::mu_slide * phys::g) * unit(contact_velocity(b));

        case MotionState::Rolling:
            return -(phys::mu_roll * phys::g) * unit(b.v);

        case MotionState::Spinning:
            // A ball spinning in place does not translate. Zero, for the same
            // reason Stationary is zero -- and this matters to the collision
            // search, which builds its separation polynomial from this number:
            // a spinning ball is a STATIONARY TARGET geometrically, however
            // much angular momentum it is carrying.
        case MotionState::Stationary:
            return Vec3{};

        case MotionState::Airborne:
            assert(false && "airborne: documented hole, see Ball.hpp");
            return Vec3{};
    }
    return Vec3{};
}

// ── The closed forms ─────────────────────────────────────────────────────────
Ball advance_within(const Ball& b, double dt) {
    assert(dt >= 0.0);
    assert(dt <= time_to_transition(b) + 1e-12 &&
           "advance_within called past the end of its motion state");

    Ball out = b;
    if (dt <= 0.0) return out;

    switch (classify(b)) {
        case MotionState::Sliding: {
            // Friction acts opposite the contact point's motion, with constant
            // magnitude mu_slide * m * g. Because u_hat is constant through the
            // slide, so is the acceleration:
            //
            //     a     = -mu_slide g u_hat                    (linear)
            //     alpha = (5 mu_slide g / 2R) (z_hat x u_hat)   (angular)
            //
            // alpha follows from torque = (-R z_hat) x F over I = (2/5) m R^2.
            const Vec3 uh = unit(contact_velocity(b));
            const Vec3 a  = acceleration(b);
            const Vec3 al = (5.0 * phys::mu_slide * phys::g /
                             (2.0 * phys::ball_radius)) * cross(Z_HAT, uh);

            out.r = b.r + b.v * dt + 0.5 * dt * dt * a;
            out.v = b.v + a * dt;
            out.w = b.w + al * dt;
            // al has no z-component (z_hat x anything does not), so the slide's
            // own angular acceleration leaves english untouched. Its decay is a
            // separate, decoupled channel and is applied as one.
            out.w.z = decay_spin(b.w.z, dt);
            out.r.z = phys::ball_radius;   // planar solver: pinned to the cloth
            break;
        }
        case MotionState::Rolling: {
            // Straight line, constant deceleration. Spin stays locked to the
            // rolling manifold rather than being integrated separately -- the
            // constraint IS the truth here, and re-deriving w from v each step
            // means the two can never drift apart.
            const Vec3 a = acceleration(b);

            out.r = b.r + b.v * dt + 0.5 * dt * dt * a;
            out.v = b.v + a * dt;
            out.w = rolling_spin_for(out.v);
            // rolling_spin_for() answers "what w does the ROLLING CONSTRAINT
            // require?", and the constraint says nothing about w.z -- it is a
            // free parameter of the rolling state (Kiefl, rolling case, point
            // 3). So the derived w is correct in xy and must not be allowed to
            // silently zero the english the ball is actually carrying.
            out.w.z = decay_spin(b.w.z, dt);
            out.r.z = phys::ball_radius;
            break;
        }
        case MotionState::Spinning:
            // Position and velocity are pinned; the entire trajectory of this
            // state is one scalar draining to zero.
            out.w.z = decay_spin(b.w.z, dt);
            break;

        case MotionState::Stationary:
            break;

        case MotionState::Airborne:
            assert(false && "airborne: documented hole, see Ball.hpp");
            break;
    }

    out.s = classify(out);
    return out;
}

// ── One transition, in one place ─────────────────────────────────────────────
// THE single authority on transition semantics. Everything that crosses a
// motion-state boundary -- the single-ball evolve(), the n-ball solver in
// Shot.cpp -- routes through land_transition, so no two of them can disagree
// about what occurs at a boundary (CANON: "Pumps need to be the only path").
//
// s1 shipped and then fixed a bug of exactly this shape: evolve() and
// roll_out() each held their own copy of the rule, and they disagreed at the
// one place floating point makes hardest -- a transition falling exactly on
// the sampled instant. The split into "advance" and "land" that follows is
// what lets the n-ball solver reuse the rule instead of re-deriving it: it
// advances every ball to a shared event time, then lands only the ones whose
// state ended there.
Transition land_transition(const Ball& advanced, MotionState was) {
    Transition tr;
    tr.ball = advanced;

    // english is carried across EVERY landing below. It is decoupled from the
    // slide/roll dynamics, so no transition of those dynamics is entitled to
    // discard it -- and a landing that quietly zeroed w.z would be the exact
    // shape of bug this file's structure exists to prevent: a second place
    // that decides what english does.
    const double wz = tr.ball.w.z;

    switch (was) {
        case MotionState::Sliding:
            // Land exactly on the rolling manifold. The sliding solution
            // arrives here on its own to within rounding; assigning it
            // explicitly stops a few ULPs of residual slide re-triggering a
            // zero-length slide phase.
            tr.ball.w   = rolling_spin_for(tr.ball.v);
            tr.ball.w.z = wz;
            tr.ball.s   = classify(tr.ball);
            tr.event    = EventType::SlideToRoll;
            // A slide that ends at v == 0 lands on Stationary OR Spinning, and
            // classify() has just told us which. Only the first is terminal.
            tr.terminal = (tr.ball.s == MotionState::Stationary);
            break;

        case MotionState::Rolling:
            // The rolling state ends when v reaches zero -- which stops the
            // BALL, not necessarily the SPIN. Which of the two transitions
            // this is depends on whether any english survived the roll.
            tr.ball.v = Vec3{};
            tr.ball.w = Vec3{0.0, 0.0, wz};
            if (std::fabs(wz) > kSpinRestEpsilon) {
                tr.ball.s   = MotionState::Spinning;
                tr.event    = EventType::RollToSpin;
                tr.terminal = false;      // the spin still has to run down
            } else {
                tr.ball.w   = Vec3{};
                tr.ball.s   = MotionState::Stationary;
                tr.event    = EventType::RollToStop;
                // Terminal for a ball ALONE. The n-ball solver does not consult
                // this flag per ball -- a resting ball is very much wakeable by
                // a collision, and deciding a shot is over is a statement about
                // every ball at once.
                tr.terminal = true;
            }
            break;

        case MotionState::Spinning:
            tr.ball.v   = Vec3{};
            tr.ball.w   = Vec3{};
            tr.ball.s   = MotionState::Stationary;
            tr.event    = EventType::SpinToStop;
            tr.terminal = true;
            break;

        case MotionState::Stationary:
        case MotionState::Airborne:
            assert(false && "land_transition: state has no transition to land");
            break;
    }
    return tr;
}

Step step_to_transition(const Ball& b) {
    Step s;
    const MotionState was = classify(b);
    const double      tau = time_to_transition(b);

    if (!std::isfinite(tau)) {          // already stationary
        s.ball     = b;
        s.terminal = true;
        return s;
    }

    const Transition tr = land_transition(advance_within(b, tau), was);
    s.ball     = tr.ball;
    s.dt       = tau;
    s.event    = tr.event;
    s.terminal = tr.terminal;
    return s;
}

// ── The event loop ───────────────────────────────────────────────────────────
Ball evolve(const Ball& b, double t, std::vector<Event>* out) {
    assert(t >= 0.0);

    Ball   cur       = b;
    double remaining = t;
    double elapsed   = 0.0;

    // Bounded rather than while(true): a single ball has at most two
    // transitions, so anything beyond a handful means the classifier is
    // oscillating on a boundary and the loop should fail loudly rather than
    // hang (CANON: make the wrong thing impossible, not merely unlikely).
    for (int guard = 0; guard < 8; ++guard) {
        if (remaining <= 0.0) return cur;

        const double tau = time_to_transition(cur);
        // Strictly-less: a transition due AT the sampled instant has happened
        // by that instant, so it belongs to this step, not the next one.
        if (!std::isfinite(tau) || remaining < tau)
            return advance_within(cur, remaining);

        const Step st = step_to_transition(cur);
        cur        = st.ball;
        elapsed   += st.dt;
        remaining -= st.dt;
        if (out) out->push_back({elapsed, st.event, cur.id, -1});
        if (st.terminal) return cur;
    }

    assert(false && "evolve: transition loop failed to converge");
    return cur;
}

}  // namespace slate::core
