#include "core/Collision.hpp"
#include "core/Cushion.hpp"
#include "core/Motion.hpp"
#include "core/Poly.hpp"

#include <cmath>
#include <limits>

namespace slate::core {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// The separation polynomial for a pair, over a window in which neither ball
// changes motion state. Built from acceleration() rather than from a private
// copy of the equations of motion -- the selftest asserts that this polynomial
// and advance_within describe the same trajectory, which is the check that
// stops the detector and the advancer drifting apart.
Poly separation_poly(const Ball& a, const Ball& b) {
    const Vec3 c0 = a.r - b.r;
    const Vec3 c1 = a.v - b.v;
    const Vec3 c2 = (acceleration(a) - acceleration(b)) * 0.5;

    Poly p;
    p.degree = 4;
    p.c[0] = dot(c0, c0) - kContactDistance * kContactDistance;
    p.c[1] = 2.0 * dot(c0, c1);
    p.c[2] = dot(c1, c1) + 2.0 * dot(c0, c2);
    p.c[3] = 2.0 * dot(c1, c2);
    p.c[4] = dot(c2, c2);
    return p;
}

}  // namespace

// ── s19 m0: the census ──────────────────────────────────────────────────────
// Function-local static rather than a namespace-scope object, so there is no
// static-initialisation order to reason about and the whole thing can be
// deleted by deleting these six lines and the recorder in Shot.cpp.
ContactDepthCensus& depth_census() {
    static ContactDepthCensus c;
    return c;
}

void reset_depth_census() { depth_census() = ContactDepthCensus{}; }

namespace {

// One recorder for both blind exits, so the lumped total cannot drift away
// from the split that explains it -- the two are incremented in one place or
// they are two facts that can disagree (CANON: one factor, one truth). `which`
// is the per-path counter; everything else is common.
void record_blind(const Vec3& c0, long& which) {
    ContactDepthCensus& cen = depth_census();
    ++cen.blind_overlap;
    ++which;

    const double depth = kContactDistance - c0.norm();
    if (depth > kMaxContactDepth) ++cen.blind_deep;
    if (depth > cen.blind_worst)  cen.blind_worst = depth;
}

}  // namespace

