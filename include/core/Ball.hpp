#pragma once
#include "core/Units.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Ball -- a ball's complete kinematic state, and the MOTION-STATE
// vocabulary the event-based solver switches between.
//
// The whole architecture rests on one fact: a ball in each of these states has
// a CLOSED-FORM trajectory. There is no integrator anywhere in Slate. The
// solver computes when the current state ends, jumps there exactly, decides
// the next state, and repeats. `state_at(t)` is a pure function of the state
// it was handed. Consequences that fall out for free:
//
//   * bit-identical replay (nothing reads a clock),
//   * no timestep to tune and no tunnelling,
//   * the renderer samples the trajectory at the frame clock instead of
//     driving it -- so 30fps, 240fps, paused and scrubbed-backwards are all
//     the same function call.
//
// (Leckie & Greenspan, "An Event-Based Pool Physics Simulator"; the five-state
// vocabulary follows that paper. See docs/physics-notes.md for the equations
// and for what s1 does and does not implement.)
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// ── The motion states ────────────────────────────────────────────────────────
// Each variant is tagged with its s1 status. This enum is VOCABULARY, not a
// promise: naming a state costs nothing and makes the solver's switch
// exhaustive, but a state Slate cannot yet solve asserts loudly rather than
// silently returning a plausible-looking wrong answer (CANON: an un-run
// reference is worse than nothing -- it looks authoritative and lies).
enum class MotionState {
    Stationary,   // s1: IMPLEMENTED. At rest. No trajectory to compute.
    Sliding,      // s1: IMPLEMENTED. Contact point skidding on the cloth.
                  //     Constant friction direction => PARABOLIC path.
    Rolling,      // s1: IMPLEMENTED. Contact point at rest relative to cloth.
                  //     Constant deceleration => STRAIGHT path.
    Spinning,     // s4 m2a: IMPLEMENTED. Ball at rest but spinning about the
                  //     vertical axis. r and v are pinned; w.z decays linearly.
                  //     Reachable the moment english exists -- see below.
    Airborne,     // s1: NOT IMPLEMENTED. Ball off the cloth: ballistic
                  //     parabola under gravity, no friction. The documented
                  //     hole. Nothing can produce it (the cue model caps
                  //     elevation, and house 8-ball bans jump shots anyway).
};

const char* to_string(MotionState s);

// ── The ball ─────────────────────────────────────────────────────────────────
// Position is the CENTRE, so r.z == ball_radius for any ball on the cloth.
// Spin is a full 3D angular velocity even though s1's solver keeps w.z at
// zero (see the note below).
struct Ball {
    int  id = 0;
    Vec3 r;                                   // centre position, table-metres
    Vec3 v;                                   // linear velocity, m/s
    Vec3 w;                                   // angular velocity, rad/s
    MotionState s = MotionState::Stationary;
    bool pocketed = false;

    // Convenience: a ball resting on the cloth at (x, y).
    static Ball at(int id_, double x, double y) {
        Ball b;
        b.id = id_;
        b.r  = Vec3{x, y, phys::ball_radius};
        return b;
    }
};

// ── The contact point's velocity relative to the cloth ───────────────────────
// THE central quantity of the sliding phase. The contact point sits at
// -R * Z_HAT from the centre, so the material point there moves at
//
//     u = v + R (z_hat x w)
//
// The ball SLIDES while |u| > 0 and ROLLS the instant it reaches zero. Every
// transition time in the solver is a statement about u.
//
// Note that w.z does not appear: `z_hat x w` has no vertical component and no
// dependence on w.z. Spin about the vertical axis is COMPLETELY DECOUPLED from
// the slide/roll dynamics -- it changes no trajectory on the cloth, and it did
// nothing at all until a contact existed that could convert it.
//
// s4 m2a makes it LIVE but still trajectory-neutral: w.z now decays under
// spinning friction in every motion state, and a ball whose v reaches zero
// with w.z left over enters MotionState::Spinning rather than stopping. What
// it still does not do is bend a path -- that remains mathematically true and
// is not an omission. A frictionless ball-ball impulse cannot transmit it
// either (Collision.hpp). The cushion is where it first changes an outcome.
inline Vec3 contact_velocity(const Ball& b) {
    return b.v + phys::ball_radius * cross(Z_HAT, b.w);
}

// The angular velocity a ball MUST have to be rolling at velocity v, i.e. the
// w that makes contact_velocity zero. Solving v + R (z_hat x w) = 0 gives
// w = (z_hat x v) / R. Used both to snap a ball onto the rolling manifold at
// the transition and, in the selftest, to check that the sliding solution
// arrives there on its own -- two independent routes to the same number.
inline Vec3 rolling_spin_for(const Vec3& v) {
    return cross(Z_HAT, v) / phys::ball_radius;
}

// ── The spin-decay rate, in one place ────────────────────────────────────────
// A ball spinning about the vertical axis has ZERO relative velocity at an
// idealised point of contact, so a point-contact model says it spins forever.
// It does not, because the real contact is an AREA. Rather than model the area
// -- which would complicate every other state for the sake of this one --
// mu_spin is a phenomenological parameter that drains w.z linearly:
//
//     w.z(t) = w.z(0) - sign(w.z(0)) * (5 mu_spin g / 2R) * t,  floored at 0
//
// Stated plainly because it is the one place in `core/` where a coefficient
// stands in for physics the model does not contain, rather than parameterising
// physics it does. mu_spin = 0.044 is Marlow's MEASURED value, carried through
// Leckie & Greenspan's footnote 4 -- the same source that gives mu_slide = 0.2.
// Verified against the paper in s4 before this code was written; it had been
// sitting unused and unchecked since s1.
inline constexpr double spin_decay_rate() {
    return 5.0 * phys::mu_spin * phys::g / (2.0 * phys::ball_radius);
}

// The time a ball needs to spin down to rest from w.z. The analytic result the
// selftest asserts, and the Spinning state's whole trajectory.
inline double spin_down_time(double wz) {
    return (wz < 0 ? -wz : wz) / spin_decay_rate();
}

}  // namespace slate::core
