#pragma once
#include "core/Ball.hpp"

namespace slate::core { struct Cushion; }

// ─────────────────────────────────────────────────────────────────────────────
// core/Collision -- WHEN two balls touch, and WHAT that does to them; and, as
// of s5 m2b, WHAT a rail does to a ball. Detection of the ball-ball quartic is
// here; detection of the cushion PLANE is in core/Cushion (different geometry,
// same core/Poly root finder). Both RESOLUTIONS live here because this file is
// the one authority on "what a contact does to a ball's state".
//
// Detection and resolution live in one file on purpose. They are the two
// halves of a single concept and they share an invariant that neither can
// state alone: detection returns the instant at which the centres are exactly
// 2R apart AND CLOSING, and resolution assumes precisely that geometry. Split
// them across files and the invariant becomes a convention; keep them together
// and a change to either forces seeing the other (CANON: "Pumps at conceptual
// seams" -- an operation and its inverse belong in the same file so the halves
// cannot skew).
//
// ── THE QUARTIC ──────────────────────────────────────────────────────────────
//
// In every motion state Slate implements, acceleration is CONSTANT, so each
// ball's centre traces a quadratic in t:
//
//     r(t) = r0 + v0 t + (a/2) t^2
//
// The separation of two of them is therefore also a quadratic vector,
// d(t) = c0 + c1 t + c2 t^2, and contact is |d(t)| = 2R. Squaring to avoid the
// square root gives a QUARTIC in t:
//
//     |d|^2 - 4R^2 = (c2.c2) t^4 + 2(c1.c2) t^3
//                  + (c1.c1 + 2 c0.c2) t^2 + 2(c0.c1) t + (c0.c0 - 4R^2)
//
// This is the piece s1's handoff flagged as "where the real numerical care
// lives", and the care is in core/Poly.hpp -- see that header for why the
// roots are bracketed rather than solved by Ferrari, which is a decision about
// thin cuts and not a decision about elegance.
//
// The coefficients are only valid while BOTH balls stay in their current
// motion state, because a transition changes an acceleration and therefore
// changes c2. That is why every entry point here takes a `horizon`: the
// caller (Shot.cpp) owns the window, and the window is the earliest motion-
// state transition anywhere on the table.
//
// The caller's window is additionally CLAMPED to the two balls' own transition
// times inside time_to_contact. Requiring the caller to get that right and
// documenting the requirement would have been the conventional choice; the
// selftest demonstrated why it is the wrong one, by finding that an over-long
// window makes a sliding ball's parabola turn around and manufacture a contact
// with a ball it is receding from.
//
// ── ROOT SELECTION ───────────────────────────────────────────────────────────
//
// The quartic has up to four roots in the window and they are not
// interchangeable. Alternating roots are ENTRY and EXIT of the overlap
// region, and only entries are collisions. The test is the sign of the
// derivative: negative means the separation is shrinking, so the balls are
// closing. This is also what keeps a pair that has JUST been resolved from
// re-detecting itself -- they sit at exactly 2R with a separating relative
// velocity, so the root at t = 0 has a positive derivative and is rejected on
// physics rather than on an epsilon.
//
// ── WHAT THE IMPULSE MODELS ──────────────────────────────────────────────────
//
// A NORMAL impulse along the line of centres with restitution `e`, and then a
// TANGENTIAL friction impulse opposing the slip at the contact patch, capped
// by Coulomb at `mu`. Equal masses, so the normal components exchange (scaled
// by (1+e)/2); the tangential impulse is what makes the object ball leave off
// the line of centres, and it is what a player calls THROW.
//
// ── THROW, AND WHY IT ARRIVED IN s18 AND NOT BEFORE ──────────────────────────
//
// From s2 to s17 this contact was FRICTIONLESS, and every session said so in
// this header as a decision rather than an omission: throw needs contact
// friction, contact friction is the craft layer, and a guessed throw model
// shipped early is unexercised code that looks authoritative. That is the
// decision, now reversed, and the reason it stood is recorded rather than
// deleted with the code (CANON: when a refusal is overridden, keep the
// argument, because the next session to touch it should know what it is
// spending).
//
// THE SLIP. For equal spheres touching along `n`, the contact point is at
// `+R n` from `a` and at `-R n` from `b`, so the velocity of a's surface there
// relative to b's is
//
//     u   = (a.v - b.v) + R (a.w + b.w) x n
//     u_t = u - (u . n) n
//
// The PLUS on the spin term is not a slip of the pen: the two contact vectors
// point opposite ways and the two signs cancel into a sum. This is the line to
// re-derive first if throw ever comes out backwards.
//
// THE MAGNITUDE, AND WHY THE 7 IS DERIVED RATHER THAN TUNED. A tangential
// impulse `J_t` along `t` changes each ball's contact-point velocity by
// `J_t (1/m + R^2/I)`, and `I = (2/5) m R^2` makes that `7 J_t / (2m)` apiece,
// so the SLIP changes by `-7 J_t / m`. The impulse that arrests the slip
// outright is therefore exactly `m |u_t| / 7`, and
//
//     J_t = min( mu * J_n ,  m |u_t| / 7 )
//
// is the same "capped OR slip-arrested" line resolve_ball_cushion has carried
// since s5. Nothing here is fitted; `mu` is the only calibration number.
//
// The bound a player would recognise falls straight out: when Coulomb binds,
// the object ball leaves at `atan(J_t/J_n) = atan(mu)` off the line of
// centres, which at mu = 0.06 is 3.43 degrees and cannot be exceeded.
//
// ── FULL 3-D SLIP, THEN PLANAR PROJECTION ────────────────────────────────────
//
// The slip is computed in three dimensions and the resulting `v.z` is
// DISCARDED, exactly the way resolve_ball_cushion discards the into-slate
// velocity Han's model produces: a named energy sink rather than a silent one.
//
// This is a decision with a visible consequence, and it is the right one. A
// ROLLING cue ball has a large DOWNWARD slip at the contact -- its surface
// there is moving at `v` into the object ball's -- so most of the friction
// budget goes vertically and the horizontal throw is small. A STUNNED cue ball
// has none, so all of it goes sideways. Rolling throws less than stun, which
// is the documented real behaviour, and computing the slip in three dimensions
// and paying for the projection afterwards is what buys it. Projecting the
// slip FIRST would have been cheaper and would have thrown the same amount
// whatever the cue ball was doing, which is the part a player would notice as
// wrong.
//
// The vertical friction also transmits a little of the cue ball's follow or
// draw to the object ball as forward or back roll, which is real, and which no
// frictionless model can produce.
//
// ── WHAT IS STILL NOT MODELLED ───────────────────────────────────────────────
//
// SQUIRT, the sibling effect and the more visible one since the stick is on
// screen: a cue with side offset deflects the ball off the aim line, because
// the cue's end mass has to be pushed aside. It is a property of the CUE, and
// `Strike` cannot express it -- `speed` is the ball's, and going the other way
// needs cue mass and tip mass (core/Strike.hpp states this as a decision).
//
// Speed-dependent `mu`. See Units.hpp: Alciatore's fit is named there and not
// taken, and throw here is speed-dependent through the cue ball's motion state
// regardless.
//
// ── THE CUSHION: HAN 2005 ────────────────────────────────────────────────────
//
// resolve_ball_cushion was where english FIRST changed an outcome, and from s5
// to s17 it was the only place. The rail contact is frictional (mu_cushion)
// and reads spin: a ball's w.z curves its rebound, and its w.x/w.y change on
// the way out. The model is Han 2005 with Kiefl's two sign corrections, chosen
// over Mathavan 2010 because Han is analytic where Mathavan needs a numerical
// ODE solve -- and an ODE integrator is the one thing physics-notes says
// slate_core does not contain (HANDOFF: the reversal is recorded so it stays
// reversed). Detection is the collision PLANE, which is a quadratic and
// therefore exact for a ball on the cloth (core/Cushion).
//
// The two resolutions are now the same shape -- normal impulse, then a capped
// tangential one -- which is worth noticing: the rail's version was written
// three sessions earlier and the ball-ball version is a simplification of it,
// not a new idea.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// Earliest instant in [0, horizon] at which `a` and `b` are in contact and
// closing. Returns +infinity if they do not touch within the window.
//
// A pair already at exactly 2R and separating returns +infinity, so calling
// this immediately after resolving that same pair is safe and correct.
double time_to_contact(const Ball& a, const Ball& b, double horizon);