double time_to_contact(const Ball& a, const Ball& b, double horizon) {
    if (a.pocketed || b.pocketed) return kInf;

    const Vec3 c0 = a.r - b.r;
    const Vec3 c1 = a.v - b.v;

    // ── s18: THE FLOOR UNDER THE ROOT FINDER, AND IT GOES FIRST ─────────────
    // A pair that is ALREADY touching and ALREADY closing is in contact NOW,
    // and does not need a root -- or a horizon -- to say so.
    //
    // This is not belt-and-braces. TWO separate paths below return "they never
    // touch" for a pair that is touching:
    //
    //   * THE HORIZON CLAMP. If either ball is at a motion-state transition
    //     the window is zero and the function returns kInf before any root
    //     finding happens. Perfectly correct for a pair in flight, and wrong
    //     for a pair in contact, because a contact at t = 0 needs no window.
    //   * THE FLAT QUARTIC. As both the separation and the closing speed
    //     approach zero the polynomial near t = 0 sits below the bracketing
    //     finder's own tolerance across the whole window, so `real_roots_in`
    //     returns nothing.
    //
    // Both were measured, not supposed, and the consequence of either is the
    // same: the pair is reported as never touching and the two balls ROLL
    // THROUGH EACH OTHER. Contact friction makes this common, because friction
    // is exactly the mechanism that drags a slow ball onto its neighbour and
    // leaves it there instead of bouncing it away -- but it is NOT what caused
    // it. Measured with friction switched off, the same suite reaches 3.7 mm
    // of interpenetration, DEEPER than with it on. The hole predates throw by
    // sixteen sessions; throw is what walked into it hard enough to be seen.
    //
    // The degenerate case is the one the algebra can answer without the
    // finder, so it is answered here rather than by loosening a tolerance
    // somewhere that would also weaken the healthy cases.
    // ── s22: AND "CLOSING" MEANS FASTER THAN A BALL IS ALLOWED TO BE AT REST ─
    //
    // The test here was `dot(c0, c1) < 0.0` -- closing by any amount at all,
    // including by an amount no impulse can act on. s22 found the loop that
    // hides behind it: two balls resting in contact, 1.6e-16 m apart, with a
    // relative closing speed of 4.4e-19 m/s. The floor reports a contact,
    // `resolve_ball_ball` computes an impulse ten orders of magnitude below
    // the velocities it is added to, the addition is lost in the mantissa, the
    // closing speed comes back BYTE-IDENTICAL, and the floor reports the same
    // contact again. The clock never advances and the shot spends all 4096 of
    // its events on one pair.
    //
    // This is not new in s22 -- the floor has read this way since s18 -- but
    // s22's turn logic changed enough trajectories to walk a game into it, and
    // that is how it was found. Recorded plainly because a latent
    // non-terminating loop found by accident is the kind of thing that gets
    // written off as "the change that exposed it caused it".
    //
    // `kRestEpsilon` is the speed below which this project already declines to
    // call a BALL moving. A pair approaching more slowly than one ball is
    // allowed to be at rest is not closing, and saying so here reuses the
    // definition instead of inventing a second one (CANON: one factor, one
    // truth). Nothing else changes: every contact with a real closing speed
    // takes exactly the path it took before.
    const bool   inside  = c0.norm() <= kContactDistance;
    const double closing = inside ? -dot(c0, c1) / c0.norm() : 0.0;
    if (inside && closing > kRestEpsilon) { ++depth_census().floor_hits; return 0.0; }

    // CLAMP THE WINDOW TO WHERE THE POLYNOMIAL IS TRUE. Each ball's quadratic
    // path is only its path until its motion state ends; past that the
    // acceleration changes and the parabola extrapolates into fiction -- a
    // sliding ball's curve turns around and comes back, so a ball it is
    // receding from looks like a future contact.
    //
    // The caller owns the window, but it is not allowed to own it WRONGLY.
    // Enforcing the bound here rather than documenting it makes the misuse
    // impossible instead of merely discouraged (CANON: discipline through
    // construction). Found by the selftest's receding-ball assertion, which
    // was written expecting the caller's contract to be honoured on trust.
    horizon = std::fmin(horizon,
                        std::fmin(time_to_transition(a), time_to_transition(b)));
    if (!(horizon > 0.0)) {
        if (inside) record_blind(c0, depth_census().blind_clamp);
        return kInf;
    }

    const Vec3 c2 = (acceleration(a) - acceleration(b)) * 0.5;

    // Conservative early out. Over [0, T] the separation cannot change by more
    // than |c1| T + |c2| T^2, so a pair further apart than that plus 2R cannot
    // possibly touch. This is a bound, not a heuristic -- it can only reject
    // pairs that provably do not collide -- and on a full rack it rejects most
    // of the 120 of them before any root finding happens.
    const double reach = c1.norm() * horizon + c2.norm() * horizon * horizon;
    if (c0.norm() - kContactDistance > reach) return kInf;   // cannot be inside

    const Poly p  = separation_poly(a, b);
    const Poly dp = p.derivative();

    double roots[4];
    const int n = real_roots_in(p, 0.0, horizon, roots);

    // Ascending order, so the first CLOSING root is the collision. A positive
    // derivative is the pair coming apart -- the exit side of an overlap, or a
    // contact that was already resolved at this instant.
    for (int i = 0; i < n; ++i)
        if (dp.eval(roots[i]) < 0.0) return roots[i];

    // ── s22: "NO CROSSING" IS NOT "NO CONTACT" ──────────────────────────────
    //
    // The search above is exhaustive and correct, and answers the question it
    // was asked: does this pair CROSS 2R in the window. For a pair OUTSIDE 2R
    // that is the same question as "do they touch", which is why the mistake
    // survived sixteen sessions. For a pair already INSIDE, it is not: the
    // quartic sits entirely below zero, has no root to find, and the pair is
    // reported as never touching for as long as the overlap lasts. s19
    // measured that at 69188 calls in one suite run -- a routine answer, not a
    // corner.
    //
    // For such a pair the interesting instant is not a root of `p` but of
    // `p'`. `p' > 0` is the pair coming apart and `p' < 0` is the pair
    // closing, so the first downward crossing of `p'` is the moment an
    // overlapped pair stops separating and begins to close again -- which is
    // the SHALLOWEST point of the excursion. The floor at the top of this
    // function then catches it on the following step, at that depth, instead
    // of after the pair has been driven all the way down blind.
    //
    // s19 wrote this candidate down and raised an objection to it: at the
    // turning point the closing speed is exactly zero, so `resolve_ball_ball`
    // returns without an impulse and the event is a no-op. That is true and it
    // is the MECHANISM rather than a flaw. This call site does not exist to
    // apply an impulse; it exists to stop the solver stepping blind across an
    // overlap. The impulse arrives one step later, from the floor, at a depth
    // this return is what bounds.
    //
    // Strictly positive roots only. A root at t = 0 would return a zero-length
    // step to a resolver that will decline to act on it, and the loop would
    // re-enter on an unchanged position -- a stall, which is a worse failure
    // than the blindness it replaces. At t = 0 the honest answer is the one
    // this function already gave: blind for one step, and the floor takes it
    // next. `real_roots_in` is exclusive of neither endpoint, so the test is
    // made here rather than assumed of it.
    // ── AND THE TURN IS ONLY WORTH STOPPING FOR IF BLINDNESS WOULD COST ─────
    //
    // Two runs were spent learning that the turning point cannot be returned
    // unconditionally, and the reason is structural rather than numerical:
    // AT THE TURN THE CLOSING SPEED IS ZERO BY CONSTRUCTION, so
    // `resolve_ball_ball` takes its separating-pair guard and returns without
    // an impulse. The event changes nothing. For a pair in sustained contact
    // -- two slow balls resting against each other, which is common traffic
    // late in a shot -- the turn is then permanently a few picoseconds away,
    // the solver resolves nothing at a clock that does not advance, and the
    // shot burns all 4096 of its events on one pair. Both runs stalled on
    // balls 2 and 3 of the same game, at depths of 6e-17 m and 3e-07 m, which
    // is what says the cure is not a depth threshold.
    //
    // So the turn is not returned as a contact. It is returned as a REASON TO
    // END THE STEP, and it earns that only when stepping blind across it would
    // cost real depth: the pair turns, closes again inside the same window,
    // and arrives at the far end deeper than the project's own over-claim
    // bound. Below that the blindness is free and the honest answer is the one
    // this function already gave.
    //
    // Tying the gate to kMaxContactDepth rather than to a fraction of the
    // window is the point. It is the same 50 um the census counts over-claims
    // against, so the intervention is measured in the units the defect is
    // measured in, and a resting pair -- which gains no depth at all -- is
    // excluded by the harm it does not do rather than by a tuned tolerance.
    // `n == 0` is load-bearing and not a micro-optimisation. A pair with a root
    // the loop above rejected has one that is SEPARATING -- it exits 2R cleanly
    // inside this window -- and for that pair "no contact here" is the right
    // answer and always was. Reaching the turn logic for it resolves a contact
    // at a separation OUTSIDE 2R, which is what Shot.cpp's "resolved BEFORE the
    // balls touch" assert exists to catch, and did, on the first run without
    // this line.
    if (inside && n == 0) {
        double droots[4];
        const int dn = real_roots_in(dp, 0.0, horizon, droots);
        for (int i = 0; i < dn; ++i) {
            if (!(droots[i] > horizon * kMinStepFraction) ||
                dp.derivative().eval(droots[i]) >= 0.0)
                continue;

            // Separation at the turn (the shallowest point of the excursion)
            // against separation at the far end of the window. p is
            // d^2 - 4R^2, so both come back through the same square root.
            const double d2_turn = p.eval(droots[i]) + kContactDistance * kContactDistance;
            const double d2_end  = p.eval(horizon)   + kContactDistance * kContactDistance;
            if (!(d2_turn > 0.0) || !(d2_end > 0.0)) break;

            if (std::sqrt(d2_turn) - std::sqrt(d2_end) > kMaxContactDepth)
                return droots[i];
            break;      // the first turn is the only one that matters; a
                        // second lies past a re-closure this window will not
                        // reach.
        }

    }

    if (inside) record_blind(c0, depth_census().blind_search);
    return kInf;
}

