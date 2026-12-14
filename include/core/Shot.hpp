#pragma once
#include "core/Ball.hpp"
#include "core/Event.hpp"

#include <vector>

namespace slate::core { struct Table; }

// ─────────────────────────────────────────────────────────────────────────────
// core/Shot -- the whole table, from the strike to the last ball stopping.
//
// s1's solver answered "when does THIS ball's motion state end?". s2's answers
// "what is the EARLIEST thing that happens anywhere on the table?" -- and the
// handoff was right that this is an extension rather than a rewrite. Time
// still advances in exact jumps to events; the only change is that the search
// for the next event now considers pairs as well as balls.
//
// The loop, in full:
//
//   1. HORIZON. The earliest motion-state transition over all balls. Every
//      pair's separation polynomial is built from accelerations that are only
//      constant until then, so nothing may be searched past it.
//   2. CANDIDATES. Every pair's contact time within [0, horizon].
//   3. ADVANCE. Every ball to the earliest candidate, by advance_within --
//      which is legal for all of them precisely because that time is at or
//      before every ball's own transition.
//   4. LAND. Any ball whose motion state ended exactly there, via
//      land_transition -- the same authority the single-ball solver uses.
//   5. RESOLVE. The collision, if that is what the instant was.
//   6. RECORD. An event for each of the above, and a keyframe of every ball.
//
// ONE COLLISION PER STEP, on purpose. Near-simultaneous contacts at the break
// are the case the handoff flagged, and the temptation is a simultaneity
// epsilon that batches them. Resolving strictly one and re-entering the loop
// is better on every axis that matters: the second contact is then found at
// dt = 0 with its post-impulse velocities already in hand, so a chain through
// a rack comes out in causal order; there is no tolerance to tune; and ties
// break on pair index, which is deterministic. The cost is extra iterations
// through a loop that is cheap.
//
// ── TWO CONSUMERS, TWO SHAPES ────────────────────────────────────────────────
//
// `result` is the RULES seam and is exactly what s1 designed: an ordered event
// list, flat and serialisable, with no coordinates in it (see Event.hpp).
//
// `keyframes` is the RENDERER seam: every ball's full state at every event
// instant. It is deliberately NOT in ShotResult -- the rules must not be able
// to reach a velocity, and the way to guarantee that is for the type they are
// handed not to contain one.
//
// The renderer keeps s1's property that it does not own time. `state_at(t)` is
// a pure function: find the last keyframe at or before t, evolve each ball
// forward from there. Between two keyframes nothing interacts and nothing
// transitions -- that is what a keyframe IS -- so the forward step is the
// single-ball closed form, exactly as in s1. Scrubbing backwards, pausing, and
// running at any frame rate all remain the same call.
//
// ── WHAT IS NOT HERE (s2 m1) ─────────────────────────────────────────────────
//
//   * NO CUSHIONS, so no table boundary. Balls that reach the rail keep going
//     into free space and stop out there. This is deliberate rather than
//     overlooked: a boundary without a cushion response is a half-model, and
//     the s1 suite's analytic assertions (roll distance = v^2 / 2 mu_r g, and
//     mu_roll = 0.01 puts that at thirteen metres for a firm shot) are
//     free-space results that a boundary would invalidate. Cushions arrive in
//     m2 with the spin model that makes them worth having.
//   * NO POCKETS. Geometry is easy and EventType::BallPocket already exists;
//     it waits on cushions so the table becomes one shape at one time.
//   * NO ENGLISH. A frictionless ball-ball impulse cannot transmit w.z, so it
//     genuinely does nothing yet. classify()'s assert stands. See
//     Collision.hpp.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// Every ball's state at one event instant. The renderer's sampling anchor.
struct Keyframe {
    double            t = 0.0;
    std::vector<Ball> balls;
};

// The result of simulating one shot to rest.
struct Shot {
    ShotResult            result;       // the rules seam
    std::vector<Keyframe> keyframes;    // the renderer seam
    std::vector<Ball>     final_balls;

    // Every ball at absolute time t, seconds from the strike. Pure function of
    // the timeline; safe to call in any order, including backwards.
    std::vector<Ball> state_at(double t) const;
};