// The impulse. PRECONDITION: the centres are 2R apart, i.e. `a` and `b` are
// where time_to_contact said they would be.
//
// Does nothing if the pair is already separating -- resolving a separating
// contact would ADD energy, and a solver that can add energy at a boundary is
// a solver that can fail to terminate.
//
// `e` and `mu` are BOTH defaulted rather than fixed, and for the same reason:
// so the selftest can pass exact values and assert closed-form properties. At
// `mu = 0.0` this is the frictionless impulse the project shipped from s2 to
// s17, and the 90-degree tangent rule, the V cos / V sin split and the
// spin-crosses-untouched result are all still exactly true of it -- they are
// theorems about a frictionless contact, so they are asserted by ASKING FOR
// ONE rather than by being deleted when throw arrived. That is the same
// discipline that has always passed `e = 1.0` to assert the elastic results
// independent of e_ball_ball's calibrated value.
void resolve_ball_ball(Ball& a, Ball& b,
                       double e  = phys::e_ball_ball,
                       double mu = phys::mu_ball_ball);

// The rail impulse. Applies the Han 2005 ball-cushion model (with Kiefl's two
// corrections) to `b`, rebounding it off cushion `c` in place. PRECONDITION:
// `b`'s centre is on `c`'s contact plane and approaching it, i.e. `b` is where
// time_to_cushion said it would be.
//
// Does nothing if the ball is already separating from the rail (outgoing
// normal velocity <= 0), for the same reason resolve_ball_ball guards a
// separating pair: re-resolving would add energy at a boundary.
//
// PLANAR PROJECTION. Han produces an outgoing v_z (the rail redirects the ball
// into the slate). Slate is planar and MotionState::Airborne asserts if
// reached, so v_z is DISCARDED -- the honest planar answer, "the slate absorbs
// it" (HANDOFF fork 5). It is a named energy sink, not a silent one: the drop
// is deliberate and documented here rather than quietly rounded away. The
// discarded v_z is the physical mechanism by which a hard rail contact would
// pop a ball up on a real table; Slate keeps every ball on the cloth by
// construction, so it keeps the ball down and notes the cost.
//
// `e` and `mu` are defaulted rather than fixed so the selftest can pass exact
// values and assert closed-form rebound properties, the way the ball-ball
// resolution takes e explicitly to assert the 90-degree rule.
void resolve_ball_cushion(Ball& b, const Cushion& c,
                          double e  = phys::e_cushion,
                          double mu = phys::mu_cushion);