void resolve_ball_ball(Ball& a, Ball& b, double e, double mu) {
    // The line of centres. The NORMAL impulse happens entirely along it; the
    // friction impulse below happens entirely across it.
    const Vec3 n = unit(b.r - a.r);
    if (n.norm2() == 0.0) return;               // coincident centres: no normal

    const double vn = dot(b.v - a.v, n);        // negative while closing
    if (vn >= 0.0) return;                      // already separating -- an
                                                // impulse here would ADD energy

    // ── The normal impulse ──────────────────────────────────────────────────
    // Equal masses. The normal components exchange, scaled by (1+e)/2:
    //
    //     a.v += ((1+e)/2) (v_rel . n) n
    //     b.v -= ((1+e)/2) (v_rel . n) n
    //
    // At e = 1 and mu = 0 that is a clean exchange of normal velocity, from
    // which the 90-degree tangent rule falls out: a stunned cue ball is left
    // with only its TANGENTIAL component, which is by construction
    // perpendicular to the line the object ball departs along. The rule every
    // player knows is not an approximation here -- it is what the algebra
    // says, independent of mass, radius and friction -- and the selftest
    // asserts it as such, by asking for a frictionless contact rather than by
    // trusting that this one is.
    const Vec3 dv = (0.5 * (1.0 + e) * vn) * n;
    a.v += dv;
    b.v -= dv;

    // Magnitude of the normal impulse actually applied, which is what Coulomb
    // caps against. |dv| is the speed change of ONE ball, so J_n = m |dv|.
    const double Jn = phys::ball_mass * dv.norm();

    // ── The friction impulse: THROW (s18) ───────────────────────────────────
    // Slip of a's surface across b's, at the contact point. The contact is at
    // +R n from a and at -R n from b, so the two cross products come out as a
    // SUM of the spins rather than a difference -- see the header; this is the
    // line to re-derive first if throw ever comes out backwards.
    if (mu > 0.0 && Jn > 0.0) {
        const double R = phys::ball_radius;
        const Vec3   u = (a.v - b.v) + (R * cross(a.w + b.w, n));
        const Vec3   ut = u - dot(u, n) * n;
        const double s  = ut.norm();
        if (s > 0.0) {
            const Vec3 t = ut / s;

            // Capped OR slip-arrested, the same fork resolve_ball_cushion has
            // carried since s5. The arresting impulse is m|u_t|/7 exactly:
            // each ball's contact point responds to a tangential impulse with
            // (1/m + R^2/I), and I = (2/5) m R^2 makes that 7/(2m) apiece, so
            // the slip changes by -7 J_t / m. The 7 is derived, not tuned.
            const double Jt = std::fmin(mu * Jn, phys::ball_mass * s / 7.0);

            // Friction drags b ALONG the slip and holds a back: the object
            // ball leaves off the line of centres, which is the whole effect.
            b.v += (Jt / phys::ball_mass) * t;
            a.v -= (Jt / phys::ball_mass) * t;

            // Both balls take the SAME angular impulse, which is the part that
            // looks wrong and is not: a's contact is at +R n with the impulse
            // along -t, b's is at -R n with the impulse along +t, and both
            // cross products land on -(R n x t).
            const Vec3 dw = -(Jt * R / phys::ball_inertia) * cross(n, t);
            a.w += dw;
            b.w += dw;

            // PLANAR PROJECTION. The slip is computed in three dimensions --
            // which is what makes a rolling cue ball throw less than a stunned
            // one, because its downward surface slip eats most of the friction
            // budget -- and the vertical velocity that produces is discarded
            // here, at the one line where it enters. Named energy sink, not a
            // silent one: exactly what resolve_ball_cushion does with Han's
            // into-slate velocity, for exactly the same reason (MotionState
            // has no Airborne, and classify() asserts on a non-zero v.z).
            a.v.z = 0.0;
            b.v.z = 0.0;
        }
    }

    // Both balls are in general off the rolling manifold now, so the
    // classifier -- not this function -- decides what state that is. A cue
    // ball carrying topspin leaves the collision sliding and its own friction
    // then curves it forward off the tangent line, which is why that line is a
    // MOMENTARY truth here for the same reason it is one on a real table.
    a.s = classify(a);
    b.s = classify(b);
}