// Simulate to rest. `cue_id` is the ball the ShotStart and ShotEnd events are
// attributed to; -1 asks for the first ball found in motion.
//
// Balls are taken BY VALUE because the initial condition is the shot's
// identity: keeping an immutable copy is what lets state_at be a pure function
// and what gives replay nothing to accumulate error in.
//
// `table` is WHICH TABLE the shot is played on -- it defaults to the standard
// WPA surface (core/Table), and a caller that wants an UNBOUNDED plane passes
// free_space(). This is not a "cushions on/off" knob: it is the table's
// geometry, the same way Rack takes a gap. m3 made it one type rather than a
// rail list, because a rail list without its pockets is a boundary with holes
// in it -- the exact state this milestone existed to leave behind. The selftest's analytic
// free-space assertions (the 5/7 stun ratio, a head-on collision time, roll
// distance = v^2 / 2 mu_r g) are results on an infinite plane and are asserted
// on free_space(); the break and the demos are played on the real one. Each
// caller states its world rather than sharing a hidden default that a boundary
// would silently invalidate (CANON: "The path is part of the test").
Shot simulate(std::vector<Ball> balls, int cue_id = -1);
Shot simulate(std::vector<Ball> balls, int cue_id, const Table& table);

// ── The same shot, stopped at the first thing the cue ball touches ───────────
//
// Returns a Shot truncated at the earliest `is_contact` event: same loop, same
// events, same keyframes, left early. If nothing is ever touched it is the
// whole shot, ShotEnd and all -- a truncated shot is distinguishable from a
// complete one by that event's absence, which is the honest signal and not a
// flag somebody has to remember to read.
//
// s9 added this for the AIM PREVIEW, and the reason it is in the core rather
// than in the head is worth stating plainly. The preview draws where the cue
// ball goes and what it meets. The head could compute that itself with a ray
// and a circle -- and it would be a SECOND copy of the contact condition,
// which is the exact shape of bug that made the rack scenery until s3, the
// pockets scenery until s6, and the pocket throat 34 mm too wide until s7. A
// preview that can disagree with the solver is worse than no preview, because
// the player aims by it.
//
// It is cheap for the same reason it is useful: the first contact is found in
// the first pass or two of the loop, where a full break to rest is a hundred
// events and a hundred passes. The picture on screen is therefore the solver's
// own answer at pointer-motion rates.
//
// NOTE ON WHAT IT IS NOT: it does not say where the OBJECT ball then goes. The
// shot stops AT the contact, before the impulse's consequences are known --
// the tangent line would need the next event, and a preview that drew one
// would be showing a second collision it had not solved.
Shot simulate_to_first_contact(std::vector<Ball> balls, int cue_id,
                               const Table& table);

// ── The same shot again, but a rail does not stop it (s20) ───────────────────
//
// Asked for from play: "show the trajectory of the ball when it hits a bumper,
// to learn how the ball reacts on a real table."
//
// The stop above uses `is_contact`, which counts a cushion, so the picture
// stopped dead at the first rail -- and a bank shot was a line to the cushion
// and nothing else. The line Event.hpp draws is the right one and it was drawn
// one category too wide: the preview stops where the shot "stops being a
// function of the strike alone", and a CUSHION BOUNCE STILL IS. Nothing else
// on the table participates in it. What genuinely ends the strike's sole
// authorship is meeting another BALL.
//
// So this stops at a BallBall or BallPocket event, and lets cushions pass.
// `cushion_cap` bounds it anyway, for a reason that is about the picture and
// not the physics: a soft shot can rattle around four rails and arrive as a
// scribble over the whole cloth. The cap is the caller's, because how much
// line is readable is a question about a window and this file has never had
// an opinion about one.
Shot simulate_to_first_ball(std::vector<Ball> balls, int cue_id,
                            const Table& table, int cushion_cap);

// Upper bound on events in one shot. A break is on the order of a hundred; a
// run into four figures means the loop is cycling on a boundary and should
// fail loudly rather than hang (CANON: make the wrong thing impossible, not
// merely unlikely).
inline constexpr int kMaxShotEvents = 4096;

}  // namespace slate::core