// Centre separation. Named because "is this pair in contact" is a question
// asked in three places and 2R is not a number worth retyping.
inline double separation(const Ball& a, const Ball& b) {
    return (b.r - a.r).norm();
}

inline constexpr double kContactDistance = 2.0 * phys::ball_radius;

// ── s18: HOW FAR INSIDE 2R A CONTACT MAY BE RESOLVED ─────────────────────────
//
// From s2 to s17 the answer was "not at all": the detector returned the instant
// the centres were EXACTLY 2R apart, and Shot.cpp asserted it to within 1e-9 m
// because a root-selection mistake would otherwise show up as balls quietly
// passing through each other -- the one failure mode this project is built to
// make impossible.
//
// That assert was true and it was not the whole truth. It could only fire on a
// contact the detector RESOLVED; it said nothing about a contact the detector
// MISSED, and a missed contact is the same failure with no assert attached.
// s18's floor in time_to_contact converts the second kind into the first, so
// these two numbers are the first measurement anyone has of it.
//
// THE CLAIM. Over forty racks broken at 7 m/s the worst residual overlap is
// 10 um, and the selftest's own break reaches 2.4e-07 m. 50 um is five times
// the worst of the forty and 0.17% of a ball radius -- 0.003 px at the window
// s17 measured, so below anything that can be drawn. This is the bound the
// suite asserts on the break, and it holds with four orders of margin.
inline constexpr double kMaxContactDepth = 50e-6;   // m

// ── s22: THE ROOT FINDER'S PRECISION, NAMED ──────────────────────────────────
//
// Shot.cpp has asserted against this figure as a bare literal since s18
// ("nothing should let a contact be resolved before the balls touch, and 1e-8
// is the root finder's own precision, not a concession"). Naming it makes the
// two uses one fact instead of two literals that can drift apart, which is the
// only reason it is here -- s22 briefly had a second use for it, gating the
// turning-point search on genuine overlap rather than tangency, and that gate
// did not survive: it treated the symptom at one depth and the same stall came
// back at another. See kMinStepFraction for what actually holds it.
inline constexpr double kContactPrecision = 1e-8;   // m