// ── The rail: Han 2005, as a rigid-body impulse ──────────────────────────────
//
// Han's model is an INSTANTANEOUS, FRICTIONAL contact with restitution, at a
// point a distance eps ABOVE the ball centre -- the cushion nose height, which
// sets the contact angle theta = arcsin(eps/R). That is the physics. We apply
// it as the rigid-body impulse it is, rather than transcribing Kiefl's
// published closed form of it.
//
// WHY NOT THE CLOSED FORM. Kiefl's blog gives Han's outgoing velocities in
// closed form (with two sign corrections of his own). Transcribed exactly,
// those equations INJECT ENERGY: a no-spin ball into a rail at 2 m/s rebounds
// at (1+e) v = 3.72 m/s instead of e v = 1.72 m/s -- the elastic normal term
// reads -(1+e) c cos(theta) where the outgoing normal speed should be e c.
// Fed into simulate(), a rail that adds energy wedges a ball against itself and
// the velocities diverge. The plane-detection assert in Shot.cpp caught it on
// the first run (convergent evidence: the guard fired rather than shipping a
// silently-wrong solver). Rather than patch a mistranscribed closed form, this
// derives the impulse from first principles, which is unambiguous and self-
// checking -- energy CANNOT increase, and the selftest asserts it does not.
// The discrepancy is recorded in docs/physics-notes.md so it stays recorded,
// the way s4 recorded the mu_roll mismatch.
//
// THE GEOMETRY. In the cushion's {n, t, z_hat} basis (n = outward normal, into
// the rail), the contact point sits toward the rail and up by eps:
//
//     contact, relative to centre:  c = R cos(theta) * n + R sin(theta) * z_hat
//
// so the OUTWARD CONTACT NORMAL (centre -> contact, unit) is
//
//     N = cos(theta) * n + sin(theta) * z_hat.
//
// A normal restitution impulse along -N reverses the contact-point's normal
// velocity to -e times its incoming value; a friction impulse opposes the
// tangential slip at the contact, capped at mu times the normal impulse. Both
// use the reduced mass k = 1/m + |c x d|^2 / I for their impulse direction d,
// which is what folds the ball's rotational inertia into the contact.
void resolve_ball_cushion(Ball& b, const Cushion& c, double e, double mu) {
    const double R = phys::ball_radius;
    const double m = phys::ball_mass;
    const double I = phys::ball_inertia;
    const double th = phys::cushion_theta();
    const double ct = std::cos(th);
    const double st = std::sin(th);

    // The outward direction of THIS contact. For a plane segment it is the
    // rail's own normal; for a jaw tip it is the line from the tip to the ball
    // centre, computed at the contact. Everything below is written in that
    // frame and so is indifferent to which form produced it -- a jaw is a rail
    // whose normal turns with where you clipped it, which is exactly why a
    // ball rattling in the jaws leaves at an angle a flat rail could not give.
    const Vec3 nrm = cushion_normal(c, b);

    // Contact point relative to the centre, and the outward contact normal, in
    // table coordinates. z_hat is shared by the table and cushion frames.
    const Vec3 cvec = (R * ct) * nrm + (R * st) * Z_HAT;
    const Vec3 N    = ct * nrm + st * Z_HAT;          // unit: |cvec| == R

    // Velocity of the material point at the contact, and its component along
    // the outward normal. Approaching the rail means this is positive.
    Vec3 uc = b.v + cross(b.w, cvec);
    const double vn = dot(uc, N);
    if (vn <= 0.0) return;                 // separating: an impulse would ADD
                                           // energy (mirrors the ball-ball guard)

    // Normal restitution impulse, magnitude (1+e) vn / k_n, applied along -N.
    const Vec3   rn = cross(cvec, N);
    const double kn = 1.0 / m + rn.norm2() / I;
    const double Jn = (1.0 + e) * vn / kn;
    b.v -= (Jn / m) * N;
    b.w -= (Jn / I) * cross(cvec, N);

    // Tangential friction impulse, opposing the remaining slip at the contact,
    // capped by Coulomb's mu * Jn. This is the channel that transmits english:
    // a ball's w.z produces a sideways slip at the contact, so the friction
    // impulse deflects the rebound and partly consumes the spin -- the reason
    // Han is the model this milestone wanted, over a naive normal reflection.
    uc = b.v + cross(b.w, cvec);
    const Vec3   vt = uc - dot(uc, N) * N;
    const double s  = vt.norm();
    if (s > 0.0) {
        const Vec3   T  = vt / s;
        const Vec3   rt = cross(cvec, T);
        const double kt = 1.0 / m + rt.norm2() / I;
        const double Jt = std::fmin(mu * Jn, s / kt);   // capped OR slip-arrested
        b.v -= (Jt / m) * T;
        b.w -= (Jt / I) * cross(cvec, T);
    }

    // Planar projection: discard the into-slate normal velocity the rail just
    // produced (HANDOFF fork 5, "the slate absorbs it"). Dropped explicitly, at
    // the one line where it re-enters, so the energy sink is named not silent.
    // Position is pinned to the cloth; the ball stays on the plane by
    // construction, which is exactly the slate absorbing the z-impulse.
    b.v.z = 0.0;
    b.r.z = R;

    // The rail leaves the ball off the rolling manifold in general, so it
    // re-enters as a sliding ball whose own cloth friction takes over. The
    // classifier is the authority on which state that is.
    b.s = classify(b);
}

}  // namespace slate::core
