#pragma once
#include "core/Ball.hpp"
#include "core/Event.hpp"

#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Motion -- the closed-form single-ball solver. No integrator, no
// timestep, no accumulator. Three entry points, layered:
//
//   classify()            -- which motion state do these kinematics describe?
//   time_to_transition()  -- how long until the current state ends?
//   advance_within()      -- evolve dt, PRECONDITION dt <= time_to_transition
//   evolve()              -- evolve to absolute t, crossing transitions and
//                            recording each one as an Event
//
// The split matters. `advance_within` is the honest closed form: it is only
// valid inside one motion state, and its precondition says so. `evolve` is the
// event loop built on top. Collapsing them would hide the fact that the
// closed form has a domain, which is exactly the fact the whole architecture
// is built on.
//
// s1 SCOPE -- stated as decisions, not omissions:
//
//   * ONE BALL. No ball-ball, ball-cushion or ball-pocket interaction. Those
//     are s2 and they are where the quartic lives.
//   * ENGLISH IS LIVE as of s4 m2a. w.z decays under spinning friction in
//     every motion state, and Spinning is a reachable state rather than an
//     assert. It still bends no path -- that is a mathematical fact about
//     z_hat x w, not a gap (Ball.hpp). What changed is that english now
//     SURVIVES to a contact and DECAYS on the way, which is what the cushion
//     needs from it.
//   * NO AIRBORNE STATE. Documented hole; asserts if reached.
//
// The equations, their derivation, and their sources are in
// docs/physics-notes.md. Read that before changing anything here.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// Speeds below this count as zero. A closed-form solver still needs one
// tolerance: the transition times are exact, but floating point lands the
// arriving state a few ULPs off the manifold and the classifier must not
// oscillate. One named constant, used everywhere, rather than a scatter of
// bare 1e-9 literals.
inline constexpr double kRestEpsilon = 1e-9;   // m/s

// The same threshold for english, expressed in rad/s. DERIVED rather than
// chosen: |w.z| * R is the surface speed at the ball's equator, so dividing
// the one speed tolerance by R asks the same physical question ("is anything
// still moving faster than a nanometre a second?") of a rotation. A second
// hand-picked constant here would be a second thing to keep consistent with
// the first, and they would drift (CANON: one factor, one truth).
inline constexpr double kSpinRestEpsilon = kRestEpsilon / phys::ball_radius;

// Which motion state do these kinematics describe? The classifier is the
// single authority; nothing else infers a state by inspecting velocities.
MotionState classify(const Ball& b);

// Time until the ball's current motion state ends. Returns infinity for a
// stationary ball (it has no next transition on its own -- only a collision
// can wake it, and that is the solver above's problem, not this one's).
double time_to_transition(const Ball& b);

// The ball's linear acceleration in its current motion state -- constant for
// the whole of that state, which is precisely why the path is a polynomial.
//
// Hoisted out of advance_within in s2 because the collision search needs the
// SAME number to build its separation polynomial. Two copies of "what is this
// ball's acceleration" is exactly the shape that produced s1's one bug: two
// functions each holding their own version of a rule, agreeing everywhere
// except where it mattered (CANON: "Pumps need to be the only path"). The
// selftest closes the loop by asserting that r0 + v0 t + (a/2) t^2 reproduces
// advance_within's position exactly -- the detector and the advancer are held
// to the same trajectory rather than trusted to have written it down twice.
Vec3 acceleration(const Ball& b);

// Evolve dt seconds WITHIN the current motion state. Pure function.
//
// PRECONDITION: 0 <= dt <= time_to_transition(b). Violating it returns a
// physically wrong answer (a sliding ball whose friction reverses it, say),
// so the precondition is asserted in debug builds.
Ball advance_within(const Ball& b, double dt);

// ── Transition semantics, in one place ───────────────────────────────────────
// What happens when a motion state ends: which manifold the ball lands on,
// which event that publishes, and whether anything further can happen to it
// unaided.
struct Transition {
    Ball      ball;
    EventType event    = EventType::ShotEnd;
    bool      terminal = false;   // nothing can move this ball again on its own
};

// Land a ball that has ALREADY been advanced to the exact end of motion state
// `was` onto whatever comes next.
//
// THE single authority on transition semantics, and the reason it is split out
// from step_to_transition below: the multi-ball solver advances every ball to a
// shared event time and then lands only the ones whose state ended there, so it
// needs the landing without the advancing. s1 shipped a bug of exactly this
// shape -- two functions carrying private copies of this logic, disagreeing at
// the one instant floating point makes hardest.
//
// PRECONDITION: `advanced` is the output of advance_within(b, time_to_
// transition(b)) for a ball that was in state `was`.
Transition land_transition(const Ball& advanced, MotionState was);

// Advance to the end of the current motion state and land. The single-ball
// composition of the two functions above; `dt` is how far it went.
struct Step {
    Ball      ball;
    double    dt       = 0.0;
    EventType event    = EventType::ShotEnd;
    bool      terminal = false;
};
Step step_to_transition(const Ball& b);

// Evolve to absolute time t, crossing motion-state transitions as they are
// reached and appending an Event for each one to `out` (if non-null).
//
// This is the s1 solver: exact for a single ball in isolation. It is also the
// shape s2 extends -- adding collisions means adding candidate event times to
// the "what happens next" search, not changing how time advances.
Ball evolve(const Ball& b, double t, std::vector<Event>* out = nullptr);

// Run a single ball to rest, recording every transition. Returns the full
// event list plus the total duration.
//
// DEFINED IN Shot.cpp, not here. As of s2 this is the one-ball case of the
// multi-ball solver rather than a second implementation of it -- a wrapper of
// four lines around simulate(). Kept declared in this header because it is
// still a statement about a single ball's motion and because the Cairo head
// calls it; kept defined over there because a one-ball solver and an n-ball
// solver that both know how to run a shot to rest is two paths to one answer,
// and the s1 bug was two paths to one answer (CANON: "Pumps need to be the
// only path"). The s1 selftest's assertions on this function are unchanged and
// now serve as the regression net proving the n-ball solver reproduces the
// single-ball one exactly.
ShotResult roll_out(const Ball& b, Ball& final_out);

}  // namespace slate::core