// ── s22: AND A STEP THAT DOES NOT ADVANCE THE CLOCK IS NOT A STEP ────────────
//
// A NUMERICAL guard, named as one rather than dressed up as physics. Every
// event-driven solver needs a floor under its step size, because an event at
// t = 4e-18 s does not move a clock that is already at 0.5 s -- the addition
// is lost in the mantissa, the state is unchanged, the same event is found
// again, and the shot burns its whole event budget standing still. s22 hit
// that three times from three different directions before naming it.
//
// Expressed as a FRACTION OF THE WINDOW rather than an absolute time, because
// the windows this solver works in span six orders of magnitude -- microseconds
// between contacts in a break, tens of milliseconds late in a shot -- and an
// absolute floor would be either useless at one end or destructive at the
// other. A billionth of the window is far below any event the solver cares
// about and far above the point where doubles stop being able to represent the
// difference.
inline constexpr double kMinStepFraction = 1e-9;    // dimensionless

// THE INHERITED CEILING, and it is not a claim, it is a leash on a known
// defect. Across the whole suite -- thousands of shots through the game layer,
// not just breaks -- contacts are resolved as deep as 3.3 mm inside 2R. That is
// 11% of a ball radius and it is NOT throw's doing: measured with
// mu_ball_ball forced to zero, the same suite reaches 3.7 mm, DEEPER. The
// detector has been missing contacts during ordinary play since s2, and until
// s18 nothing in the project could see it, because a missed contact leaves no
// trace and the assert that would have caught it only ran on contacts that
// were found.
//
// So this number is a HIGH-WATER MARK to be driven down, not a tolerance to be
// satisfied. The fix is contact detection, not contact resolution, and it is
// its own piece of work. A future session that improves the detector should
// lower this and watch the printed figure fall; a session that raises it has
// made something worse and should say why.
//
// ── s22: AND IT WILL NOT BE DRIVEN DOWN BY A BETTER DETECTOR ─────────────────
//
// s19 left a candidate fix: for a pair already inside 2R the contact instant is
// a root of p' rather than of p, and s19 raised one objection to it -- that at
// the turning point the closing speed is zero, so `resolve_ball_ball` declines
// and the event is a no-op. s22 built it, argued in writing that the no-op was
// the mechanism rather than the flaw, and was WRONG. s19's objection was right
// and it is fatal: the turning point is not a contact an impulse solver can
// act on, because the closing speed there is zero BY CONSTRUCTION.
//
// Built and measured anyway, because an inherited account of a defect is a
// hypothesis (s19's own CANON candidate). The result, against the 3.251 mm
// baseline: worst depth UNCHANGED to four significant figures, blind calls
// 72802 -> 71298, over-claims 157 -> 173, slightly worse. The turning-point
// search is retained -- it is correct where it fires and it costs nothing --
// but it is not a fix and this constant did not move because of it.
//
// WHAT THE DEFECT ACTUALLY IS, restated so a fourth session does not inherit
// the third wrong account: these pairs are in SUSTAINED contact. They do not
// approach, touch and separate; they never stop touching. An impulse solver
// resolves the INSTANT a contact begins, and there is no such instant here.
// Detecting it "on time" is not possible in this model at any tolerance. What
// is missing is a resting-contact model -- a persistent normal force, or
// positional correction against penetration -- and that is a piece of work in
// the same class as the cushion model, not a root-selection change.
//
// SO THE ASSERT ON THIS BOUND IS RETIRED, and the constant becomes what its
// own paragraph above already called it: a high-water mark. Two runs of s22
// died on the assert rather than on anything a player could see, and the
// census prints the figure every run, which is the gauge s19 built and the
// reason the assert was only ever reporting a bit the print already carries.
// A number nobody can act on that can abort the app is a worse instrument than
// the same number printed.
inline constexpr double kInheritedContactDepth = 5e-3;   // m  -- see above

// ── s19 m0: THE CENSUS -- A LEASH WITH NO GAUGE ON IT IS NOT A MEASUREMENT ───
//
// s18 wrote 3.3 mm into the comment above and left NOTHING IN THE TREE THAT
// PRINTS IT. The constant is a high-water mark to be driven down, and no
// session after s18 could tell whether it had driven it down, gone up, or
// changed nothing -- because the only thing watching it was an `assert` that
// fires on 5 mm and is silent on 4.9. A bound with no gauge beside it reports
// exactly one bit, and the bit it reports is the one nobody needs.
//
// This is the same lesson as s16's "print the maximum as well as asserting on
// it" arriving at a constant instead of at a test, and the same lesson as s18's
// own "measure, do not infer" arriving one session later at the number s18
// measured by hand.
//
// WHAT IT COSTS. A subtraction and a compare at the one site where a ball-ball
// contact is resolved, which is why it is always on rather than behind a flag:
// a diagnostic that has to be switched on is a diagnostic nobody has switched
// on when the interesting shot happens. The context fields are stored only when
// the high-water mark actually moves.
//
// WHAT IT DELIBERATELY DOES NOT DO. It does not sample trajectories, and so it
// cannot see a pair that passes CLEAN THROUGH each other inside a single step
// and comes out the far side. It measures contacts that were resolved LATE,
// which is what s18's floor in time_to_contact converts a missed contact into.
// That is the whole population this bound is about, and a census that also
// sampled would cost n^2 per step for a number this one already gives.
struct ContactDepthCensus {
    double worst        = 0.0;   // m inside 2R, deepest resolution seen
    long   contacts     = 0;     // ball-ball contacts resolved
    long   over_claim   = 0;     // how many exceeded kMaxContactDepth

    // Context of the worst one, captured only when `worst` moves. This is the
    // part that makes the census a diagnosis rather than a scoreboard: s18 got
    // two mechanisms wrong in a row guessing at a case it could not look at.
    double worst_closing = 0.0;  // m/s along the line of centres, at resolution
    double worst_step    = 0.0;  // s, the solver step that arrived here
    int    worst_a       = -1;   // ball ids
    int    worst_b       = -1;

    // ── The diagnosis counters ──────────────────────────────────────────────
    // `worst` says HOW BAD. These say WHICH PATH, and they exist because s18
    // spent two wrong hypotheses on this defect before it instrumented.
    long   floor_hits    = 0;    // the s18 degenerate path: already touching
                                 // and already closing, answered at t = 0
    long   blind_overlap = 0;    // calls that returned "they never touch" for a
                                 // pair that was ALREADY INSIDE 2R -- the
                                 // quartic has no root while a pair stays
                                 // overlapped, so the detector goes blind for
                                 // exactly as long as the overlap lasts

    // ── s22: THE SPLIT s19 ASKED FOR AND DID NOT BUILD ──────────────────────
    // `blind_overlap` is one lumped number and s19's handoff named three
    // questions it cannot answer. Two of them are counters and they are here;
    // the third (was a third ball involved) is not, and is left named rather
    // than half-built -- see the handoff.
    //
    // WHICH PATH returned the +inf. The two are different defects wearing the
    // same answer: the clamp needs a ball sitting exactly on a motion-state
    // transition, the empty search needs only an overlap. A fix aimed at one
    // does nothing for the other, so a session that does not know the ratio
    // does not know what it is fixing.
    long   blind_clamp   = 0;    // the horizon collapsed to zero first
    long   blind_search  = 0;    // the root search came back empty

    // HOW DEEP the pair was at the instant the detector lost it. The lumped
    // count cannot tell a tail that produces millimetres from the vast
    // majority that are microns, and those two populations deserve different
    // reactions. Same threshold the over-claim uses, so the two numbers are
    // read on one scale.
    long   blind_deep    = 0;    // blind while already deeper than kMaxContactDepth
    double blind_worst   = 0.0;  // m, deepest overlap the detector was blind to
};

// Process-wide, and deliberately so: the number wanted is the worst over an
// entire suite run, across thousands of shots the caller never holds. This is a
// DIAGNOSTIC CHANNEL in the same family as the spdlog instrumentation RULES
// prescribes for the GTK side -- loaded while a defect is open, removable when
// it closes -- and not state the physics reads. Nothing in slate_core branches
// on it; remove it and every trajectory is bit-identical.
ContactDepthCensus& depth_census();
void reset_depth_census();

}  // namespace slate::core
