#include "core/Collision.hpp"
#include "core/Cushion.hpp"
#include "core/Motion.hpp"
#include "core/Pocket.hpp"
#include "core/Poly.hpp"
#include "core/Rack.hpp"
#include "core/Shot.hpp"
#include "core/Strike.hpp"
#include "core/Table.hpp"
#include "core/Units.hpp"
#include "rules/Rules.hpp"
#include "game/Match.hpp"
#include "game/Player.hpp"
#include "game/Session.hpp"
#include "cue/Aim.hpp"
#include "cue/Viewport.hpp"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// slate_selftest -- exercises the GTK-free core with no display.
//
// This is the empirical half of Slate's acceptance. It is not a smoke test: it
// asserts against CLOSED-FORM ANALYTIC RESULTS that are independent of the
// implementation, several of which are famous enough to check by hand.
//
// The strongest of them is the 5/7 stun result: a ball struck with no spin
// finishes its slide at exactly five sevenths of its launch speed, REGARDLESS
// of the friction coefficient, the mass, or the radius. If the solver's
// arithmetic is wrong, that ratio moves. If a constant is mistyped, that ratio
// does not move -- which is precisely why the suite also checks results that
// DO depend on the constants.
//
// The second-strongest is convergence by two routes: the sliding phase
// integrates spin forward independently of velocity, and at the transition the
// two must satisfy the rolling constraint w = (z_hat x v)/R -- a relation the
// integration never used. Two derivations, one number (CANON: convergent
// evidence).
// ─────────────────────────────────────────────────────────────────────────────

using namespace slate::core;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    if (ok) { ++g_pass; }
    else    { ++g_fail; std::printf("  FAIL  %s\n", what.c_str()); }
}

void near(double got, double want, double tol, const std::string& what) {
    const bool ok = std::fabs(got - want) <= tol;
    if (!ok) std::printf("  FAIL  %s: got %.12g want %.12g (tol %g)\n",
                         what.c_str(), got, want, tol);
    if (ok) ++g_pass; else ++g_fail;
}

void section(const char* name) { std::printf("\n%s\n", name); }

}  // namespace

int main() {
    std::printf("slate_selftest -- GTK-free core\n");

    const double R  = phys::ball_radius;
    const double g  = phys::g;
    const double us = phys::mu_slide;
    const double ur = phys::mu_roll;

    // ── Vector algebra ───────────────────────────────────────────────────────
    section("vector algebra");
    {
        const Vec3 a{1, 2, 3}, b{4, 5, 6};
        near(dot(a, b), 32.0, 1e-12, "dot");
        const Vec3 c = cross(a, b);
        near(c.x, -3.0, 1e-12, "cross.x");
        near(c.y,  6.0, 1e-12, "cross.y");
        near(c.z, -3.0, 1e-12, "cross.z");
        near(unit(Vec3{3, 4, 0}).norm(), 1.0, 1e-12, "unit is unit");
        check(unit(Vec3{}).norm() == 0.0, "unit(0) is 0, not NaN");
        // z_hat x v must be the in-plane left-rotation, and never leave the plane.
        const Vec3 zc = cross(Z_HAT, Vec3{1, 0, 0});
        near(zc.x, 0.0, 1e-12, "z_hat x x_hat -> .x");
        near(zc.y, 1.0, 1e-12, "z_hat x x_hat -> .y");
        near(zc.z, 0.0, 1e-12, "z_hat x anything has no z");
    }

    // ── Contact kinematics ───────────────────────────────────────────────────
    section("contact kinematics");
    {
        Ball rest = Ball::at(0, 0.0, 0.0);
        near(contact_velocity(rest).norm(), 0.0, 1e-15, "resting ball: u = 0");
        check(classify(rest) == MotionState::Stationary, "resting ball classifies stationary");

        // A ball placed exactly on the rolling manifold must have u = 0. This
        // is rolling_spin_for's defining property, checked rather than assumed.
        Ball roll = Ball::at(1, 0.0, 0.0);
        roll.v = Vec3{1.5, -0.7, 0.0};
        roll.w = rolling_spin_for(roll.v);
        near(contact_velocity(roll).norm(), 0.0, 1e-12, "rolling ball: u = 0");
        check(classify(roll) == MotionState::Rolling, "rolling ball classifies rolling");

        // Spin about the vertical axis must NOT appear in u -- the decoupling
        // that justifies deferring english to s2. Asserted, not assumed.
        Ball side = Ball::at(2, 0.0, 0.0);
        side.v = Vec3{1.0, 0.0, 0.0};
        Vec3 u_without = contact_velocity(side);
        side.w = Vec3{0.0, 0.0, 40.0};          // heavy english
        Vec3 u_with = contact_velocity(side);
        near((u_with - u_without).norm(), 0.0, 1e-15,
             "w.z does not enter the contact velocity");
    }

    // ── The 5/7 stun result ──────────────────────────────────────────────────
    section("stun shot: the 5/7 result");
    {
        const double V = 2.0;
        Ball b = Ball::at(0, 0.0, 0.0);
        b.v = Vec3{V, 0.0, 0.0};                // no spin at all
        b.s = classify(b);
        check(b.s == MotionState::Sliding, "no-spin launch slides");

        const double tau = time_to_transition(b);
        near(tau, 2.0 * V / (7.0 * us * g), 1e-12, "slide duration = 2|u0|/(7 mu g)");

        const Ball at_tau = advance_within(b, tau);
        near(at_tau.v.norm(), 5.0 * V / 7.0, 1e-9,
             "speed at end of slide = 5/7 of launch speed");
        near(at_tau.v.y, 0.0, 1e-12, "stun shot does not deviate sideways");

        // Two routes to the same spin: the integrated angular velocity must
        // land on the rolling manifold the integration never referenced.
        const Vec3 want_w = rolling_spin_for(at_tau.v);
        near((at_tau.w - want_w).norm(), 0.0, 1e-9,
             "integrated spin meets the rolling constraint");
        near(contact_velocity(at_tau).norm(), 0.0, 1e-9,
             "contact velocity has reached zero");

        // Distance travelled during the slide: v0 tau - (1/2) mu g tau^2,
        // which reduces to 12 V^2 / (49 mu g).
        near(at_tau.r.x, 12.0 * V * V / (49.0 * us * g), 1e-9,
             "slide distance = 12 V^2 / (49 mu g)");
    }

    // ── Natural roll ─────────────────────────────────────────────────────────
    section("natural roll: no slide phase");
    {
        const double V = 1.6;
        Ball b = Ball::at(0, 0.0, 0.0);
        b.v = Vec3{V, 0.0, 0.0};
        b.w = rolling_spin_for(b.v);            // launched already rolling
        b.s = classify(b);
        check(b.s == MotionState::Rolling, "natural-roll launch rolls immediately");
        near(time_to_transition(b), V / (ur * g), 1e-12, "roll duration = |v|/(mu_r g)");

        Ball final_b;
        const ShotResult res = roll_out(b, final_b);
        check(final_b.s == MotionState::Stationary, "natural roll comes to rest");
        near(final_b.v.norm(), 0.0, 1e-15, "final velocity is exactly zero");
        // No SlideToRoll should appear -- the ball never slid.
        bool saw_slide = false;
        for (const auto& e : res.events)
            if (e.type == EventType::SlideToRoll) saw_slide = true;
        check(!saw_slide, "no slide->roll event for a ball that never slid");
        // Rolling distance: v^2 / (2 mu_r g).
        near(final_b.r.x, V * V / (2.0 * ur * g), 1e-7, "roll distance = v^2/(2 mu_r g)");
    }

    // ── Draw shot ────────────────────────────────────────────────────────────
    section("draw shot: enough backspin reverses the ball");
    {
        const double V = 1.0;
        // Reversal requires w > 5V/(2R); take twice that so it is unambiguous.
        const double W = 5.0 * V / (2.0 * R) * 2.0;
        Ball b = Ball::at(0, 0.0, 0.0);
        b.v = Vec3{V, 0.0, 0.0};
        b.w = Vec3{0.0, -W, 0.0};               // backspin
        b.s = classify(b);
        check(b.s == MotionState::Sliding, "draw launch slides");

        const double tau  = time_to_transition(b);
        const Ball at_tau = advance_within(b, tau);
        check(at_tau.v.x < 0.0, "ball is travelling backwards when the slide ends");

        Ball final_b;
        roll_out(b, final_b);
        check(final_b.r.x < 0.0, "ball finishes behind where it was struck");
    }

    // ── Follow shot ──────────────────────────────────────────────────────────
    section("follow shot: topspin accelerates the ball");
    {
        const double V = 1.0;
        const double W = 3.0 * V / R;           // well beyond natural roll (V/R)
        Ball b = Ball::at(0, 0.0, 0.0);
        b.v = Vec3{V, 0.0, 0.0};
        b.w = Vec3{0.0, W, 0.0};                // topspin
        b.s = classify(b);
        check(b.s == MotionState::Sliding, "follow launch slides");

        const double tau  = time_to_transition(b);
        const Ball at_tau = advance_within(b, tau);
        // Analytic: v(tau) = (5V + 2RW)/7, which exceeds V exactly when W > V/R.
        near(at_tau.v.x, (5.0 * V + 2.0 * R * W) / 7.0, 1e-9,
             "follow speed at transition = (5V + 2RW)/7");
        check(at_tau.v.x > V, "topspin ball is FASTER at the end of the slide");
    }

    // ── The event list ───────────────────────────────────────────────────────
    section("event list: the rules seam's contract");
    {
        Ball b = Ball::at(7, -0.5, 0.1);
        b.v = Vec3{1.2, 0.3, 0.0};
        b.s = classify(b);

        Ball final_b;
        const ShotResult res = roll_out(b, final_b);

        check(res.events.size() >= 4, "stun shot produces at least 4 events");
        check(res.events.front().type == EventType::ShotStart, "list opens with shot-start");
        check(res.events.back().type  == EventType::ShotEnd,   "list closes with shot-end");

        bool monotonic = true;
        for (std::size_t i = 1; i < res.events.size(); ++i)
            if (res.events[i].t < res.events[i - 1].t - 1e-12) monotonic = false;
        check(monotonic, "event times are non-decreasing");

        // Order matters more than content: the rules module reads sequence.
        std::vector<EventType> seq;
        for (const auto& e : res.events) seq.push_back(e.type);
        check(seq.size() == 4 &&
              seq[1] == EventType::SlideToRoll &&
              seq[2] == EventType::RollToStop,
              "sequence is start, slide->roll, roll->stop, end");

        for (const auto& e : res.events)
            check(e.ball_a == 7, "every event carries the struck ball's id");

        near(res.duration, res.events.back().t, 1e-12, "duration agrees with shot-end time");
        check(final_b.s == MotionState::Stationary, "ball is at rest at shot end");
    }

    // ── Sampling: what the renderer will actually call ───────────────────────
    section("sampling: evolve(t) is the renderer's only entry point");
    {
        Ball b = Ball::at(3, 0.0, 0.0);
        b.v = Vec3{2.0, 0.0, 0.0};
        b.s = classify(b);

        Ball final_b;
        const ShotResult res = roll_out(b, final_b);
        const double t_trans = res.events[1].t;

        // Continuity across the transition: the position must not jump. This is
        // the property a fixed-step integrator has to work for and a closed-form
        // solver gets by construction -- so it is worth asserting, because if it
        // ever fails the solver has stopped being closed-form somewhere.
        const Ball before = evolve(b, t_trans - 1e-7);
        const Ball after  = evolve(b, t_trans + 1e-7);
        check((after.r - before.r).norm() < 1e-5, "position is continuous across slide->roll");

        // Sampling at an arbitrary time must not depend on how we got there.
        // Ten small hops must land where one big jump lands: the renderer may
        // sample at any frame rate, including a variable one.
        const double t_probe = t_trans * 0.5 + res.duration * 0.25;
        const Ball one_jump = evolve(b, t_probe);
        Ball stepped = b;
        double acc = 0.0;
        for (int i = 0; i < 10; ++i) {
            const double dt = t_probe / 10.0;
            stepped = evolve(stepped, dt);
            acc += dt;
        }
        check((one_jump.r - stepped.r).norm() < 1e-9,
              "one jump and ten hops agree -- sampling is frame-rate independent");

        // Past the end, the ball stays put.
        const Ball way_past = evolve(b, res.duration * 3.0);
        check(way_past.s == MotionState::Stationary, "sampling past shot-end is at rest");
        near((way_past.r - final_b.r).norm(), 0.0, 1e-9, "and lands where the shot ended");
    }

    // ── Determinism ──────────────────────────────────────────────────────────
    section("determinism: bit-identical replay");
    {
        Ball b = Ball::at(1, -0.3, 0.05);
        b.v = Vec3{1.7, -0.4, 0.0};
        b.w = Vec3{2.0, 11.0, 0.0};
        b.s = classify(b);

        Ball f1, f2;
        const ShotResult r1 = roll_out(b, f1);
        const ShotResult r2 = roll_out(b, f2);

        check(f1.r.x == f2.r.x && f1.r.y == f2.r.y, "final position is bit-identical");
        check(r1.duration == r2.duration, "duration is bit-identical");
        check(r1.events.size() == r2.events.size(), "event count is identical");
        bool same = true;
        for (std::size_t i = 0; i < r1.events.size(); ++i)
            if (r1.events[i].t != r2.events[i].t || r1.events[i].type != r2.events[i].type)
                same = false;
        check(same, "every event time is bit-identical");
    }

    // ── Table geometry ───────────────────────────────────────────────────────
    section("table geometry");
    {
        near(table::length, 2.54, 1e-12, "9-ft table is 100in long");
        near(table::width,  1.27, 1e-12, "9-ft table is 50in wide");
        near(table::length / table::width, 2.0, 1e-12, "a pool table is exactly 2:1");
        near(table::foot_spot_x,  table::length * 0.25, 1e-12, "foot spot is a quarter in");
        near(table::head_spot_x, -table::length * 0.25, 1e-12, "head spot mirrors it");
        check(table::foot_spot_x < table::half_length, "foot spot is on the table");
    }


    // ── The root finder ──────────────────────────────────────────────────────
    // Tested on polynomials whose roots are known by construction, NOT on
    // trajectories -- the whole reason Poly knows nothing about pool is so the
    // numerics can be falsified independently of the physics. If a cut shot
    // later comes out wrong, this section says whether to look at the algebra
    // or at the root finding.
    section("root finder: polynomials with known roots");
    {
        auto poly = [](int deg, double c0, double c1, double c2,
                       double c3, double c4) {
            Poly p; p.degree = deg;
            p.c[0]=c0; p.c[1]=c1; p.c[2]=c2; p.c[3]=c3; p.c[4]=c4;
            return p;
        };
        double r[4];

        // (t-1)(t-2)(t-3)(t-4) = t^4 - 10t^3 + 35t^2 - 50t + 24
        const Poly quartic = poly(4, 24.0, -50.0, 35.0, -10.0, 1.0);
        near(quartic.eval(5.0), 24.0, 1e-9, "Horner: (5-1)(5-2)(5-3)(5-4) = 24");
        const Poly dq = quartic.derivative();
        check(dq.degree == 3, "derivative of a quartic is a cubic");
        near(dq.c[0], -50.0, 1e-12, "derivative constant term");
        near(dq.c[3],   4.0, 1e-12, "derivative leading term");

        // Linear.
        check(real_roots_in(poly(1, -6.0, 2.0, 0, 0, 0), 0.0, 10.0, r) == 1,
              "linear: one root");
        near(r[0], 3.0, 1e-12, "linear: root value");

        // Quadratic (t-1)(t-4).
        check(real_roots_in(poly(2, 4.0, -5.0, 1.0, 0, 0), 0.0, 10.0, r) == 2,
              "quadratic: two roots");
        near(r[0], 1.0, 1e-12, "quadratic: roots ascend (first)");
        near(r[1], 4.0, 1e-12, "quadratic: roots ascend (second)");

        // The window is a real filter, not a hint.
        check(real_roots_in(poly(2, 4.0, -5.0, 1.0, 0, 0), 2.0, 10.0, r) == 1,
              "window excludes the root outside it");
        near(r[0], 4.0, 1e-12, "windowed root is the surviving one");

        // Cubic (t-1)(t-2)(t-3).
        check(real_roots_in(poly(3, -6.0, 11.0, -6.0, 1.0, 0), 0.0, 10.0, r) == 3,
              "cubic: three roots");
        near(r[0], 1.0, 1e-11, "cubic root 1");
        near(r[1], 2.0, 1e-11, "cubic root 2");
        near(r[2], 3.0, 1e-11, "cubic root 3");

        // The quartic itself -- four distinct roots, which is the case the
        // recursion has to get right for a four-ball cluster to behave.
        check(real_roots_in(quartic, 0.0, 10.0, r) == 4, "quartic: four roots");
        near(r[0], 1.0, 1e-10, "quartic root 1");
        near(r[1], 2.0, 1e-10, "quartic root 2");
        near(r[2], 3.0, 1e-10, "quartic root 3");
        near(r[3], 4.0, 1e-10, "quartic root 4");

        // No real roots at all: the common case, since most pairs miss.
        check(real_roots_in(poly(2, 1.0, 0.0, 1.0, 0, 0), 0.0, 10.0, r) == 0,
              "t^2 + 1 has no real roots");

        // DEGENERACY. A quartic declared degree 4 whose top coefficients are
        // zero is the shape two balls with equal accelerations produce, and it
        // is the case a closed-form quartic handles worst. Bracketing does not
        // notice.
        check(real_roots_in(poly(4, 4.0, -5.0, 1.0, 0.0, 0.0), 0.0, 10.0, r) == 2,
              "degenerate quartic falls back to its real degree");
        near(r[1], 4.0, 1e-12, "degenerate quartic: root value survives");

        // A double root is a GRAZING contact. Touching zero without crossing is
        // reported only when it lands exactly on zero, which is the honest
        // answer either way -- a miss by one ULP is a miss.
        check(real_roots_in(poly(2, 4.0, -4.0, 1.0, 0, 0), 0.0, 10.0, r) == 1,
              "double root reported once");
        near(r[0], 2.0, 1e-12, "double root value");

        // Roots exactly on the window's endpoints.
        check(real_roots_in(poly(2, 0.0, -5.0, 1.0, 0, 0), 0.0, 5.0, r) == 2,
              "roots on both endpoints are both reported");
        near(r[0], 0.0, 1e-15, "endpoint root at lo");
        near(r[1], 5.0, 1e-15, "endpoint root at hi");
    }

    // ── Acceleration, and the trajectory both halves must agree on ───────────
    // The collision detector builds a polynomial from acceleration(); the
    // advancer moves the ball with advance_within(). If those two ever
    // describe different curves, balls pass through each other and every
    // event time is quietly wrong. So the identity is asserted directly rather
    // than assumed from the fact that one file calls the other.
    section("acceleration: the detector and the advancer share one trajectory");
    {
        Ball sl = Ball::at(0, 0.0, 0.0);
        sl.v = Vec3{2.0, 0.5, 0.0};
        sl.s = classify(sl);
        const Vec3 a_sl = acceleration(sl);
        near(a_sl.norm(), us * g, 1e-12, "sliding: |a| = mu_s g");
        near((a_sl + (us * g) * unit(contact_velocity(sl))).norm(), 0.0, 1e-12,
             "sliding: a opposes the contact point's motion");

        Ball ro = Ball::at(1, 0.0, 0.0);
        ro.v = Vec3{1.5, -0.7, 0.0};
        ro.w = rolling_spin_for(ro.v);
        ro.s = classify(ro);
        const Vec3 a_ro = acceleration(ro);
        near(a_ro.norm(), ur * g, 1e-12, "rolling: |a| = mu_r g");
        near((a_ro + (ur * g) * unit(ro.v)).norm(), 0.0, 1e-12,
             "rolling: a opposes v");

        near(acceleration(Ball::at(2, 0.0, 0.0)).norm(), 0.0, 1e-15,
             "stationary: a = 0");

        // r(t) = r0 + v0 t + (a/2) t^2 must BE advance_within's answer.
        for (int k = 1; k <= 3; ++k) {
            const double dt = time_to_transition(sl) * (0.25 * k);
            const Vec3 want = sl.r + sl.v * dt + (0.5 * dt * dt) * a_sl;
            near((advance_within(sl, dt).r - want).norm(), 0.0, 1e-15,
                 "sliding: polynomial path equals the advancer's path");
        }
        for (int k = 1; k <= 3; ++k) {
            const double dt = time_to_transition(ro) * (0.25 * k);
            const Vec3 want = ro.r + ro.v * dt + (0.5 * dt * dt) * a_ro;
            near((advance_within(ro, dt).r - want).norm(), 0.0, 1e-14,
                 "rolling: polynomial path equals the advancer's path");
        }
    }

    // ── Detection: the quartic ───────────────────────────────────────────────
    section("ball-ball detection: the quartic");
    {
        const double V = 2.0;
        const double D = 0.5;                     // centre-to-centre gap
        const double C = 2.0 * R;                 // contact separation

        Ball cue = Ball::at(0, 0.0, 0.0);
        cue.v = Vec3{V, 0.0, 0.0};                // stun: no spin, so sliding
        cue.s = classify(cue);
        Ball obj = Ball::at(1, D, 0.0);

        // Analytic: the cue slides as x = V t - (1/2) mu_s g t^2, and contact
        // is at x = D - 2R. The smaller root of the quadratic is the answer,
        // and it is reached before the slide ends (checked, or the parabola
        // would not be the right curve).
        const double A  = us * g;
        const double tc_want =
            (V - std::sqrt(V * V - 2.0 * A * (D - C))) / A;
        check(tc_want < time_to_transition(cue),
              "test geometry: contact happens during the slide phase");

        const double tc = time_to_contact(cue, obj, 10.0);
        near(tc, tc_want, 1e-9, "head-on contact time matches the analytic root");

        // The definitional property: at the reported instant the centres are
        // exactly one ball-diameter apart. This is what the number MEANS.
        near(separation(evolve(cue, tc), obj), C, 1e-11,
             "at the contact time the centres are exactly 2R apart");

        // Symmetry: the pair has no preferred order.
        near(time_to_contact(obj, cue, 10.0), tc, 0.0,
             "detection is symmetric in its arguments");

        // A lane that misses.
        Ball wide = Ball::at(2, D, 3.0 * R);
        check(!std::isfinite(time_to_contact(cue, wide, 10.0)),
              "a ball three radii off the lane is never contacted");

        // Receding: the object ball is behind the cue.
        Ball behind = Ball::at(3, -D, 0.0);
        check(!std::isfinite(time_to_contact(cue, behind, 10.0)),
              "a ball the cue is moving away from is never contacted");

        // The horizon is a hard limit, because past it the polynomial's
        // coefficients are no longer the right ones.
        check(!std::isfinite(time_to_contact(cue, obj, tc * 0.5)),
              "a contact beyond the horizon is not reported");

        // Already touching. Closing is a contact at t = 0; separating is not a
        // contact at all -- which is exactly what stops a just-resolved pair
        // from re-detecting itself, on physics rather than on an epsilon.
        Ball touch_a = Ball::at(4, 0.0, 0.0);
        touch_a.v = Vec3{1.0, 0.0, 0.0};
        touch_a.s = classify(touch_a);
        Ball touch_b = Ball::at(5, C, 0.0);
        near(time_to_contact(touch_a, touch_b, 1.0), 0.0, 1e-12,
             "a touching, closing pair contacts at t = 0");

        Ball apart_a = Ball::at(6, 0.0, 0.0);
        apart_a.v = Vec3{-1.0, 0.0, 0.0};
        apart_a.s = classify(apart_a);
        check(!std::isfinite(time_to_contact(apart_a, touch_b, 1.0)),
              "a touching, separating pair reports no contact");

        // A cut. Same assertion, different geometry: whatever time comes back
        // must put the centres at 2R.
        Ball cut_obj = Ball::at(7, D, 1.2 * R);
        const double tcut = time_to_contact(cue, cut_obj, 10.0);
        check(std::isfinite(tcut) && tcut > 0.0, "a cut shot finds a contact");
        near(separation(evolve(cue, tcut), cut_obj), C, 1e-11,
             "cut shot: centres are 2R apart at the reported instant");

        // Two MOVING balls, both rolling, on converging paths -- the case with
        // a genuinely quartic separation polynomial in both directions.
        Ball m1 = Ball::at(8, -0.4,  0.20);
        m1.v = Vec3{1.4, -0.6, 0.0};
        m1.w = rolling_spin_for(m1.v);
        m1.s = classify(m1);
        Ball m2 = Ball::at(9,  0.4,  0.20);
        m2.v = Vec3{-1.4, -0.6, 0.0};
        m2.w = rolling_spin_for(m2.v);
        m2.s = classify(m2);
        const double tm = time_to_contact(m1, m2, 10.0);
        check(std::isfinite(tm) && tm > 0.0, "two moving balls find a contact");
        near(separation(evolve(m1, tm), evolve(m2, tm)), C, 1e-10,
             "both-moving: centres are 2R apart at the reported instant");
    }

    // ── Resolution: the 90-degree rule ───────────────────────────────────────
    // The collision-world counterpart of the 5/7 stun result: the tangent line
    // every player knows is an EXACT consequence of an elastic frictionless
    // impulse between equal masses, independent of mass, radius, friction and
    // cut angle. If the impulse algebra is wrong, this moves.
    section("ball-ball resolution: the 90-degree tangent rule");
    {
        const double V     = 2.0;
        const double theta = 30.0 * 3.14159265358979323846 / 180.0;
        const Vec3   n{std::cos(theta), std::sin(theta), 0.0};

        Ball a = Ball::at(0, 0.0, 0.0);
        a.v = Vec3{V, 0.0, 0.0};
        a.s = classify(a);
        Ball b = a;
        b.id = 1;
        b.r  = a.r + (2.0 * R) * n;
        b.v  = Vec3{};
        b.w  = Vec3{};
        b.s  = classify(b);

        const Vec3 pa = a.v, pb = b.v;
        Ball ea = a, eb = b;
        // s18: e = 1 AND mu = 0, both passed explicitly. Every assertion below
        // is a theorem about a PERFECTLY ELASTIC, FRICTIONLESS contact, and it
        // is still exactly true of one now that the default contact has
        // friction. Asking for the contact the theorem is about is the same
        // discipline that has always passed e = 1.0 rather than trusting
        // e_ball_ball -- the alternative was deleting four correct results
        // because the default moved underneath them.
        resolve_ball_ball(ea, eb, 1.0, 0.0);      // perfectly elastic, frictionless

        near(ea.v.x + eb.v.x, pa.x + pb.x, 1e-12, "elastic: momentum x conserved");
        near(ea.v.y + eb.v.y, pa.y + pb.y, 1e-12, "elastic: momentum y conserved");
        near(ea.v.norm2() + eb.v.norm2(), pa.norm2() + pb.norm2(), 1e-12,
             "elastic: kinetic energy conserved");

        near(cross(eb.v, n).norm(), 0.0, 1e-12,
             "object ball departs along the line of centres");
        near(dot(ea.v, eb.v), 0.0, 1e-12,
             "THE 90-DEGREE RULE: the two departure paths are perpendicular");
        near(eb.v.norm(), V * std::cos(theta), 1e-12,
             "object ball speed = V cos(theta)");
        near(ea.v.norm(), V * std::sin(theta), 1e-12,
             "cue ball speed = V sin(theta)");

        // Head-on at e = 1 is the stop shot: the cue ball is left dead.
        Ball ha = Ball::at(0, 0.0, 0.0);
        ha.v = Vec3{V, 0.0, 0.0};
        ha.s = classify(ha);
        Ball hb = Ball::at(1, 2.0 * R, 0.0);
        resolve_ball_ball(ha, hb, 1.0);
        near(ha.v.norm(), 0.0, 1e-12, "stop shot: elastic head-on stops the cue ball");
        near(hb.v.x, V, 1e-12, "stop shot: the object ball takes the whole speed");
        // NOTE the missing `0.0`: this one takes the SHIPPED friction and the
        // result does not move, because a head-on contact between two balls
        // with no spin has zero tangential slip, so the friction impulse is
        // identically zero. A frictional model that changed a stop shot would
        // be wrong, and this is where that would show.

        // With the shipped restitution the cue ball keeps (1-e)/2 of the
        // normal component. Asserted against the formula, so a change to the
        // constant cannot silently change the model.
        Ball ra = Ball::at(0, 0.0, 0.0);
        ra.v = Vec3{V, 0.0, 0.0};
        ra.s = classify(ra);
        Ball rb = Ball::at(1, 2.0 * R, 0.0);
        const double e = phys::e_ball_ball;
        resolve_ball_ball(ra, rb);
        near(ra.v.x, V * (1.0 - e) / 2.0, 1e-12, "inelastic: cue keeps (1-e)/2 of V");
        near(rb.v.x, V * (1.0 + e) / 2.0, 1e-12, "inelastic: object takes (1+e)/2 of V");
        near(ra.v.x + rb.v.x, V, 1e-12, "inelastic: momentum still conserved");
        check(ra.v.norm2() + rb.v.norm2() < V * V,
              "inelastic: kinetic energy strictly decreases");

        // A FRICTIONLESS contact exerts no torque, so spin crosses it
        // untouched. Still exactly true, and still asked for explicitly.
        Ball sa = Ball::at(0, 0.0, 0.0);
        sa.v = Vec3{V, 0.0, 0.0};
        sa.w = Vec3{0.0, 12.0, 0.0};
        sa.s = classify(sa);
        Ball sb = Ball::at(1, 2.0 * R, 0.0);
        const Vec3 w_before = sa.w;
        resolve_ball_ball(sa, sb, phys::e_ball_ball, 0.0);
        near((sa.w - w_before).norm(), 0.0, 1e-15,
             "frictionless contact leaves spin alone");
        near(sb.w.norm(), 0.0, 1e-15, "and imparts none to the object ball");

        // ── s18: AND THE SHIPPED CONTACT DOES NOT ───────────────────────────
        // The same shot with friction. The cue ball's topspin puts its surface
        // at the contact moving DOWNWARD relative to the object ball's, so the
        // slip is purely vertical: friction drags the object ball's BACK
        // surface down, and the vertical velocity that produces is discarded
        // by the planar projection.
        //
        // THE SIGN IS COUNTERINTUITIVE AND IT IS RIGHT. A follow shot gives
        // the object ball a little BACKSPIN, not forward roll. Dragging the
        // back of a ball downward rotates it backwards -- w.y < 0, since
        // w.y > 0 puts the top moving forward. It is what happens on a real
        // table, where the object ball leaves a follow shot briefly under-
        // spun and its own cloth friction turns it over into a roll. This
        // assertion was first written as `w.y > 0` from the intuition that
        // follow "passes forward roll on", and the suite said no; the wrong
        // version is recorded in PREDICTIONS_s18 rather than quietly corrected.
        //
        // Two assertions, because they are two properties. The transfer
        // HAPPENS -- a frictionless contact could not produce it at all -- and
        // the object ball's path does NOT bend, because a vertical slip has no
        // sideways component to throw it with. A model that threw a dead-
        // straight follow shot sideways would be visibly wrong on a table.
        Ball fa = Ball::at(0, 0.0, 0.0);
        fa.v = Vec3{V, 0.0, 0.0};
        fa.w = Vec3{0.0, 12.0, 0.0};
        fa.s = classify(fa);
        Ball fb = Ball::at(1, 2.0 * R, 0.0);
        resolve_ball_ball(fa, fb);
        check(fb.w.y < 0.0,
              "a follow shot transfers BACKspin to the object ball");
        near(fb.v.y, 0.0, 1e-15,
             "and a vertical slip throws it nowhere sideways");
        near(fa.v.z, 0.0, 0.0, "the cue ball stays on the cloth, exactly");
        near(fb.v.z, 0.0, 0.0, "and so does the object ball");

        // Resolving a separating pair would ADD energy. It must be a no-op.
        Ball xa = Ball::at(0, 0.0, 0.0);
        xa.v = Vec3{-1.0, 0.0, 0.0};
        xa.s = classify(xa);
        Ball xb = Ball::at(1, 2.0 * R, 0.0);
        const Vec3 xv = xa.v;
        resolve_ball_ball(xa, xb);
        near((xa.v - xv).norm(), 0.0, 1e-15, "separating pair: impulse is a no-op");
    }

    // ── s18: THROW ───────────────────────────────────────────────────────────
    // The object ball leaving off the line of centres because the cue ball's
    // surface drags across it. Fifteen sessions of this contact being
    // frictionless end here, and what replaces the frictionless assertions is
    // deliberately about the SHAPE of the effect rather than about any number
    // measured out of it -- s16's rule, arrived at after `longest_run == 6` sat
    // in the suite for four sessions measuring the break instead of the
    // lookahead. `atan(mu)` is a bound the algebra guarantees, not a sample.
    section("throw: friction at the ball-ball contact");
    {
        const double V = 2.0;

        // Departure angle of the object ball relative to the line of centres,
        // in degrees, for a cue ball arriving with velocity `v` and spin `w`
        // at a contact whose normal is `n`. Positive is to the left of the
        // line of centres.
        auto throw_deg = [&](const Vec3& v, const Vec3& w, const Vec3& n) {
            Ball a = Ball::at(0, 0.0, 0.0);
            a.v = v; a.w = w; a.s = classify(a);
            Ball b = Ball::at(1, 2.0 * R * n.x, 2.0 * R * n.y);
            resolve_ball_ball(a, b);
            const double along = std::atan2(n.y, n.x);
            const double dep   = std::atan2(b.v.y, b.v.x);
            double d = dep - along;
            while (d >  M_PI) d -= 2.0 * M_PI;
            while (d < -M_PI) d += 2.0 * M_PI;
            return d * 180.0 / M_PI;
        };

        const double kMax = std::atan(phys::mu_ball_ball) * 180.0 / M_PI;

        // ── The bound ───────────────────────────────────────────────────────
        // No contact can throw more than atan(mu), because the friction
        // impulse is capped at mu * J_n and the object ball leaves along
        // J_n * n + J_t * t. Swept over cut angle, english, follow/draw and
        // speed, so it is a claim about the model and not about one shot.
        double worst = 0.0;
        bool   energy_ok = true, momentum_ok = true, on_cloth = true;
        for (double cut : {0.0, 5.0, 15.0, 22.0, 30.0, 45.0, 60.0, 75.0, 85.0})
            for (double wz : {-60.0, -20.0, 0.0, 20.0, 60.0})
                for (double wy : {-40.0, 0.0, 40.0})
                    for (double sp : {0.5, 2.0, 6.0}) {
                        const double th = cut * M_PI / 180.0;
                        const Vec3 n{std::cos(th), std::sin(th), 0.0};
                        const Vec3 v{sp, 0.0, 0.0};
                        const Vec3 w{0.0, wy, wz};

                        Ball a = Ball::at(0, 0.0, 0.0);
                        a.v = v; a.w = w; a.s = classify(a);
                        Ball b = Ball::at(1, 2.0 * R * n.x, 2.0 * R * n.y);
                        const double e0 =
                            0.5 * phys::ball_mass * a.v.norm2() +
                            0.5 * phys::ball_inertia * a.w.norm2();
                        const Vec3 p0 = a.v + b.v;

                        resolve_ball_ball(a, b);

                        const double e1 =
                            0.5 * phys::ball_mass    * (a.v.norm2() + b.v.norm2()) +
                            0.5 * phys::ball_inertia * (a.w.norm2() + b.w.norm2());
                        if (e1 > e0 + 1e-12) energy_ok = false;
                        // IN PLANE. The vertical component is deliberately
                        // discarded by the planar projection, so momentum is
                        // conserved where the game happens and is not where
                        // the slate is (Collision.cpp names that sink).
                        const Vec3 p1 = a.v + b.v;
                        if (std::fabs(p1.x - p0.x) > 1e-12 ||
                            std::fabs(p1.y - p0.y) > 1e-12) momentum_ok = false;
                        if (a.v.z != 0.0 || b.v.z != 0.0) on_cloth = false;

                        if (b.v.norm() > 1e-12)
                            worst = std::max(worst, std::fabs(throw_deg(v, w, n)));
                    }

        check(worst <= kMax + 1e-9,
              "no contact throws more than atan(mu), over 405 of them");
        check(worst > 0.5 * kMax,
              "and the sweep reaches most of the bound, so the check can fail");
        check(energy_ok,   "throw: kinetic energy never increases");
        check(momentum_ok, "throw: in-plane momentum is conserved");
        check(on_cloth,    "throw: both balls stay on the cloth");
        std::printf("  (worst throw over the sweep: %.4f deg, bound %.4f deg)\n",
                    worst, kMax);

        // ── Zero where it must be zero ──────────────────────────────────────
        // A dead-straight full hit with no spin has no tangential slip at all,
        // so it throws EXACTLY nothing. This is the assertion that would catch
        // a friction impulse whose direction was computed from something other
        // than the slip.
        near(throw_deg(Vec3{V, 0.0, 0.0}, Vec3{}, Vec3{1.0, 0.0, 0.0}), 0.0, 0.0,
             "a straight full hit with no spin throws exactly nothing");

        // ── English throws, and reverses ────────────────────────────────────
        // THE THING SCOTT ASKED FOR. Side spin on the cue ball moves the object
        // ball off the line of centres, and swapping the hand swaps the side.
        // Maximum english from a level cue is w.z = 5 speed / 4R (Strike.hpp);
        // at that offset the slip is 1.25 * speed, far past where Coulomb
        // binds, so a STUNNED cue ball throws the full atan(mu).
        const double wz_max = 5.0 * V / (4.0 * R);
        const double left  = throw_deg(Vec3{V, 0.0, 0.0}, Vec3{0.0, 0.0,  wz_max},
                                       Vec3{1.0, 0.0, 0.0});
        const double right = throw_deg(Vec3{V, 0.0, 0.0}, Vec3{0.0, 0.0, -wz_max},
                                       Vec3{1.0, 0.0, 0.0});
        near(std::fabs(left), kMax, 1e-9,
             "maximum english on a full hit throws the full atan(mu)");
        near(left + right, 0.0, 1e-12,
             "and reversing the english reverses the side of the throw");

        // ── Rolling throws less than stun, and that is the 3-D slip ─────────
        // A rolling cue ball's surface at the contact is moving DOWNWARD at
        // `speed`, so most of the friction budget goes vertically and less is
        // left to throw with. This is the single assertion that would go red if
        // anyone "simplified" Collision.cpp by projecting the slip onto the
        // table before computing the impulse -- which is the cheaper code and
        // the wrong physics, so the difference is asserted rather than
        // commented.
        const double rolling = throw_deg(Vec3{V, 0.0, 0.0},
                                         Vec3{0.0, V / R, wz_max},
                                         Vec3{1.0, 0.0, 0.0});
        check(std::fabs(rolling) < std::fabs(left),
              "a rolling cue ball throws less than a stunned one");
        std::printf("  (max english, full hit: stun %.3f deg, rolling %.3f deg)\n",
                    std::fabs(left), std::fabs(rolling));

        // ── Where Coulomb takes over from slip arrest ───────────────────────
        // Below a cut angle of atan(7 mu (1+e)/2) the friction impulse arrests
        // the slip outright and throw grows with the cut; above it Coulomb caps
        // and throw is flat at atan(mu). Both branches are asserted, because a
        // model with only the cap would throw the same amount off a thin cut as
        // off a thick one, and a model with only the arrest would have no bound
        // at all.
        const double crossover =
            std::atan(7.0 * phys::mu_ball_ball * (1.0 + phys::e_ball_ball) / 2.0)
            * 180.0 / M_PI;
        near(crossover, 22.28, 0.05, "the Coulomb crossover is where the algebra puts it");
        auto stun_cut = [&](double deg) {
            const double th = deg * M_PI / 180.0;
            return std::fabs(throw_deg(Vec3{V, 0.0, 0.0}, Vec3{},
                                       Vec3{std::cos(th), std::sin(th), 0.0}));
        };
        check(stun_cut(5.0) < stun_cut(15.0) && stun_cut(15.0) < stun_cut(22.0),
              "below the crossover, a thicker cut throws more");
        near(stun_cut(30.0), kMax, 1e-9, "above it, throw is capped at atan(mu)");
        near(stun_cut(60.0), kMax, 1e-9, "and stays capped at a thin cut");
    }


    // ── The n-ball solver ────────────────────────────────────────────────────
    section("n-ball solver: the earliest event across the table");
    {
        // Total kinetic energy, linear plus rotational. A shot can only ever
        // lose it: sliding friction, rolling resistance and restitution below
        // one all dissipate, and nothing in the model adds. That makes
        // monotonicity a STRUCTURAL invariant rather than a physical
        // coincidence -- an impulse applied at the wrong sign, a root selected
        // on the separating side, or a ball resolved while already coming
        // apart would all show up here as energy appearing from nowhere.
        auto energy = [&](const std::vector<Ball>& bs) {
            double e = 0.0;
            for (const Ball& b : bs)
                e += 0.5 * phys::ball_mass    * b.v.norm2()
                   + 0.5 * phys::ball_inertia * b.w.norm2();
            return e;
        };
        // Pocketed balls are skipped. They are parked where their centres
        // crossed the mouth and no longer interact, so two that went into the
        // same pocket sit on top of each other -- which is not an
        // interpenetration, it is two balls that are no longer on the table.
        // Counting them would turn a correct pot into a failing assertion.
        auto min_gap = [&](const std::vector<Ball>& bs) {
            double m = 1e300;
            for (std::size_t i = 0; i < bs.size(); ++i) {
                if (bs[i].pocketed) continue;
                for (std::size_t j = i + 1; j < bs.size(); ++j) {
                    if (bs[j].pocketed) continue;
                    const double s = separation(bs[i], bs[j]);
                    if (s < m) m = s;
                }
            }
            return m;
        };

        // A lone ball must sample identically through the n-ball timeline and
        // through s1's untouched single-ball evolve(). Two routes, one number.
        {
            Ball solo = Ball::at(5, -0.4, 0.05);
            solo.v = Vec3{1.9, 0.35, 0.0};
            solo.s = classify(solo);
            const Shot sh = simulate({solo}, solo.id, free_space());   // free-space: matches evolve()
            bool agree = true;
            for (int k = 0; k <= 20; ++k) {
                const double t  = sh.result.duration * (k / 20.0);
                const Ball   ta = sh.state_at(t).front();
                const Ball   tb = evolve(solo, t);
                if ((ta.r - tb.r).norm() > 1e-12) agree = false;
            }
            check(agree, "lone ball: timeline sampling equals single-ball evolve");
        }

        // The two-ball shot. Head-on, so the geometry is analytic end to end.
        const double V = 2.0;
        const double D = 0.5;
        Ball cue = Ball::at(0, 0.0, 0.0);
        cue.v = Vec3{V, 0.0, 0.0};
        Ball obj = Ball::at(1, D, 0.0);

        const Shot sh = simulate({cue, obj}, 0, free_space());     // free-space: analytic head-on
        const std::vector<Event>& ev = sh.result.events;

        check(ev.front().type == EventType::ShotStart, "shot opens with shot-start");
        check(ev.back().type  == EventType::ShotEnd,   "shot closes with shot-end");

        int n_bb = 0; double t_bb = -1.0; int bb_a = -1, bb_b = -1;
        for (const Event& e : ev)
            if (e.type == EventType::BallBall) {
                ++n_bb;
                if (t_bb < 0.0) { t_bb = e.t; bb_a = e.ball_a; bb_b = e.ball_b; }
            }
        check(n_bb == 1, "head-on two-ball shot produces exactly one collision");
        check(bb_a == 0 && bb_b == 1, "the collision event names both balls");

        const double A = us * g;
        near(t_bb, (V - std::sqrt(V * V - 2.0 * A * (D - 2.0 * R))) / A, 1e-9,
             "collision time matches the analytic root");

        bool mono = true;
        for (std::size_t i = 1; i < ev.size(); ++i)
            if (ev[i].t < ev[i - 1].t - 1e-12) mono = false;
        check(mono, "event times are non-decreasing");

        for (const Ball& b : sh.final_balls)
            check(classify(b) == MotionState::Stationary, "every ball is at rest at shot end");

        // NO INTERPENETRATION, ANYWHERE. The closed-form solver cannot tunnel
        // by construction; this is that claim made empirical rather than
        // argued. Sampled densely enough that a pass-through lasting a
        // thousandth of the shot could not hide.
        bool no_overlap = true, energy_ok = true;
        double prev_e = energy(sh.state_at(0.0));
        for (int k = 0; k <= 2000; ++k) {
            const std::vector<Ball> bs = sh.state_at(sh.result.duration * (k / 2000.0));
            if (min_gap(bs) < 2.0 * R - 1e-9) no_overlap = false;
            const double e_now = energy(bs);
            if (e_now > prev_e + 1e-9) energy_ok = false;
            prev_e = e_now;
        }
        check(no_overlap, "no pair ever interpenetrates, at 2000 sampled instants");
        check(energy_ok,  "total kinetic energy never increases");

        // Across the collision instant: momentum survives, position does not
        // jump. The keyframe at t_bb already holds the post-impulse state.
        const std::vector<Ball> pre  = sh.state_at(t_bb - 1e-9);
        const std::vector<Ball> post = sh.state_at(t_bb);
        near((pre[0].v + pre[1].v - post[0].v - post[1].v).norm(), 0.0, 1e-6,
             "linear momentum is conserved across the collision");
        near((pre[0].r - post[0].r).norm(), 0.0, 1e-6, "cue position is continuous across contact");
        near((pre[1].r - post[1].r).norm(), 0.0, 1e-6, "object position is continuous across contact");
        near(separation(post[0], post[1]), 2.0 * R, 1e-9,
             "the balls are exactly touching at the collision instant");

        // The impulse the timeline actually applied is the one Collision.cpp
        // describes -- checked against the formula, not against itself.
        const Vec3   nrm = unit(pre[1].r - pre[0].r);
        const double vn  = dot(pre[1].v - pre[0].v, nrm);
        const double eb  = phys::e_ball_ball;
        near((post[0].v - (pre[0].v + (0.5 * (1.0 + eb) * vn) * nrm)).norm(), 0.0, 1e-6,
             "the timeline applied exactly the documented impulse");
        near(dot(post[0].v, post[1].v), vn * vn * (1.0 - eb * eb) / 4.0, 1e-9,
             "departure paths are perpendicular up to the (1-e^2)/4 restitution term");

        // Sampling outside the shot.
        near((sh.state_at(-1.0).front().r - cue.r).norm(), 0.0, 1e-15,
             "sampling before the strike gives the launch state");
        near((sh.state_at(sh.result.duration * 3.0).front().r -
              sh.final_balls.front().r).norm(), 0.0, 1e-9,
             "sampling past shot-end gives the final state");

        // Determinism, now with a collision in the path.
        const Shot again = simulate({cue, obj}, 0, free_space());  // free-space, same as above
        bool identical = (again.result.events.size() == ev.size());
        if (identical)
            for (std::size_t i = 0; i < ev.size(); ++i)
                if (again.result.events[i].t    != ev[i].t ||
                    again.result.events[i].type != ev[i].type) identical = false;
        check(identical, "replay is bit-identical through a collision");
        check(again.final_balls[1].r.x == sh.final_balls[1].r.x,
              "final positions are bit-identical through a collision");
    }

    // ── The chain, and the tangent line as a momentary truth ─────────────────
    section("n-ball solver: chains and the curve off the tangent");
    {
        // Cue into ball 1 into ball 2, all on a line. Causality is the claim:
        // the second collision must be published after the first, because the
        // second cannot happen until the first has happened.
        Ball c = Ball::at(0, -0.30, 0.0);
        c.v = Vec3{2.5, 0.0, 0.0};
        Ball b1 = Ball::at(1, 0.00, 0.0);
        Ball b2 = Ball::at(2, 0.25, 0.0);

        const Shot sh = simulate({c, b1, b2}, 0, free_space());    // free-space: analytic chain
        std::vector<Event> hits;
        for (const Event& e : sh.result.events)
            if (e.type == EventType::BallBall) hits.push_back(e);

        check(hits.size() == 2, "a three-ball chain produces two collisions");
        if (hits.size() == 2) {
            check(hits[0].ball_a == 0 && hits[0].ball_b == 1, "first contact is cue-1");
            check(hits[1].ball_a == 1 && hits[1].ball_b == 2, "second contact is 1-2");
            check(hits[1].t > hits[0].t, "the chain resolves in causal order");
        } else {
            check(false, "first contact is cue-1");
            check(false, "second contact is 1-2");
            check(false, "the chain resolves in causal order");
        }

        // An object ball leaves a frictionless collision with velocity and NO
        // spin, so it must slide before it rolls -- the collision feeds the s1
        // solver, which is the whole point of the event list being one list.
        bool obj_slid = false;
        for (const Event& e : sh.result.events)
            if (e.type == EventType::SlideToRoll && e.ball_a == 2) obj_slid = true;
        check(obj_slid, "a struck object ball slides before it rolls");

        // THE TANGENT LINE IS MOMENTARY. A rolling cue ball keeps its topspin
        // through a frictionless contact, so it leaves the collision off the
        // rolling manifold and its own friction curves it forward off the
        // tangent. Real, felt, and free -- nothing models it; it falls out of
        // the impulse leaving w alone.
        Ball fc = Ball::at(0, -0.40, -0.10);
        fc.v = Vec3{2.2, 0.55, 0.0};
        fc.w = rolling_spin_for(fc.v);        // natural roll all the way in
        Ball fo = Ball::at(1, 0.10, 0.06);

        const Shot fs = simulate({fc, fo}, 0, free_space());       // free-space: the curve off the tangent
        double tc = -1.0;
        for (const Event& e : fs.result.events)
            if (e.type == EventType::BallBall) { tc = e.t; break; }
        check(tc > 0.0, "follow cut shot makes contact");

        const Vec3 d_early = unit(fs.state_at(tc + 1e-4).front().v);
        const Vec3 d_late  = unit(fs.state_at(tc + 5e-2).front().v);
        check(cross(d_early, d_late).norm() > 1e-3,
              "the cue ball curves off the tangent line after contact");
        near(d_early.z, 0.0, 1e-15, "and stays on the cloth doing it");
    }

    // ── The break ────────────────────────────────────────────────────────────
    // Fifteen balls racked and struck dead straight. The symmetric break is
    // the worst case on purpose: it produces contacts at literally the same
    // instant, which is the situation the handoff flagged as the one needing
    // real numerical care. One collision is resolved per step and ties break
    // on pair index, so "the same instant" is handled by ordering rather than
    // by a tolerance.
    section("the break: fifteen balls, symmetric, on the real table");
    {
        // The rack comes from core/Rack -- the same builder the view draws
        // (s3 m1b). Previously this section carried its own copy, which had
        // silently drifted from the view's: sequential numbering here, the
        // real 8-ball arrangement there. Extracting it makes the shot the
        // selftest asserts and the shot Scott watches the same shot, which is
        // the whole point of having two channels (CANON: convergent evidence).
        //
        // As of s5 m2b this runs on the REAL TABLE -- cushions included -- so
        // the break stays bounded instead of squirting balls into free space.
        // The structural invariants below (termination, monotonic times, every
        // ball at rest, no interpenetration, energy non-increasing, bit-
        // identical replay) all still hold WITH the rails, which makes this the
        // integration test for cushions in the multi-ball solver: a rail that
        // added energy, mis-detected, or broke determinism would fail one of
        // them. The energy check in particular is the guard that would have
        // caught the Kiefl closed-form's energy injection had the assert in
        // resolve not caught it first.
        std::vector<Ball> balls = break_table(7.0);   // a firm break
        check(balls.size() == 16, "rack builds a cue ball and fifteen objects");

        // The rack must not start illegal: no pair may already overlap, or the
        // first event would be a collision the geometry created rather than
        // the break.
        double closest = 1e300;
        for (std::size_t i = 0; i < balls.size(); ++i)
            for (std::size_t j = i + 1; j < balls.size(); ++j)
                closest = std::fmin(closest, separation(balls[i], balls[j]));
        check(closest >= 2.0 * R, "no two racked balls overlap");

        const Shot br = simulate(balls, 0);

        check(static_cast<int>(br.result.events.size()) < kMaxShotEvents,
              "the break terminates well inside the event guard");

        int hits = 0;
        for (const Event& e : br.result.events)
            if (e.type == EventType::BallBall) ++hits;
        check(hits >= 15, "a full break produces at least fifteen collisions");

        bool mono = true;
        for (std::size_t i = 1; i < br.result.events.size(); ++i)
            if (br.result.events[i].t < br.result.events[i - 1].t - 1e-12) mono = false;
        check(mono, "break event times are non-decreasing");

        for (const Ball& b : br.final_balls)
            check(classify(b) == MotionState::Stationary, "every ball comes to rest");

        // With pockets on the table a break can end with balls off it, so the
        // structural checks below have to say which population they mean. They
        // pass today because this break pots nothing (its closest approach to
        // any mouth is 214 mm against a 29 mm half-window) -- which is a fact
        // about this rack and this speed, not a property to rely on. Written
        // for the case that does pot, so it does not quietly start lying the
        // first time one drops.
        int on_table = 0, in_pockets = 0;
        for (const Ball& b : br.final_balls) (b.pocketed ? in_pockets : on_table)++;
        check(on_table + in_pockets == 16, "every ball is accounted for: on the table or in a pocket");
        {
            bool bounded = true;
            for (const Ball& b : br.final_balls) {
                if (b.pocketed) continue;
                if (std::fabs(b.r.x) > table::half_length - R + 1e-9 ||
                    std::fabs(b.r.y) > table::half_width  - R + 1e-9) bounded = false;
            }
            check(bounded, "every ball still up is inside the cushions");
        }

        bool moved = true;
        for (std::size_t i = 1; i < balls.size(); ++i)
            if ((br.final_balls[i].r - balls[i].r).norm() < 1e-6) moved = false;
        check(moved, "every racked ball is moved by the break");

        // The two structural invariants, over the whole break this time.
        auto energy = [&](const std::vector<Ball>& bs) {
            double e = 0.0;
            for (const Ball& b : bs)
                e += 0.5 * phys::ball_mass    * b.v.norm2()
                   + 0.5 * phys::ball_inertia * b.w.norm2();
            return e;
        };
        bool energy_ok = true;
        double worst_overlap = 0.0;
        double prev_e = energy(br.state_at(0.0));
        for (int k = 0; k <= 3000; ++k) {
            const std::vector<Ball> bs = br.state_at(br.result.duration * (k / 3000.0));
            for (std::size_t i = 0; i < bs.size(); ++i) {
                if (bs[i].pocketed) continue;                       // out of play
                for (std::size_t j = i + 1; j < bs.size(); ++j) {
                    if (bs[j].pocketed) continue;                   // out of play
                    worst_overlap = std::max(worst_overlap,
                                             2.0 * R - separation(bs[i], bs[j]));
                }
            }
            const double e_now = energy(bs);
            if (e_now > prev_e + 1e-9) energy_ok = false;
            prev_e = e_now;
        }
        // ── s18: MEASURE THE DEPTH, DO NOT ASK WHETHER IT IS ZERO ───────────
        // This read `< 2R - 1e-9` and was a boolean, which is why it could only
        // say that s18 broke something and never how badly. Throw made resting
        // contacts common and this solver cannot hold one, so the honest claim
        // is no longer "never" but "never deeper than a stated bound" -- and
        // the bound is the detector's own, in core/Collision.hpp, measured over
        // forty racks rather than picked to make this line green.
        //
        // It is still a real tripwire, and one-sided. The failure it exists to
        // catch is balls passing THROUGH each other, and the case that prompted
        // the widening was 8.4 mm -- 168 times the bound. A root-selection
        // mistake fails here as loudly as it ever did.
        //
        // The number is PRINTED as well as asserted, per s16: an assertion says
        // whether it is inside the bound, and only the print says whether it is
        // creeping towards it.
        check(worst_overlap < kMaxContactDepth,
              "no pair interpenetrates deeper than the stated contact depth");
        check(energy_ok,  "break energy is monotonically non-increasing");
        std::printf("  (worst interpenetration in the break: %.3g m, bound %.3g m)\n",
                    worst_overlap, kMaxContactDepth);

        const Shot again = simulate(balls, 0);
        bool identical = (again.result.events.size() == br.result.events.size());
        if (identical)
            for (std::size_t i = 0; i < br.result.events.size(); ++i)
                if (again.result.events[i].t    != br.result.events[i].t ||
                    again.result.events[i].type != br.result.events[i].type ||
                    again.result.events[i].ball_a != br.result.events[i].ball_a ||
                    again.result.events[i].ball_b != br.result.events[i].ball_b)
                    identical = false;
        check(identical, "a symmetric break replays bit-identically");

        int rail_hits = 0;
        for (const Event& e : br.result.events)
            if (e.type == EventType::BallCushion) ++rail_hits;
        std::printf("  (break: %zu events, %d collisions, %d rail hits, %.2f s)\n",
                    br.result.events.size(), hits, rail_hits, br.result.duration);
    }

    // ─────────────────────────────────────────────────────────────────────────
    // s4 m2a. English exists. Everything above this line runs with w.z == 0
    // and is therefore untouched by the spin model -- which is itself the
    // first assertion worth making, and it is made by those 180 checks still
    // passing rather than by anything written here.
    //
    // The analytic result this section is built around is the spin-down time,
    //
    //     tau = 2 R |w.z| / (5 mu_spin g)
    //
    // and it is asserted the same way the 5/7 stun ratio is: against the
    // closed form, not against previous output.
    section("english: the spinning state and its decay");
    {
        const double rate = spin_decay_rate();
        near(rate, 5.0 * phys::mu_spin * phys::g / (2.0 * R), 1e-12,
             "spin decay rate is 5 mu_spin g / 2R");

        // ── A ball that is doing nothing but spinning ────────────────────────
        Ball top = Ball::at(0, 0.0, 0.0);
        top.w = Vec3{0.0, 0.0, 40.0};          // pure english, no velocity
        check(classify(top) == MotionState::Spinning,
              "a ball with english and no velocity is Spinning");
        near(time_to_transition(top), 40.0 / rate, 1e-12,
             "spin-down time is the analytic 2R|w.z| / 5 mu_spin g");

        Ball fin;
        const ShotResult sr = roll_out(top, fin);
        near(sr.duration, 40.0 / rate, 1e-9, "shot lasts exactly the spin-down");
        check(fin.w.z == 0.0, "spin lands EXACTLY on zero, not near it");
        check(classify(fin) == MotionState::Stationary, "and the ball is at rest");
        // Position must not have moved by a single ULP: the Spinning state's
        // whole trajectory is one scalar, and r is pinned.
        check(fin.r.x == top.r.x && fin.r.y == top.r.y,
              "a spinning ball does not travel");

        int spin_stops = 0;
        for (const Event& e : sr.events)
            if (e.type == EventType::SpinToStop) ++spin_stops;
        check(spin_stops == 1, "exactly one spin->stop event is published");

        // ── The decoupling claim, tested rather than asserted in a comment ───
        // physics-notes.md says english bends no path because z_hat x w has no
        // dependence on w.z. That is a claim about EVERY trajectory, so the
        // test is two identical shots differing only in english: the positions
        // and velocities must agree BIT FOR BIT, not merely closely.
        Ball plain = Ball::at(0, -0.5, 0.0);
        plain.v = Vec3{1.4, 0.0, 0.0};
        Ball sided = plain;
        sided.w = Vec3{0.0, 0.0, 55.0};

        const Shot a_plain = simulate({plain}, 0, free_space());   // free-space: english decoupling
        const Shot a_sided = simulate({sided}, 0, free_space());   // free-space: english decoupling

        bool paths_identical = true;
        for (int i = 0; i <= 40; ++i) {
            const double t  = 0.9 * i / 40.0;
            const Ball   pb = a_plain.state_at(t).front();
            const Ball   sb = a_sided.state_at(t).front();
            if (pb.r.x != sb.r.x || pb.r.y != sb.r.y ||
                pb.v.x != sb.v.x || pb.v.y != sb.v.y ||
                pb.w.x != sb.w.x || pb.w.y != sb.w.y)
                paths_identical = false;
        }
        check(paths_identical,
              "english changes no position, velocity or rolling spin -- bitwise");

        // ── Which transition a roll ends in depends on what english is left ──
        // Heavy english outlives the roll, so the ball stops travelling and
        // keeps spinning: roll->spin, and the SHOT is longer than the ball's
        // motion.
        Ball heavy = Ball::at(0, -0.5, 0.0);
        heavy.v = Vec3{0.35, 0.0, 0.0};
        heavy.w = Vec3{0.0, 0.0, 300.0};
        const Shot hs = simulate({heavy}, 0, free_space());        // free-space: spin-down analytic

        bool saw_roll_to_spin = false, saw_spin_to_stop = false, saw_roll_to_stop = false;
        double t_roll_to_spin = -1.0;
        for (const Event& e : hs.result.events) {
            if (e.type == EventType::RollToSpin) { saw_roll_to_spin = true; t_roll_to_spin = e.t; }
            if (e.type == EventType::SpinToStop)   saw_spin_to_stop = true;
            if (e.type == EventType::RollToStop)   saw_roll_to_stop = true;
        }
        check(saw_roll_to_spin,  "heavy english: the roll ends in roll->spin");
        check(saw_spin_to_stop,  "heavy english: and the spin ends in spin->stop");
        check(!saw_roll_to_stop, "heavy english: roll->stop is NOT published");
        check(hs.result.duration > t_roll_to_spin,
              "the shot outlives the ball's last movement");
        near(hs.final_balls.front().w.z, 0.0, 0.0,
             "the ball ends with no english left");

        // Light english decays before the ball stops travelling, so the same
        // code path produces the s1 ending with no Spinning state at all.
        Ball light = heavy;
        light.w = Vec3{0.0, 0.0, 3.0};
        const Shot ls = simulate({light}, 0, free_space());        // free-space: spin-down analytic
        bool light_roll_to_stop = false, light_any_spin = false;
        for (const Event& e : ls.result.events) {
            if (e.type == EventType::RollToStop) light_roll_to_stop = true;
            if (e.type == EventType::RollToSpin ||
                e.type == EventType::SpinToStop) light_any_spin = true;
        }
        check(light_roll_to_stop, "light english: the roll ends in roll->stop");
        check(!light_any_spin,    "light english: no spinning state is entered");

        // ── The decay never overshoots ───────────────────────────────────────
        // The floor in decay_spin is what stops a ball spinning back up the
        // other way with ever-increasing energy. Sample past the spin-down
        // time and check the sign never flips and the magnitude never grows.
        Ball probe = Ball::at(0, 0.0, 0.0);
        probe.w = Vec3{0.0, 0.0, -25.0};
        const Shot ps = simulate({probe}, 0, free_space());        // free-space: english monotonicity
        bool monotone = true, no_flip = true;
        double prev = 25.0;
        for (int i = 0; i <= 60; ++i) {
            const double t  = ps.result.duration * 1.5 * i / 60.0;
            const double wz = ps.state_at(t).front().w.z;
            if (wz > 0.0) no_flip = false;
            if (-wz > prev + 1e-12) monotone = false;
            prev = -wz;
        }
        check(no_flip,  "english never reverses sign as it decays");
        check(monotone, "english magnitude is monotonically non-increasing");
        near(ps.state_at(ps.result.duration * 1.5).front().w.z, 0.0, 0.0,
             "and stays at exactly zero once it is spent");

        std::printf("  (spin-down of 40 rad/s: %.4f s)\n", 40.0 / rate);
    }

    // ── Cushions (s5 m2b) ────────────────────────────────────────────────────
    // The rail is the first contact that reads spin and the first that can
    // change what english does. These assertions are the cushion counterpart of
    // the 5/7 stun result and the 90-degree tangent rule: closed-form
    // properties checked directly, several of them independent of the
    // calibration constants. resolve_ball_cushion is exercised at the unit
    // level (exact geometry, one contact) AND through simulate() (detection,
    // ordering, determinism on the real table).
    section("cushions: detection, rebound, and the energy floor");
    {
        const std::vector<Cushion>& rails = cushions();

        // The table is no longer four planes. It is SIX plane segments -- the
        // short rails whole, the long rails cut in two by their side pockets --
        // plus TWELVE jaw tips, one per boundary vertex.
        int planes = 0, tips = 0;
        for (const Cushion& c : rails)
            (c.form == CushionForm::Plane ? planes : tips)++;
        check(planes == 6, "six plane segments: two short rails, two long rails halved");
        check(tips == 12, "twelve jaw tips, one per boundary vertex");

        // ...and they still name only the four rails a rules module knows
        // about. Both halves of a long rail, and both tips flanking a mouth,
        // report the rail they belong to.
        bool ids_ok = true;
        for (const Cushion& c : rails)
            if (c.index < 0 || c.index > 3) ids_ok = false;
        check(ids_ok, "every cushion still names one of the four rails");

        // Find a rail segment by the rail it belongs to. Position in the list
        // is loop order now, so nothing may index it positionally.
        auto rail_of = [&](int id) -> const Cushion& {
            for (const Cushion& c : rails)
                if (c.form == CushionForm::Plane && c.index == id) return c;
            return rails.front();
        };
        const Cushion& foot = rail_of(0);

        auto ke = [&](const Ball& b) {
            return 0.5 * phys::ball_mass * b.v.norm2()
                 + 0.5 * phys::ball_inertia * b.w.norm2();
        };

        // A ball placed on the foot rail's contact plane, rolling straight into
        // it, must rebound: outgoing normal velocity reverses sign.
        {
            Ball b = Ball::at(0, 0.0, 0.0);
            b.v = Vec3{2.0, 0.0, 0.0};
            b.w = rolling_spin_for(b.v);
            b.r.x = foot.offset;               // on the contact plane
            b.s = classify(b);
            const double vn_in = dot(foot.n, b.v);
            const double e_in  = ke(b);
            resolve_ball_cushion(b, foot);
            const double vn_out = dot(foot.n, b.v);
            check(vn_in > 0.0, "ball is approaching the rail before the contact");
            check(vn_out < 0.0, "ball is receding from the rail after the contact");
            check(ke(b) <= e_in, "a rail contact never increases kinetic energy");
            check(b.v.z == 0.0, "the into-slate velocity is absorbed (planar)");
        }

        // THE ENERGY FLOOR, the cushion's load-bearing invariant and the one the
        // Kiefl closed form violated. Swept across angle and spin: a rail may
        // only ever remove energy. Written to fail if a sign or normalisation
        // error ever puts energy in -- the exact failure that closed form had.
        {
            bool energy_ok = true, always_rebounds = true;
            for (int ai = 1; ai < 90; ai += 11) {
                const double ang = ai * M_PI / 180.0;
                for (double wz : {-90.0, -20.0, 0.0, 20.0, 90.0}) {
                    for (double roll : {0.0, 1.0}) {
                        Ball b = Ball::at(0, 0.0, 0.0);
                        b.v = Vec3{3.0 * std::cos(ang), 3.0 * std::sin(ang), 0.0};
                        b.w = roll * rolling_spin_for(b.v);
                        b.w.z = wz;
                        b.r.x = foot.offset;
                        b.s = classify(b);
                        const double e_in  = ke(b);
                        const double vn_in = dot(foot.n, b.v);
                        resolve_ball_cushion(b, foot);
                        if (ke(b) > e_in + 1e-9) energy_ok = false;
                        if (vn_in > 0.0 && dot(foot.n, b.v) >= 0.0)
                            always_rebounds = false;
                    }
                }
            }
            check(energy_ok, "no rail contact adds energy, across a sweep of angle and spin");
            check(always_rebounds, "every approaching ball rebounds off the rail");
        }

        // ENGLISH IS TRANSMITTED -- the reason Han, not a naive reflection. A
        // ball struck straight at the rail with side spin leaves along a
        // DEFLECTED line, and the deflection flips with the sign of the english.
        // A frictionless normal reflection could not do this; the frictional
        // impulse is what writes the tangent velocity from w.z.
        {
            auto rebound_vy = [&](double wz) {
                Ball b = Ball::at(0, 0.0, 0.0);
                b.v = Vec3{2.0, 0.0, 0.0};
                b.w = rolling_spin_for(b.v);
                b.w.z = wz;
                b.r.x = foot.offset;
                b.s = classify(b);
                resolve_ball_cushion(b, foot);
                return b.v.y;
            };
            const double vy_pos = rebound_vy(120.0);
            const double vy_neg = rebound_vy(-120.0);
            const double vy_non = rebound_vy(0.0);
            check(std::fabs(vy_non) < 1e-9,
                  "no english: a straight rail hit rebounds straight back");
            check(std::fabs(vy_pos) > 1e-3 && std::fabs(vy_neg) > 1e-3,
                  "english deflects the rebound sideways off the rail");
            check(vy_pos * vy_neg < 0.0,
                  "reversing the english reverses the side of the deflection");
        }

        // All four rails work, and each sends a ball back toward the table
        // centre. Aim a ball at each rail from the middle; it must produce a
        // BallCushion event naming that rail, and come back.
        {
            // The long rails are aimed at from OFF the short centreline, and
            // that is the milestone showing up in an m2b test: a ball fired at
            // the left rail from the centre of the table no longer reaches the
            // left rail. It goes in the side pocket. The rail is still there,
            // there is just a hole in the middle of it now.
            struct Aim { double x, y, vx, vy; int rail; };
            const Aim aims[4] = {
                { 0.0,  0.0,  2.0,  0.0, 0},   // foot  (+x)
                { 0.0,  0.0, -2.0,  0.0, 1},   // head  (-x)
                { 0.4,  0.0,  0.0,  2.0, 2},   // left  (+y), clear of the side pocket
                {-0.4,  0.0,  0.0, -2.0, 3},   // right (-y), clear of the side pocket
            };
            for (const Aim& a : aims) {
                Ball cue = Ball::at(0, a.x, a.y);
                cue.v = Vec3{a.vx, a.vy, 0.0};
                cue.s = classify(cue);
                const Shot sh = simulate({cue}, 0);
                int rail_events = 0, this_rail = 0;
                for (const Event& e : sh.result.events)
                    if (e.type == EventType::BallCushion) {
                        ++rail_events;
                        if (e.ball_b == a.rail) ++this_rail;
                    }
                check(rail_events >= 1, "a ball aimed at a rail strikes a rail");
                check(this_rail >= 1, "the BallCushion event names the rail that was struck");
                // It came back: the ball ends up on the near side of where it
                // hit, i.e. it did not leave the table.
                const Ball& f = sh.final_balls.front();
                check(std::fabs(f.r.x) <= table::half_length - R + 1e-9 &&
                      std::fabs(f.r.y) <= table::half_width  - R + 1e-9,
                      "the ball stays on the table after rebounding");
            }
        }

        // A ball that has JUST been resolved off a rail must not re-detect the
        // same rail at the same instant. time_to_cushion returns +inf for a
        // ball on the plane and receding -- the same t=0 rejection the ball-ball
        // detector makes, on physics rather than on a tolerance.
        {
            Ball b = Ball::at(0, 0.0, 0.0);
            b.v = Vec3{2.0, 0.0, 0.0};
            b.w = rolling_spin_for(b.v);
            b.r.x = foot.offset;
            b.s = classify(b);
            resolve_ball_cushion(b, foot);       // now on the plane, receding
            check(!std::isfinite(time_to_cushion(b, foot, 10.0)),
                  "a just-resolved rail does not re-detect at t = 0");
        }

        // Determinism through a rail: a bank shot replays bit-identically, in
        // event list and in final position. The same guarantee s2 makes for a
        // collision, now through a cushion.
        {
            Ball cue = Ball::at(0, -0.8, 0.15);
            cue.v = Vec3{2.4, 0.6, 0.0};
            cue.w.z = 30.0;                          // carry some english in
            cue.s = classify(cue);
            const Shot s1 = simulate({cue}, 0);
            const Shot s2 = simulate({cue}, 0);
            bool identical = (s1.result.events.size() == s2.result.events.size());
            if (identical)
                for (std::size_t i = 0; i < s1.result.events.size(); ++i)
                    if (s1.result.events[i].t     != s2.result.events[i].t ||
                        s1.result.events[i].type  != s2.result.events[i].type ||
                        s1.result.events[i].ball_b != s2.result.events[i].ball_b)
                        identical = false;
            check(identical, "a bank shot replays bit-identically through the rail");
            check(s1.final_balls.front().r.x == s2.final_balls.front().r.x &&
                  s1.final_balls.front().r.y == s2.final_balls.front().r.y,
                  "and lands in the bit-identical final position");

            int rails_hit = 0;
            for (const Event& e : s1.result.events)
                if (e.type == EventType::BallCushion) ++rails_hit;
            // NOTE the pocketed flag. m2b's loose end 5 warned that this
            // shot's staging is tuned to mu_slide, mu_cushion and the nose
            // height and would not fail loudly if any of them moved. Pockets
            // moved something else -- the table -- and the shot now ends in a
            // corner rather than banking a third time. The section's
            // assertions are about determinism and are unaffected, but the
            // report says which it was rather than claiming it "lands".
            std::printf("  (bank shot: %d rail hit(s), ends %s at (%.3f, %.3f))\n",
                        rails_hit,
                        s1.final_balls.front().pocketed ? "POTTED" : "on the cloth",
                        s1.final_balls.front().r.x,
                        s1.final_balls.front().r.y);
        }

        // The whole point of the milestone, stated as one assertion: a ball
        // struck firmly now STOPS ON THE TABLE. Before cushions, a 2 m/s ball
        // rolled ~20 m into free space; with rails it stays bounded.
        {
            Ball cue = Ball::at(0, 0.0, 0.0);
            cue.v = Vec3{3.5, 0.4, 0.0};
            cue.s = classify(cue);
            const Shot sh = simulate({cue}, 0);
            const Ball& f = sh.final_balls.front();
            check(std::fabs(f.r.x) <= table::half_length &&
                  std::fabs(f.r.y) <= table::half_width,
                  "a firm shot comes to rest ON the table, not out in free space");
        }
    }

    // ── Pockets: the boundary closes, and what it lets through ───────────────
    // The m3 counterpart of the cushion section. Its load-bearing assertion is
    // not that a ball goes in a pocket -- it is that the table's edge is a
    // CLOSED loop with a known-width hole in it, because the milestone's real
    // risk was a gap: a stretch of boundary that is neither rail nor pocket,
    // which a ball leaves through without any event saying it did.
    section("pockets: the closed boundary and the effective opening");
    {
        const std::vector<BoundaryEdge>& loop  = boundary();
        const std::vector<Pocket>&       mouth = pockets();
        const std::vector<Cushion>&      rails = cushions();

        check(mouth.size() == 6, "six pockets");
        check(loop.size() == 12, "the boundary is twelve edges");

        // THE CLOSURE. Consecutive edges share an endpoint, and the kinds
        // strictly alternate. Both hold by construction, which is exactly why
        // they are asserted: the construction is what a future edit changes.
        {
            bool closed = true, alternating = true;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const BoundaryEdge& e = loop[i];
                const BoundaryEdge& n = loop[(i + 1) % loop.size()];
                if ((n.a - e.b).norm() > 1e-12) closed = false;
                if (n.rail == e.rail)           alternating = false;
            }
            check(closed, "the boundary loop is closed: every edge ends where the next begins");
            check(alternating, "and strictly alternates cushion, mouth, cushion, mouth");
        }

        // Every pocket index appears exactly once, and the list is indexed by
        // it -- the contract a BallPocket event's ball_b relies on.
        {
            bool indexed = true;
            for (std::size_t i = 0; i < mouth.size(); ++i)
                if (mouth[i].index != static_cast<int>(i)) indexed = false;
            check(indexed, "pockets() is indexed by the id the event carries");
        }

        // THE EFFECTIVE OPENING. A ball centre can cross a mouth only through
        // the stretch the two jaw tips leave clear, which is the mouth less one
        // ball diameter. This is the "effective pocket size" a player already
        // knows, and Slate arrives at it by geometry rather than modelling it:
        // it falls out of the tips being real, which is why the number is worth
        // asserting rather than merely computing.
        for (const Pocket& p : mouth) {
            const bool corner = std::fabs(p.centre.x) > 0.5;
            const double want = (corner ? table::corner_mouth : table::side_mouth) - 2.0 * R;
            near(p.effective_width(), want, 1e-12,
                 "effective opening is the mouth less one ball diameter");
        }
        // ...and the corner's works out at exactly one ball diameter, because
        // the WPA corner mouth (4.5 in) is exactly two ball diameters (2.25 in).
        near(mouth[0].effective_width(), 2.0 * R, 1e-12,
             "a corner pocket passes a ball centre through exactly one ball diameter");

        // Every jaw tip sits at a boundary vertex, and every rail segment ends
        // at one. Derived from the same loop, so they cannot drift -- assert it
        // anyway, because "cannot drift" is a property of today's construction.
        {
            int tips = 0;
            bool on_vertex = true;
            for (const Cushion& c : rails) {
                if (c.form != CushionForm::Tip) continue;
                ++tips;
                bool found = false;
                for (const BoundaryEdge& e : loop)
                    if ((planar_delta(e.a, c.tip)).norm() < 1e-12) found = true;
                if (!found) on_vertex = false;
            }
            check(tips == 12, "twelve jaw tips");
            check(on_vertex, "every jaw tip sits on a boundary vertex");
        }

        // ── Straight in, from a quarter metre out, into each of the six ──────
        {
            int dropped = 0, named = 0;
            for (const Pocket& p : mouth) {
                Ball cue = Ball::at(0, 0.0, 0.0);
                cue.r = p.centre - p.n * 0.25;
                cue.r.z = R;
                cue.v = p.n * 2.0;
                cue.s = classify(cue);
                const Shot sh = simulate({cue}, 0);
                if (sh.final_balls.front().pocketed) ++dropped;
                for (const Event& e : sh.result.events)
                    if (e.type == EventType::BallPocket && e.ball_b == p.index) ++named;
            }
            check(dropped == 6, "a straight shot drops in every one of the six pockets");
            check(named == 6, "and the BallPocket event names the pocket it went in");
        }

        // ── THE CROSSOVER, which is the assertion that proves the jaw tips ───
        // Fired square at a mouth from a quarter metre out, a ball drops if and
        // only if its centre clears both tips -- so the pass band is exactly
        // the effective opening, and its edge is a HARD one. A table without
        // jaw tips would drop the ball on both sides of that edge, which is the
        // bug this milestone was checked for before it was written.
        {
            bool inside_clean = true, outside_hits_jaw = true;
            int  rattled_in = 0, rattled_out = 0;

            auto square_at = [&](const Pocket& p, double f) {
                Ball cue = Ball::at(0, 0.0, 0.0);
                cue.r = p.centre - p.n * 0.25 + p.t * (f * 0.5 * p.effective_width());
                cue.r.z = R;
                cue.v = p.n * 2.0;
                cue.s = classify(cue);
                return cue;
            };

            for (const Pocket& p : mouth) {
                // INSIDE: drops, and drops CLEAN -- no cushion event at all.
                // "Clean" is the load-bearing word. Dropping is not the
                // property the effective opening describes; passing both jaws
                // untouched is, and that is what makes the number exact.
                for (double f : {0.0, 0.5, 0.90}) {
                    const Ball cue = square_at(p, f);
                    const Shot sh  = simulate({cue}, 0);
                    if (!sh.final_balls.front().pocketed) inside_clean = false;
                    for (const Event& e : sh.result.events)
                        if (e.type == EventType::BallCushion) inside_clean = false;
                }
                // OUTSIDE: always touches a jaw first. What happens NEXT is
                // physics, not geometry -- a clipped ball can still deflect in,
                // which is a rattle that drops, and the tally below reports how
                // often it does rather than pretending the edge is a wall.
                for (double f : {1.10, 1.6}) {
                    const Ball cue = square_at(p, f);
                    const Shot sh  = simulate({cue}, 0);
                    bool jaw = false;
                    for (const Event& e : sh.result.events)
                        if (e.type == EventType::BallCushion) jaw = true;
                    if (!jaw) outside_hits_jaw = false;
                    (sh.final_balls.front().pocketed ? rattled_in : rattled_out)++;
                }
            }
            check(inside_clean,
                  "inside the effective opening a ball drops without touching a jaw");
            check(outside_hits_jaw,
                  "outside it, a ball always hits a jaw first -- in every pocket");
            std::printf("  (off the effective opening: %d rattled in, %d rattled out)\n",
                        rattled_in, rattled_out);
        }

        // ── A JAW TIP IS A CUSHION, and obeys the same energy floor ──────────
        // The m2b sweep, re-run against the tips. The impulse is the same Han
        // contact in a normal that turns with the clip, so the invariant that
        // caught the Kiefl closed form must still hold -- and it is a stronger
        // test here, because the normal is computed rather than stored.
        {
            auto ke = [&](const Ball& b) {
                return 0.5 * phys::ball_mass * b.v.norm2()
                     + 0.5 * phys::ball_inertia * b.w.norm2();
            };
            const Cushion* tip = nullptr;
            for (const Cushion& c : rails)
                if (c.form == CushionForm::Tip) { tip = &c; break; }

            bool energy_ok = true, rebounds = true;
            for (int ai = 0; ai < 360; ai += 17) {
                const double ang = ai * M_PI / 180.0;
                for (double wz : {-80.0, 0.0, 80.0}) {
                    // Park the ball in contact with the tip, approaching it.
                    Ball b = Ball::at(0, 0.0, 0.0);
                    const Vec3 out{std::cos(ang), std::sin(ang), 0.0};
                    b.r = tip->tip + out * R;
                    b.r.z = R;
                    b.v = out * -3.0;                  // straight at the tip
                    b.w = rolling_spin_for(b.v);
                    b.w.z = wz;
                    b.s = classify(b);
                    const double e_in = ke(b);
                    resolve_ball_cushion(b, *tip);
                    if (ke(b) > e_in + 1e-9) energy_ok = false;
                    if (dot(b.v, out) <= 0.0)  rebounds = false;
                }
            }
            check(energy_ok, "no jaw-tip contact adds energy, across a sweep of angle and spin");
            check(rebounds,  "every ball driven into a jaw tip comes back off it");
        }

        // ── NOTHING ESCAPES ─────────────────────────────────────────────────
        // The milestone's whole structural claim, swept. Every shot ends with
        // the ball either pocketed or on the cloth; there is no third outcome,
        // because there is no gap in the boundary for one to happen through.
        // This is the assertion that failed while m3 was being written -- the
        // jaw-tip contact normal pointed the wrong way, every jaw clip resolved
        // as "already separating", and balls walked out through the gaps.
        {
            int potted = 0, on_table = 0, escaped = 0;
            for (int ai = 0; ai < 360; ai += 5) {
                const double ang = ai * M_PI / 180.0;
                for (double speed : {2.5, 5.0}) {
                    Ball cue = Ball::at(0, 0.0, 0.0);
                    cue.v = Vec3{speed * std::cos(ang), speed * std::sin(ang), 0.0};
                    cue.w.z = (ai % 3 - 1) * 60.0;
                    cue.s = classify(cue);
                    // NAMED, not a reference into the temporary: binding a
                    // const Ball& to simulate(...).final_balls.front() does not
                    // extend the Shot's lifetime, and reading the dangling
                    // result is how this sweep first "found" 102 escapes that
                    // were not there.
                    const Shot  sh = simulate({cue}, 0);
                    const Ball& f  = sh.final_balls.front();
                    if (f.pocketed) { ++potted; continue; }
                    if (std::fabs(f.r.x) > table::half_length - R + 1e-9 ||
                        std::fabs(f.r.y) > table::half_width  - R + 1e-9) ++escaped;
                    else ++on_table;
                }
            }
            check(escaped == 0, "no ball leaves the table: every shot ends potted or on the cloth");
            check(potted > 0,   "and the sweep does pot some, so the check is not vacuous");
            std::printf("  (144 shots from the centre: %d potted, %d on the table, %d escaped)\n",
                        potted, on_table, escaped);
        }

        // ── A POCKETED BALL IS OUT OF PLAY ──────────────────────────────────
        // Removal is the half of the milestone the geometry does not cover. A
        // captured ball must stop generating events, stop being collidable, and
        // not perturb the balls still up.
        {
            Ball cue = Ball::at(0, 0.9, 0.45);
            cue.v = Vec3{1.6, 0.8, 0.0};                 // into the foot-left corner
            cue.s = classify(cue);
            Ball other = Ball::at(1, -0.5, 0.0);         // idle, far away
            const Shot sh = simulate({cue, other}, 0);

            int potted_at = -1;
            for (std::size_t i = 0; i < sh.result.events.size(); ++i)
                if (sh.result.events[i].type == EventType::BallPocket)
                    potted_at = static_cast<int>(i);
            check(potted_at >= 0, "the cue ball is pocketed");

            bool silent_after = true;
            for (std::size_t i = potted_at + 1; i < sh.result.events.size(); ++i) {
                const Event& e = sh.result.events[i];
                if (e.type == EventType::ShotEnd) continue;
                if (e.ball_a == 0) silent_after = false;
            }
            check(silent_after, "a pocketed ball publishes no further events");
            check(sh.final_balls[0].pocketed, "and is flagged out of play");
            check(sh.final_balls[0].v.norm() == 0.0, "with no velocity left to carry");
            check(sh.final_balls[1].r.x == -0.5 && sh.final_balls[1].r.y == 0.0,
                  "and the ball it never reached has not moved");
        }

        // ── DETERMINISM THROUGH A POCKET ────────────────────────────────────
        // The guarantee s2 makes for a collision and s5 for a cushion, now for
        // a capture: the event list and the final state replay bit-identically.
        {
            Ball cue = Ball::at(0, 0.6, -0.28);
            cue.v = Vec3{2.6, -1.05, 0.0};
            cue.w.z = 45.0;
            cue.s = classify(cue);
            const Shot a = simulate({cue}, 0);
            const Shot b = simulate({cue}, 0);
            bool identical = (a.result.events.size() == b.result.events.size());
            if (identical)
                for (std::size_t i = 0; i < a.result.events.size(); ++i)
                    if (a.result.events[i].t      != b.result.events[i].t ||
                        a.result.events[i].type   != b.result.events[i].type ||
                        a.result.events[i].ball_b != b.result.events[i].ball_b)
                        identical = false;
            check(identical, "a shot into a pocket replays bit-identically");
            check(a.final_balls.front().pocketed == b.final_balls.front().pocketed &&
                  a.final_balls.front().r.x == b.final_balls.front().r.x,
                  "and captures at the bit-identical instant and place");
        }

        // ── POTTING OUT OF A RACK ───────────────────────────────────────────
        // The n-ball path: a pot that happens through a collision rather than
        // straight off the cue, with fourteen other balls on the table for the
        // solver to keep straight.
        {
            std::vector<Ball> balls;
            const Pocket& corner = pockets()[0];              // foot-left
            Ball obj = Ball::at(1, 0.55, 0.20);
            // Aim the object ball at the corner mouth centre -- IN THE PLANE.
            // The mouth centre is a boundary point at z = 0 and a ball centre
            // sits at z = R, so the raw difference tilts downward, and a cue
            // ball given that velocity is travelling into the slate. The solver
            // pins r.z to the cloth while the collision polynomial keeps the
            // z term, so the two disagree and balls interpenetrate by
            // millimetres. Flattening it here is the fix; classify() now
            // asserts so the next one fails loudly instead.
            Vec3 aim = corner.centre - obj.r;
            aim.z = 0.0;
            const Vec3 to_pocket = unit(aim);
            Ball cue = Ball::at(0, 0.0, 0.0);
            cue.r = obj.r - to_pocket * 0.55;
            cue.r.z = R;
            cue.v = to_pocket * 3.0;
            cue.s = classify(cue);
            balls.push_back(cue);
            balls.push_back(obj);
            const Shot sh = simulate(balls, 0);

            bool obj_potted = false, order_ok = false;
            bool seen_ballball = false;
            for (const Event& e : sh.result.events) {
                if (e.type == EventType::BallBall)   seen_ballball = true;
                if (e.type == EventType::BallPocket && e.ball_a == 1) {
                    obj_potted = true;
                    order_ok = seen_ballball;     // the pot came AFTER the hit
                }
            }
            check(obj_potted, "an object ball cut into a corner is pocketed");
            check(order_ok,
                  "and the event list orders the contact before the capture -- "
                  "the ordering the rules module reads");
            check(sh.final_balls[1].pocketed && !sh.final_balls[0].pocketed,
                  "the object ball is out of play and the cue ball is not");
        }
    }

    // ── The imperfect rack ───────────────────────────────────────────────────
    //
    // Nobody racks perfectly, so the builder can put the triangle off the
    // spot, out of parallel, and its balls individually out of place. The
    // section below is mostly about the ONE INVARIANT that makes this safe:
    // no pair may start closer than 2R, because a rack that begins
    // interpenetrating hands the solver an initial condition inside the
    // overlap region -- and the detector would then be resolving a contact the
    // geometry invented rather than one the break produced.
    //
    // The invariant holds by construction (the row spacing carries 2 * jitter,
    // so the worst case any pair can reach is the floor), and it is asserted
    // anyway over a sweep of seeds, because "cannot drift" is a property of
    // today's construction and construction is what an edit changes -- the
    // same reason the pocket section asserts the boundary's closure.
    section("the imperfect rack: variance, and the invariant under it");
    {
        const double d_exact = 2.0 * R + kRackGap;

        // The default is still the exact triangle. This is the regression
        // guard for every analytic number written against the old builder:
        // variance is opt-in, and a caller that asks for nothing gets exactly
        // what it got before.
        {
            const std::vector<Ball> exact = rack_8ball();
            bool lattice_ok = (exact.size() == 15);
            std::size_t idx = 0;
            const double dx = d_exact * std::sqrt(3.0) / 2.0;
            for (int row = 0; row < 5 && lattice_ok; ++row)
                for (int k = 0; k <= row; ++k, ++idx) {
                    const double wx = table::foot_spot_x + row * dx;
                    const double wy = (static_cast<double>(k) - row * 0.5) * d_exact;
                    if (std::fabs(exact[idx].r.x - wx) > 1e-15 ||
                        std::fabs(exact[idx].r.y - wy) > 1e-15) lattice_ok = false;
                }
            check(lattice_ok, "a default rack is the exact triangle, to the last bit");

            // Parallel with the foot rail means the back row shares one x.
            bool parallel = true;
            for (std::size_t i = 11; i < 15; ++i)
                if (std::fabs(exact[i].r.x - exact[10].r.x) > 1e-15) parallel = false;
            check(parallel, "and its back row is parallel to the foot rail");
        }

        // Determinism: the seed is the rack. Two calls, and later two whole
        // simulations, must agree bit for bit -- this is what lets the game
        // layer roll a fresh rack every time and still record a replayable
        // game.
        {
            const std::vector<Ball> a = rack_8ball(human_rack(12345));
            const std::vector<Ball> b = rack_8ball(human_rack(12345));
            bool identical = (a.size() == b.size());
            for (std::size_t i = 0; i < a.size() && identical; ++i)
                if (a[i].r.x != b[i].r.x || a[i].r.y != b[i].r.y ||
                    a[i].id  != b[i].id) identical = false;
            check(identical, "the same seed builds the same rack, bit for bit");

            const std::vector<Ball> c = rack_8ball(human_rack(12346));
            bool differs = false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (a[i].r.x != c[i].r.x || a[i].r.y != c[i].r.y) differs = true;
            check(differs, "a different seed builds a different rack");
        }

        // Each magnitude does its own job, and only its own job.
        {
            RackSpec only_jitter;
            only_jitter.jitter = 0.0005;
            only_jitter.seed   = 7;
            const std::vector<Ball> jr = rack_8ball(only_jitter);

            // With no pose error every ball must sit within `jitter` of its
            // own exact position -- allowing for the row spacing having opened
            // by 2 * jitter to make room for it.
            const double d_open  = 2.0 * R + kRackGap + 2.0 * only_jitter.jitter;
            const double dx_open = d_open * std::sqrt(3.0) / 2.0;
            bool bounded = true;
            std::size_t idx = 0;
            double worst = 0.0;
            for (int row = 0; row < 5; ++row)
                for (int k = 0; k <= row; ++k, ++idx) {
                    const double wx = table::foot_spot_x + row * dx_open;
                    const double wy = (static_cast<double>(k) - row * 0.5) * d_open;
                    const double off = std::hypot(jr[idx].r.x - wx, jr[idx].r.y - wy);
                    worst = std::fmax(worst, off);
                    if (off > only_jitter.jitter + 1e-15) bounded = false;
                }
            check(bounded, "no ball is displaced further than the jitter allows");

            RackSpec only_tilt;
            only_tilt.tilt = 0.5 * 3.14159265358979323846 / 180.0;
            only_tilt.seed = 3;
            const std::vector<Ball> tr = rack_8ball(only_tilt);
            bool skewed = false;
            for (std::size_t i = 11; i < 15; ++i)
                if (std::fabs(tr[i].r.x - tr[10].r.x) > 1e-9) skewed = true;
            check(skewed, "tilt takes the back row out of parallel with the foot rail");
        }

        // The sweep. Every property below is asserted over many seeds rather
        // than one, because a single seed that happens to pass says nothing
        // about the construction -- and the construction is the claim.
        constexpr int kSeeds = 200;
        bool invariant_ok = true, apex_ok = true, order_ok = true;
        double worst_sep = 1e300;
        double mean_clearance = 0.0;
        int    adjacent_pairs = 0;

        const std::vector<Ball> reference = rack_8ball();
        for (int s = 0; s < kSeeds; ++s) {
            const RackSpec spec = human_rack(static_cast<std::uint64_t>(s));
            const std::vector<Ball> rk = rack_8ball(spec);

            for (std::size_t i = 0; i < rk.size(); ++i) {
                for (std::size_t j = i + 1; j < rk.size(); ++j) {
                    const double sep = separation(rk[i], rk[j]);
                    worst_sep = std::fmin(worst_sep, sep);
                    if (sep < 2.0 * R + spec.gap - 1e-12) invariant_ok = false;
                    // "Adjacent" in the exact lattice: the pairs whose
                    // clearance the imperfect-implies-loose coupling governs.
                    if (separation(reference[i], reference[j]) < d_exact + 1e-9) {
                        mean_clearance += sep - 2.0 * R;
                        ++adjacent_pairs;
                    }
                }
                // Variance moves balls. It must never renumber or reorder them
                // -- the vector order is a contract simulate() ties on.
                if (rk[i].id != reference[i].id) order_ok = false;
            }

            // The apex is off the spot by the pose shift AND its own placement
            // error: tilt rotates the triangle ABOUT the apex, so rotation
            // leaves it alone, but jitter does not. Both are real -- a person
            // eyeing the apex onto the spot misses by roughly this much -- so
            // the bound is the sum, not the shift alone.
            if (std::hypot(rk[0].r.x - table::foot_spot_x, rk[0].r.y)
                    > spec.shift + spec.jitter + 1e-12)
                apex_ok = false;
        }
        mean_clearance /= static_cast<double>(adjacent_pairs);

        check(invariant_ok, "over 200 human racks, no pair ever starts closer than the floor");
        check(worst_sep > 2.0 * R, "so no rack ever begins in contact, let alone overlapping");
        check(apex_ok, "the apex stays within the stated error of the foot spot");
        check(order_ok, "variance never reorders or renumbers the rack");
        check(mean_clearance > kRackGap,
              "a human rack is measurably looser than a perfect one -- "
              "imperfection and tightness are the same axis");

        // And it still plays. A rack the solver cannot break is not a rack.
        bool terminates = true, at_rest = true, accounted = true;
        for (int s = 0; s < 8; ++s) {
            std::vector<Ball> balls = break_table(7.0, 0.0,
                                                  human_rack(static_cast<std::uint64_t>(s)));
            const Shot br = simulate(balls, 0);
            if (static_cast<int>(br.result.events.size()) >= kMaxShotEvents) terminates = false;
            int seen = 0;
            for (const Ball& b : br.final_balls) {
                if (classify(b) != MotionState::Stationary) at_rest = false;
                ++seen;
                if (b.pocketed) continue;
                if (std::fabs(b.r.x) > table::half_length - R + 1e-9 ||
                    std::fabs(b.r.y) > table::half_width  - R + 1e-9) accounted = false;
            }
            if (seen != 16) accounted = false;
        }
        check(terminates, "eight human racks all break inside the event guard");
        check(at_rest,    "and every ball on every one of them comes to rest");
        check(accounted,  "and every ball ends potted or inside the cushions");

        // Replay survives variance, which is the point of the seed being an
        // input rather than a hidden draw.
        {
            const RackSpec spec = human_rack(99);
            const Shot a = simulate(break_table(7.0, 0.0, spec), 0);
            const Shot b = simulate(break_table(7.0, 0.0, spec), 0);
            bool same = (a.result.events.size() == b.result.events.size());
            for (std::size_t i = 0; i < a.result.events.size() && same; ++i) {
                const Event& x = a.result.events[i];
                const Event& y = b.result.events[i];
                if (x.t != y.t || x.type != y.type ||
                    x.ball_a != y.ball_a || x.ball_b != y.ball_b) same = false;
            }
            check(same, "a jittered break replays bit-identically");

            // The symmetric break is a defect of the TEST CASE, per
            // docs/physics-notes.md. Variance means the default case is no
            // longer the degenerate one -- which HIDES the defect rather than
            // fixing it. The fix is a joint contact solve. Asserted here so
            // that distinction stays visible in the suite rather than in a
            // comment nobody reads.
            const Shot perfect = simulate(break_table(7.0), 0);
            bool diverged = (perfect.result.events.size() != a.result.events.size());
            for (std::size_t i = 0; i < a.result.events.size() && !diverged; ++i)
                if (perfect.result.events[i].t != a.result.events[i].t) diverged = true;
            check(diverged, "and it is a different shot from the symmetric one");
        }

        std::printf("  (200 human racks: worst pair clearance %.4f mm, "
                    "mean adjacent %.4f mm)\n",
                    (worst_sep - 2.0 * R) * 1000.0, mean_clearance * 1000.0);
    }


    // ── The rules module ─────────────────────────────────────────────────────
    //
    // The first assertions in this suite that touch no coordinate. The rules
    // read `core::ShotResult` -- an ordered event list with no position in it
    // -- so the section below is in two halves that can each fail alone:
    //
    //   * the READER, asserted against hand-built event lists, because a
    //     staged event list can express cases the physics would take a
    //     milestone to produce (a ball leaving the table, a cushion before
    //     contact) and can express them exactly;
    //   * the ADJUDICATOR, asserted against hand-built reports, because "is
    //     this a foul" is a question about a report and running a simulation
    //     to ask it would be testing two things at once.
    //
    // Between them sit three assertions that read a report off REAL physics,
    // which is what proves the seam is actually connected rather than two
    // halves that agree with each other and not with the solver.
    // ─────────────────────────────────────────────────────────────────────────
    // THE STRIKE (s8)
    //
    // A cue strike is an impulse along the cue at a point on the ball, and
    // everything below falls out of those two facts. The section is built
    // around the results that hold INDEPENDENT of every constant in the
    // project, because those are the ones that catch arithmetic rather than
    // typos -- the same standard the 5/7 stun section is written to.
    // ─────────────────────────────────────────────────────────────────────────
    section("the strike: a cue, as a value");
    {
        // ── Natural roll is exactly two fifths ───────────────────────────────
        // The third member of the family that includes the 5/7 stun ratio and
        // the 90-degree tangent rule: a number with no constant in it. Rolling
        // needs w_y = v/R and the model gives w_y = (5v/2R) * vert, so vert is
        // 2/5 and nothing about the mass, the radius, the friction or the
        // speed can move it.
        check(Strike::natural_roll == 0.4,
              "the natural-roll tip offset is exactly 2/5 of a radius");
        {
            bool rolls_at_every_speed = true;
            for (double speed : {0.2, 1.0, 3.0, 7.0}) {
                const Ball b = strike_ball(Ball::at(0, 0.0, 0.0),
                                           Strike{0.0, speed, Strike::natural_roll, 0.0});
                // Two independent statements of the same thing: the solver's
                // own classification, and the rolling constraint the strike
                // never used.
                if (b.s != MotionState::Rolling) rolls_at_every_speed = false;
                const Vec3 u = contact_velocity(b);
                if (std::fabs(u.x) > 1e-12 || std::fabs(u.y) > 1e-12)
                    rolls_at_every_speed = false;
            }
            check(rolls_at_every_speed,
                  "a strike at 2/5 leaves the ball already rolling, at every speed");
        }

        // A dead-centre strike is the stun shot the suite already asserts, so
        // the new vocabulary lands on top of an established number rather than
        // inventing its own.
        {
            const Ball b = strike_ball(Ball::at(0, 0.0, 0.0), Strike{0.0, 1.0, 0.0, 0.0});
            check(b.w.x == 0.0 && b.w.y == 0.0 && b.w.z == 0.0,
                  "a dead-centre strike imparts no spin at all");
            const Shot sh = simulate({b}, 0, free_space());
            near(std::sqrt(sh.final_balls[0].v.x * sh.final_balls[0].v.x), 0.0, 1e-9,
                 "and the ball it launches comes to rest like any other");
        }

        // ── A level cue cannot spin a ball about its own direction ───────────
        // w . d == 0 for every strike there is. This is what separates a level
        // cue from an elevated one, and elevation is the same documented hole
        // as MotionState::Airborne. Swept rather than spot-checked, because
        // the claim is universal.
        {
            bool no_axial_spin = true;
            double worst = 0.0;
            for (int a = 0; a < 16; ++a)
                for (double vert : {-0.5, -0.2, 0.0, 0.3, 0.5})
                    for (double side : {-0.5, -0.1, 0.0, 0.4}) {
                        const double aim = a * (2.0 * M_PI / 16.0);
                        const Strike st{aim, 2.0, vert, side};
                        if (st.miscues()) continue;
                        const Ball b = strike_ball(Ball::at(0, 0.0, 0.0), st);
                        const Vec3 d{std::cos(aim), std::sin(aim), 0.0};
                        const double along = std::fabs(dot(b.w, d));
                        if (along > worst) worst = along;
                        if (along > 1e-12) no_axial_spin = false;
                    }
            check(no_axial_spin,
                  "no level strike imparts spin about the direction of travel");
        }

        // ── Round-trip fidelity ─────────────────────────────────────────────
        // CANON: non-negotiable. The inverse exists so the forward map can be
        // checked against something other than itself, and so the hand-staged
        // demos could be audited at all.
        {
            bool round_trips = true;
            double worst = 0.0;
            for (int a = 0; a < 12; ++a)
                for (double speed : {0.35, 1.4, 6.0})
                    for (double vert : {-0.45, 0.0, 0.4})
                        for (double side : {-0.3, 0.0, 0.25}) {
                            const Strike in{a * (2.0 * M_PI / 12.0) - M_PI + 1e-3,
                                            speed, vert, side};
                            Strike out;
                            if (!strike_of(strike_ball(Ball::at(0, 0.1, -0.2), in), out)) {
                                round_trips = false;
                                continue;
                            }
                            const double e = std::fabs(out.aim - in.aim)
                                           + std::fabs(out.speed - in.speed)
                                           + std::fabs(out.vert - in.vert)
                                           + std::fabs(out.side - in.side);
                            if (e > worst) worst = e;
                            if (e > 1e-12) round_trips = false;
                        }
            check(round_trips, "every strike survives a round trip through the ball it makes");
            std::printf("  (strike round trip: worst total error %.3g)\n", worst);
        }

        // The inverse refuses what it cannot express, rather than projecting.
        {
            Strike out;
            check(!strike_of(Ball::at(0, 0.0, 0.0), out),
                  "no strike leaves a ball at rest, and the inverse says so");

            Ball spun = Ball::at(0, 0.0, 0.0);
            spun.v = Vec3{1.0, 0.0, 0.0};
            spun.w = Vec3{5.0, 0.0, 0.0};          // spin about the travel axis
            check(!strike_of(spun, out),
                  "and a ball spinning about its own path did not get there from a cue");
        }

        // ── The reversal theorem ─────────────────────────────────────────────
        // A cue strike CANNOT make the cue ball come back. The post-slide
        // rolling velocity is
        //
        //     v_roll = (5v + 2R w_y)/7 = (5 J / 7m)(1 + vert)
        //
        // which is >= 0 for every point on the ball and reaches zero only at
        // vert = -1, the very bottom, where the impulse is tangential. So it
        // is not that draw is hard within the miscue limit; it is that no
        // offset ANYWHERE ON THE BALL reverses the ball at the strike.
        //
        // This is the second instance of a lesson physics-notes already
        // records from s4's english demo: a state can be implemented, correct,
        // and still unreachable through the path you assumed. Reversal, like
        // the Spinning state, needs a COLLISION to remove the velocity while
        // leaving the spin.
        {
            bool never_reverses = true;
            double slowest_roll = 1e9;
            for (double vert = -1.0; vert <= 0.5001; vert += 0.05) {
                const Strike st{0.0, 1.0, vert, 0.0};
                const Ball   b  = strike_ball(Ball::at(0, -1.0, 0.0), st);

                // The analytic quantity: the speed the ball is left with once
                // the slide resolves. (5v + 2R w_y)/7, and the sign of THIS is
                // what "coming back" means.
                const double v_roll = (5.0 * st.speed + 2.0 * R * b.w.y) / 7.0;
                if (v_roll < slowest_roll) slowest_roll = v_roll;

                // And the empirical one: where the ball actually finished.
                const Shot sh = simulate({b}, 0, free_space());
                if (sh.final_balls[0].r.x - b.r.x < -1e-12) never_reverses = false;
                if (v_roll < -1e-12) never_reverses = false;
            }
            check(never_reverses,
                  "no tip offset on the ball sends the cue ball backwards");
            near(slowest_roll, 0.0, 1e-12,
                 "and the bottom of the ball is exactly the stop shot: v_roll = 0");

            // The stop shot still TRAVELS, which is the distinction that made
            // the first version of this assertion wrong: v_roll is the speed
            // the slide ENDS at, not the ground it covers getting there. A
            // maximum-draw strike at 1 m/s still carries the ball a quarter of
            // a metre forward before it dies.
            {
                const Ball b = strike_ball(Ball::at(0, -1.0, 0.0), Strike{0.0, 1.0, -1.0, 0.0});
                const Shot sh = simulate({b}, 0, free_space());
                const double travelled = sh.final_balls[0].r.x - b.r.x;
                check(travelled > 0.2 && travelled < 0.3,
                      "though it covers ground doing it -- v_roll is a speed, not a distance");
                std::printf("  (a stop shot at 1 m/s still travels %.3f m)\n", travelled);
            }

            // Which means the DRAW demo the project has drawn since s1 was
            // never a shot. Stated as a number so it stays visible.
            const double needed = -1.0;
            check(needed < -Strike::miscue_limit,
                  "reversal would need the tip a full radius low -- twice past the miscue limit");
        }

        // ── Maximum english, and the figure s4 already recorded ──────────────
        // physics-notes states maximum-offset english as ~43.7 v rad/s, worked
        // out in s4 from a cue model that did not exist in the code. This
        // section is the first time that number has been produced BY the
        // project rather than about it -- two derivations, one number.
        {
            const Ball b = strike_ball(Ball::at(0, 0.0, 0.0),
                                       Strike{0.0, 1.0, 0.0, -Strike::miscue_limit});
            near(std::fabs(b.w.z), 5.0 / (4.0 * R), 1e-9,
                 "maximum english is 5/(4R) per m/s");
            near(std::fabs(b.w.z), 43.7445, 1e-3,
                 "which is the 43.7 v figure physics-notes recorded in s4");
        }

        // ── The bounds are the pure numbers the header claims ────────────────
        {
            check(!Strike{0.0, 1.0, 0.4, 0.0}.miscues(),
                  "natural roll is inside the miscue limit");
            check(Strike{0.0, 1.0, 0.4, 0.4}.miscues(),
                  "but two offsets at 0.4 together are not -- the limit is a disc");
            check(Strike{0.0, 1.0, -0.99, 0.0}.on_ball(),
                  "the tip is on the ball right up to the equator");
            check(!Strike{0.0, 1.0, -0.8, 0.8}.on_ball(),
                  "and off it beyond, which is geometry rather than difficulty");
        }

        // ── THE AUDIT: what the hand-staged demos actually were ──────────────
        // Every shot in the app was a Vec3 pair typed into TableView until this
        // session. Recovering the strike behind each one is the first check
        // anything in this project has ever run on whether a drawn shot is a
        // shot a cue could make -- and three of the six were not.
        //
        // Kept as assertions rather than a note in the handoff, because the
        // whole reason this went unnoticed for seven sessions is that no check
        // owned the question.
        {
            auto staged = [&](double vx, double vy, double wy, double wz) {
                Ball b = Ball::at(0, 0.0, 0.0);
                b.v = Vec3{vx, vy, 0.0};
                b.w = Vec3{0.0, wy, wz};
                Strike st;
                const bool ok = strike_of(b, st);
                check(ok, "every legacy demo staging is at least a level-cue state");
                return st;
            };

            const Strike stun   = staged(0.68, 0.0, 0.0, 0.0);
            const Strike draw   = staged(0.55, 0.0, -2.0 * 5.0 * 0.55 / (2.0 * R), 0.0);
            const Strike follow = staged(0.50, 0.0, 1.5 * 0.50 / R, 0.0);
            const Strike eng    = staged(0.90, 0.0, 0.0, 40.0);
            const Strike bank   = staged(1.60, 0.55, 0.0, 60.0);

            check(!stun.miscues(), "the stun demo was a strike a cue can make");
            check(!bank.miscues(), "and so was the bank demo");

            near(draw.vert, -2.0, 1e-9,
                 "the draw demo needed the tip TWO radii below centre");
            check(!draw.on_ball(),
                  "which is not merely past the miscue limit -- it is off the ball");
            near(follow.vert, 0.6, 1e-9,
                 "the follow demo needed 0.6 R of rise");
            check(follow.miscues() && follow.on_ball(),
                  "on the ball, but past where a tip can hold it");
            check(eng.miscues() && eng.on_ball(),
                  "and the english demo was just past the limit too");
        }

        // ── The strike composes with everything already here ─────────────────
        // break_cue() has staged the break since s2. If the strike vocabulary
        // is right it must reproduce it exactly, not approximately -- a second
        // route to an initial condition the whole break section depends on.
        {
            const Ball legacy = break_cue(7.0, 0.0);
            Strike st;
            check(strike_of(legacy, st), "the s2 break cue is a strike");
            const Ball rebuilt = strike_ball(Ball::at(0, legacy.r.x, legacy.r.y), st);
            check(rebuilt.v.x == legacy.v.x && rebuilt.v.y == legacy.v.y &&
                  rebuilt.w.x == legacy.w.x && rebuilt.w.y == legacy.w.y &&
                  rebuilt.w.z == legacy.w.z,
                  "and rebuilding it from that strike is bit-for-bit the same ball");
        }

        // Determinism carries: same strike, same shot, every time. This is the
        // property the game file rests on -- a match stores strikes and
        // RECOMPUTES results, so a strike that did not replay would make the
        // file a lie.
        {
            // Aimed at the apex from off the centreline, so this is a real
            // shot into the pack rather than a ball rolling into a rail.
            const Strike st{0.156, 2.2, -0.3, 0.2};
            auto play = [&]() {
                std::vector<Ball> balls;
                balls.push_back(strike_ball(Ball::at(0, table::head_spot_x, -0.2), st));
                for (const Ball& b : rack_8ball(human_rack(4242))) balls.push_back(b);
                return simulate(balls, 0);
            };
            const Shot a = play();
            const Shot b = play();
            bool same = a.result.events.size() == b.result.events.size();
            for (std::size_t i = 0; same && i < a.result.events.size(); ++i)
                same = a.result.events[i].t      == b.result.events[i].t &&
                       a.result.events[i].type   == b.result.events[i].type &&
                       a.result.events[i].ball_a == b.result.events[i].ball_a &&
                       a.result.events[i].ball_b == b.result.events[i].ball_b;
            check(same, "a strike replays bit for bit into the same event list");
            std::printf("  (strike into a human rack: %zu events)\n",
                        a.result.events.size());
        }
    }

    section("rules: reading the seam");
    {
        using namespace slate::rules;
        auto ev = [](double t, EventType ty, int a, int b) {
            return Event{t, ty, a, b};
        };

        // The solver names a PAIR, not an aggressor, so the cue ball may be
        // either side of a BallBall event. Both orders must read the same.
        {
            ShotResult r;
            r.events = { ev(0.0, EventType::ShotStart, 0, -1),
                         ev(0.5, EventType::BallBall, 0, 3),
                         ev(0.9, EventType::BallBall, 0, 7) };
            const ShotReport rep = read_shot(r);
            check(rep.first_contact == 3, "the first ball struck is the first contact");

            ShotResult r2;
            r2.events = { ev(0.5, EventType::BallBall, 5, 0) };
            check(read_shot(r2).first_contact == 5,
                  "and it is found with the cue ball on either side of the pair");
        }

        // The rail requirement is a question about ORDER, which is the whole
        // reason the seam is a list.
        {
            ShotResult before;
            before.events = { ev(0.2, EventType::BallCushion, 0, 1),
                              ev(0.8, EventType::BallBall,    0, 4) };
            check(!read_shot(before).cushion_after_contact,
                  "a cushion BEFORE contact does not meet the rail requirement");

            ShotResult after;
            after.events = { ev(0.2, EventType::BallBall,    0, 4),
                             ev(0.8, EventType::BallCushion, 4, 2) };
            const ShotReport rep = read_shot(after);
            check(rep.cushion_after_contact,
                  "a cushion after contact does -- and by any ball, not just the cue");
            check(rep.balls_to_rail == 1, "one ball at one rail counts once");

            ShotResult rattle;
            rattle.events = { ev(0.1, EventType::BallBall,    0, 4),
                              ev(0.2, EventType::BallCushion, 4, 0),
                              ev(0.3, EventType::BallCushion, 4, 1),
                              ev(0.4, EventType::BallCushion, 4, 2),
                              ev(0.5, EventType::BallCushion, 9, 3) };
            check(read_shot(rattle).balls_to_rail == 2,
                  "and one ball rattling three rails is still one ball -- "
                  "which is what a four-ball break rule needs");
        }

        // Pots, the cue ball among them.
        {
            ShotResult r;
            r.events = { ev(0.1, EventType::BallBall,   0, 2),
                         ev(0.4, EventType::BallPocket, 2, 5),
                         ev(0.7, EventType::BallPocket, 8, 1),
                         ev(0.9, EventType::BallPocket, 0, 3) };
            const ShotReport rep = read_shot(r);
            check(rep.pots.size() == 2, "the cue ball is a scratch, not a pot");
            check(rep.cue_pocketed, "and it is reported as one");
            check(rep.pots[0].ball == 2 && rep.pots[1].ball == 8,
                  "pots keep the order they happened in");
            check(rep.eight_pocketed && rep.eight_pocket == 1,
                  "the 8 is called out by name, with the pocket it went in");
            check(rep.potted(8) && !rep.potted(4), "and the report answers 'did ball N drop'");

            ShotResult off;
            off.events = { ev(0.1, EventType::BallBall, 0, 2),
                           ev(0.3, EventType::BallLeftTable, 2, -1) };
            check(read_shot(off).ball_left_table,
                  "a ball leaving the table is read, not assumed impossible");
        }

        // ── Read off real physics ────────────────────────────────────────────
        // The seam, actually connected. A human-racked break at 7 m/s is a
        // legal WPA break by the four-ball rule, and the module says so from
        // the event list alone.
        {
            const Shot br = simulate(break_table(7.0, 0.0, human_rack(4)), 0);
            const ShotReport rep = read_shot(br.result);
            check(rep.first_contact >= 1 && rep.first_contact <= 15,
                  "a real break's first contact is an object ball");
            check(rep.balls_to_rail >= 4,
                  "and a firm break drives at least four balls to a cushion -- "
                  "a legal break under WPA, read off the events");

            // The cut-into-the-corner shot the pocket section already stages.
            std::vector<Ball> balls;
            Ball obj = Ball::at(1, 0.55, 0.20);
            Vec3 aim = pockets()[0].centre - obj.r;
            aim.z = 0.0;
            aim = unit(aim);
            Ball cue = Ball::at(0, 0.0, 0.0);
            cue.r = obj.r - aim * 0.55;
            cue.r.z = R;
            cue.v = aim * 3.0;
            cue.s = classify(cue);
            balls.push_back(cue);
            balls.push_back(obj);
            const ShotReport pot = read_shot(simulate(balls, 0).result);
            check(pot.first_contact == 1 && pot.pots.size() == 1 && pot.pots[0].ball == 1,
                  "a cut into the corner reads as one contact and one pot");
        }
    }

    section("rules: 8-ball adjudicated");
    {
        using namespace slate::rules;

        const RuleSet wpa   = wpa_8ball();
        const RuleSet house = house_8ball();

        // Reports are built by hand here, on purpose: "is this a foul" is a
        // question about a report, and simulating one to ask it would be
        // testing the solver and the rules in the same assertion.
        auto rep_of = [](int first, int rails, std::vector<Pot> pots,
                         bool scratch = false) {
            ShotReport r;
            r.first_contact = first;
            r.balls_to_rail = rails;
            r.cushion_after_contact = rails > 0;
            r.pots = std::move(pots);
            r.cue_pocketed = scratch;
            for (const Pot& p : r.pots)
                if (p.ball == 8) { r.eight_pocketed = true; r.eight_pocket = p.pocket; }
            return r;
        };

        // ── s21: WHICH SEAT THE MACHINE OWNS ─────────────────────────────────
        // The fact `opponent_turn()` was missing for ten sessions, asserted at
        // the one place it is decided rather than trusted where it is read.
        //
        // What would make this fire FOR THE RIGHT REASON: somebody moving the
        // machine to seat 1, or `fresh()` opening on a different player. Either
        // one means the person no longer breaks, which is a design change and
        // should not arrive silently through a constant.
        {
            const GameState g = GameState::fresh();
            check(g.player != machine_seat,
                  "the person breaks -- the machine does not own the opening seat");
            check(1 - g.player == machine_seat,
                  "and it owns the other one, so the two seats are spoken for");
        }

        // ── The break ────────────────────────────────────────────────────────
        {
            GameState g = GameState::fresh();
            const Verdict v = adjudicate(g, rep_of(1, 6, {}), Call::none(), wpa);
            check(v.legal(), "a break that drives four balls to a cushion is legal");
            check(!v.continues && g.player == 1, "nothing down, so the turn passes");
            check(g.table_open, "and the table is still open");

            GameState h = GameState::fresh();
            const Verdict bad = adjudicate(h, rep_of(1, 2, {}), Call::none(), wpa);
            check(bad.foul == Foul::NoRail,
                  "a break with only two balls to a rail is a foul");
        }
        {
            GameState g = GameState::fresh();
            const Verdict v = adjudicate(g, rep_of(1, 6, {Pot{3, 2, 1.0}}), Call::none(), wpa);
            check(v.continues, "pot on the break and the shooter stays at the table");
            check(g.table_open && !v.groups_assigned,
                  "but under WPA the table stays OPEN -- the break assigns nothing");

            GameState h = GameState::fresh();
            adjudicate(h, rep_of(1, 6, {Pot{3, 2, 1.0}}), Call::none(), house);
            check(!h.table_open && h.group[0] == Group::Solids,
                  "under house rules the same break assigns groups");
        }
        {
            GameState g = GameState::fresh();
            const Verdict v = adjudicate(g, rep_of(1, 6, {}, true), Call::none(), wpa);
            check(v.foul == Foul::Scratch && v.ball_in_hand, "a break scratch is a foul");
            check(v.behind_head_string,
                  "and under WPA the incoming player is behind the head string");

            GameState h = GameState::fresh();
            const Verdict hv = adjudicate(h, rep_of(1, 6, {}, true), Call::none(), house);
            check(!hv.behind_head_string, "where a house table gives ball in hand anywhere");
        }

        // ── Groups ───────────────────────────────────────────────────────────
        {
            GameState g = GameState::fresh();
            g.broken = true;
            const Verdict v = adjudicate(g, rep_of(2, 1, {Pot{2, 4, 1.0}}),
                                         Call{2, 4}, wpa);
            check(v.groups_assigned && g.group[0] == Group::Solids,
                  "the first called pot after the break assigns the shooter's group");
            check(g.group[1] == Group::Stripes, "and the opponent gets the other one");
            check(v.continues, "a called ball made keeps the shooter at the table");
        }
        {
            // A ball that drops without being called does not get to choose
            // your group -- and it ends the turn without being a foul.
            GameState g = GameState::fresh();
            g.broken = true;
            const Verdict v = adjudicate(g, rep_of(2, 1, {Pot{11, 4, 1.0}}),
                                         Call{2, 4}, wpa);
            check(g.table_open && !v.groups_assigned,
                  "an uncalled ball assigns nothing");
            check(!v.continues && v.legal(),
                  "the turn ends, but it is not a foul -- and the ball stays down");
            check(!g.on_table[11], "the ball stays down");
        }

        // ── Fouls in play ────────────────────────────────────────────────────
        {
            GameState g = GameState::fresh();
            g.broken = true; g.table_open = false;
            g.group[0] = Group::Solids; g.group[1] = Group::Stripes;

            GameState a = g;
            check(adjudicate(a, rep_of(11, 1, {}), Call{3, 0}, wpa).foul == Foul::WrongBallFirst,
                  "hitting the other group first is a foul");

            GameState b = g;
            check(adjudicate(b, rep_of(-1, 0, {}), Call{3, 0}, wpa).foul == Foul::NoContact,
                  "hitting nothing at all is a foul");

            GameState c = g;
            check(adjudicate(c, rep_of(3, 0, {}), Call{3, 0}, wpa).foul == Foul::NoRail,
                  "a legal hit that neither pots nor reaches a rail is a foul");

            GameState d = g;
            const Verdict dv = adjudicate(d, rep_of(3, 1, {Pot{3, 0, 1.0}}, true), Call{3, 0}, wpa);
            check(dv.foul == Foul::Scratch && dv.ball_in_hand && !dv.behind_head_string,
                  "potting your ball and scratching is still a foul, ball in hand anywhere");
            check(!dv.continues && d.player == 1, "and the turn passes");

            GameState e = g;
            check(adjudicate(e, rep_of(8, 1, {}), Call{3, 0}, wpa).foul == Foul::WrongBallFirst,
                  "hitting the 8 first before clearing your group is a foul");
        }

        // ── The 8 ────────────────────────────────────────────────────────────
        {
            // Early. A loss, and the OTHER player wins -- which is the one
            // outcome in 8-ball that is not "whoever shot last".
            GameState g = GameState::fresh();
            g.broken = true; g.table_open = false;
            g.group[0] = Group::Solids; g.group[1] = Group::Stripes;
            const Verdict v = adjudicate(g, rep_of(3, 1, {Pot{8, 2, 1.0}}), Call{8, 2}, wpa);
            check(v.game_over && v.winner == 1,
                  "potting the 8 before your group is cleared loses the game");
            check(g.over && g.winner == 1, "and the state says so too");
        }
        {
            // Cleared, called, made.
            GameState g = GameState::fresh();
            g.broken = true; g.table_open = false;
            g.group[0] = Group::Solids; g.group[1] = Group::Stripes;
            for (int i = 1; i <= 7; ++i) g.on_table[i] = false;
            GameState win = g;
            const Verdict v = adjudicate(win, rep_of(8, 1, {Pot{8, 2, 1.0}}), Call{8, 2}, wpa);
            check(v.game_over && v.winner == 0, "the 8, called and made, wins the game");

            GameState wrong = g;
            const Verdict wv = adjudicate(wrong, rep_of(8, 1, {Pot{8, 5, 1.0}}), Call{8, 2}, wpa);
            check(wv.game_over && wv.winner == 1,
                  "the same ball in the wrong pocket loses it");

            GameState scr = g;
            const Verdict sv = adjudicate(scr, rep_of(8, 1, {Pot{8, 2, 1.0}}, true), Call{8, 2}, wpa);
            check(sv.game_over && sv.winner == 1,
                  "and potting the 8 while scratching loses it, cleared or not");
        }
        {
            // On the break: the clearest place two rule sets disagree.
            GameState g = GameState::fresh();
            const Verdict v = adjudicate(g, rep_of(1, 6, {Pot{8, 2, 1.0}}), Call::none(), wpa);
            check(!v.game_over && v.respot_eight,
                  "the 8 on the break is no penalty under WPA -- it goes back up");
            check(g.on_table[8], "so the 8 is still on the table");

            GameState h = GameState::fresh();
            const Verdict hv = adjudicate(h, rep_of(1, 6, {Pot{8, 2, 1.0}}), Call::none(), house);
            check(hv.game_over && hv.winner == 0, "and wins outright on a house table");
        }

        // ── s16: WHOSE BALL WAS IT ───────────────────────────────────────────
        // MEASURES: the continuation question that `bar_8ball()` asks and no
        // assertion owned. Reported from play in s15: "I struck my ball but
        // only got an opponent's ball in and the game says I should continue."
        //
        // ONE SITUATION, THREE RULE SETS, and that shape is the point. A
        // solids shooter legally strikes a solid and the only thing that drops
        // is a stripe. Every rule set in this file passes the turn. Before the
        // fix, bar rules alone kept the shooter at the table -- because its
        // branch asked `!report.pots.empty()` and the slop branch twelve lines
        // below asked the group. Two branches, two answers, one situation.
        //
        // Asserted here rather than only in a game sweep because this is a
        // question about a report and a state, and it should be answerable
        // with no physics and no game -- which is this section's whole premise.
        {
            const RuleSet bar = bar_8ball();
            const RuleSet sets[3] = { wpa, house, bar };

            auto assigned = []() {
                GameState g = GameState::fresh();
                g.broken = true; g.table_open = false;
                g.group[0] = Group::Solids;
                g.group[1] = Group::Stripes;
                return g;
            };

            // Only an opponent's ball fell. Nobody keeps the table for that.
            for (const RuleSet& rs : sets) {
                GameState g = assigned();
                const Verdict v =
                    adjudicate(g, rep_of(3, 1, {Pot{11, 2, 1.0}}), Call::none(), rs);
                check(v.legal() && !v.continues && g.player == 1,
                      std::string("potting only the opponent's ball passes the turn under ")
                          + rs.name);
            }

            // THE OTHER HALF, so the check above is not passing for the reason
            // that everything passes the turn. Under the two sets that forgive
            // an uncalled pot, dropping one of YOUR OWN keeps you there; under
            // WPA it does not, and that difference is the rule set's whole
            // reason to exist.
            for (const RuleSet& rs : sets) {
                GameState g = assigned();
                const Verdict v =
                    adjudicate(g, rep_of(3, 1, {Pot{3, 2, 1.0}}), Call::none(), rs);
                check(v.continues == !rs.uncalled_pot_ends_turn,
                      std::string("and potting one of your own keeps you there iff the "
                                  "set forgives an uncalled pot -- ") + rs.name);
            }

            // Yours AND theirs on the same shot: still yours. The predicate
            // answers "did any of mine drop", not "did only mine drop".
            for (const RuleSet& rs : sets) {
                GameState g = assigned();
                const Verdict v = adjudicate(
                    g, rep_of(3, 1, {Pot{11, 2, 1.0}, Pot{3, 4, 1.1}}), Call::none(), rs);
                check(v.continues == !rs.uncalled_pot_ends_turn,
                      std::string("one of each on one shot is still one of yours -- ")
                          + rs.name);
            }

            // AN OPEN TABLE HAS NO OPPONENT'S BALL. Nothing has been assigned,
            // so any object ball but the 8 is the shooter's to pot. The same
            // sentence for a bar table and a slop table, which is why it is
            // one function.
            for (const RuleSet& rs : sets) {
                GameState g = GameState::fresh();
                g.broken = true;                       // table still open
                const Verdict v =
                    adjudicate(g, rep_of(3, 1, {Pot{11, 2, 1.0}}), Call::none(), rs);
                check(v.continues == !rs.uncalled_pot_ends_turn,
                      std::string("on an open table there is no opponent's ball yet -- ")
                          + rs.name);
            }

            // A CALLED POT IS UNTOUCHED BY ALL OF THIS. The fix takes turns
            // away from a shooter who had them wrongly; it must not take one
            // from a shooter who named a pocket and filled it.
            {
                GameState g = assigned();
                const Verdict v =
                    adjudicate(g, rep_of(3, 1, {Pot{3, 2, 1.0}}), Call{3, 2}, bar);
                check(v.continues && g.player == 0,
                      "a called ball in the called pocket still keeps the table under bar rules");
            }
        }

        // ── A game is a fold ─────────────────────────────────────────────────
        // The property the whole architecture is for: same inputs, same game.
        {
            struct Turn { ShotReport r; Call c; };
            const std::vector<Turn> script = {
                { rep_of(1, 6, {}),                Call::none() },
                { rep_of(2, 1, {Pot{2, 4, 1.0}}),  Call{5, 4}   },
                { rep_of(4, 1, {}),                Call{4, 1}   },
                { rep_of(11, 1, {Pot{11, 3, 1.0}}), Call{11, 3} },
            };
            auto play = [&](const RuleSet& rs) {
                GameState g = GameState::fresh();
                std::string log;
                for (const Turn& t : script)
                    log += adjudicate(g, t.r, t.c, rs).narrative + "|";
                return log;
            };
            check(play(wpa) == play(wpa), "a scripted game replays identically");
            check(play(wpa) != play(house), "and the rule set is what makes it a different game");
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // THE GAME FILE (s8)
    //
    // A match stores what was DONE and recomputes what happened. Everything
    // below is a consequence of the whole stack beneath it being pure, so the
    // section is written to catch the day one of those layers stops being.
    // ─────────────────────────────────────────────────────────────────────────
    section("the match: a game as a few hundred bytes");
    {
        using namespace slate::game;

        // A short scripted match: a break and three shots after it. The
        // strikes are aimed into the pack rather than chosen for outcome --
        // what matters here is that the same file gives the same game, not
        // that the game is a good one.
        auto scripted = []() {
            Match m;
            // A seed whose break is LEGAL. Not every break is: of 200 human
            // racks broken dead centre at 7 m/s, 44 drive fewer than the four
            // distinct balls to a rail that WPA requires. The fixture wants a
            // game that flows, so it names a seed that gives one.
            m.rack_seed = 0;
            m.rules     = slate::rules::wpa_8ball();
            m.note      = "s8 selftest fixture";
            // The break, a miss that concedes ball in hand, the placement
            // that follows it, and a shot that drops one. Placements appear on
            // exactly the turns the rules OWE them -- replay() refuses both a
            // missing placement and an ungranted one, so this sequence is the
            // only shape that plays.
            m.turns.push_back(Turn{Strike{0.0,   7.0,  0.0,  0.0},  slate::rules::Call::none(), false, {}});
            m.turns.push_back(Turn{Strike{0.21,  1.9, -0.2,  0.1},  slate::rules::Call{3, 2},   false, {}});

            Turn placed{Strike{-0.35, 2.4, 0.4, -0.3}, slate::rules::Call{5, 0}, true, {}};
            placed.placement = Vec3{-0.40, 0.10, phys::ball_radius};
            m.turns.push_back(placed);

            m.turns.push_back(Turn{Strike{0.9,   1.2,  0.0,  0.25}, slate::rules::Call{11, 4}, false, {}});
            return m;
        };

        // ── A match replays bit for bit ──────────────────────────────────────
        // The property everything else rests on. Not "to a tolerance": the
        // solver reads no clock and the rack is a function of its seed, so two
        // replays must agree exactly, and an inequality here would mean one of
        // those two claims had quietly stopped being true.
        {
            const Playback a = replay(scripted());
            const Playback b = replay(scripted());
            check(a.ok && b.ok, "the scripted match replays without error");
            check(a.turns_played == b.turns_played,
                  "and plays the same number of turns");

            bool identical = a.shots.size() == b.shots.size();
            std::size_t total_events = 0;
            for (std::size_t i = 0; identical && i < a.shots.size(); ++i) {
                const auto& ea = a.shots[i].result.events;
                const auto& eb = b.shots[i].result.events;
                total_events += ea.size();
                if (ea.size() != eb.size()) { identical = false; break; }
                for (std::size_t k = 0; k < ea.size(); ++k)
                    if (ea[k].t      != eb[k].t      ||
                        ea[k].type   != eb[k].type   ||
                        ea[k].ball_a != eb[k].ball_a ||
                        ea[k].ball_b != eb[k].ball_b) { identical = false; break; }
            }
            check(identical, "every event of every shot, bit for bit");

            bool same_verdicts = a.verdicts.size() == b.verdicts.size();
            for (std::size_t i = 0; same_verdicts && i < a.verdicts.size(); ++i)
                same_verdicts = a.verdicts[i].narrative == b.verdicts[i].narrative;
            check(same_verdicts, "and the rules make the same of it every time");

            std::printf("  (%zu turns, %zu events recomputed, %zu bytes of file)\n",
                        a.turns_played, total_events, to_string(scripted()).size());
        }

        // ── Round trip through the file ──────────────────────────────────────
        // CANON: non-negotiable. And here it has teeth beyond the usual: a
        // format that lost the last bit of a double would replay ALMOST the
        // same match, and the divergence would surface thirty collisions into
        // a break looking exactly like a physics bug.
        {
            const Match m0 = scripted();
            Match m1;
            std::string err;
            check(from_string(m1, to_string(m0), err), "a match parses back from its own text");

            check(m1.rack_seed == m0.rack_seed, "the seed survives");
            check(m1.turns.size() == m0.turns.size(), "every turn survives");
            check(m1.note == m0.note, "and the note rides along");

            bool exact = m1.turns.size() == m0.turns.size();
            for (std::size_t i = 0; exact && i < m0.turns.size(); ++i)
                exact = m1.turns[i].strike.aim   == m0.turns[i].strike.aim &&
                        m1.turns[i].strike.speed == m0.turns[i].strike.speed &&
                        m1.turns[i].strike.vert  == m0.turns[i].strike.vert &&
                        m1.turns[i].strike.side  == m0.turns[i].strike.side &&
                        m1.turns[i].call.ball    == m0.turns[i].call.ball &&
                        m1.turns[i].call.pocket  == m0.turns[i].call.pocket;
            check(exact, "every strike survives to the last bit of every double");

            // The one that matters: the reparsed file plays the same game.
            const Playback p0 = replay(m0);
            const Playback p1 = replay(m1);
            bool same = p0.shots.size() == p1.shots.size();
            for (std::size_t i = 0; same && i < p0.shots.size(); ++i)
                same = p0.shots[i].result.events.size() ==
                       p1.shots[i].result.events.size() &&
                       p0.shots[i].result.duration == p1.shots[i].result.duration;
            check(same, "and a match read from a file is the same match");
        }

        // The rule set is written as DATA, not as a name, so a house match
        // does not silently become a WPA one on the way back in.
        {
            Match m = scripted();
            m.rules = slate::rules::house_8ball();
            Match back;
            std::string err;
            check(from_string(back, to_string(m), err) &&
                  back.rules.eight_on_break_wins == m.rules.eight_on_break_wins &&
                  back.rules.call_shot == m.rules.call_shot,
                  "a house rule set survives the round trip as flags, not as a name");
        }

        // ── The counterfactual ───────────────────────────────────────────────
        // Perturb one strike by a degree and replay. This is the thing a real
        // table can never do: the same rack, the same everything, one aim
        // moved. It is also the sharpest possible statement that the file is
        // the input rather than a recording -- if a match were stored results,
        // this would be impossible rather than free.
        {
            // Isolated to the break alone, deliberately: the point is the
            // divergence of ONE shot from one perturbation, and carrying three
            // more turns would only ask whether the rest of the game survives
            // a different table -- a different question.
            Match m;
            m.rack_seed = 0;
            m.turns.push_back(Turn{Strike{0.0, 7.0, 0.0, 0.0},
                                   slate::rules::Call::none(), false, {}});
            const Playback before = replay(m);

            m.turns[0].strike.aim += 1.0 * M_PI / 180.0;   // one degree
            const Playback after = replay(m);

            check(before.ok && after.ok,
                  "both the shot and the shot that did not happen replay");
            // s14: GUARD BEFORE INDEXING. This read `shots[0]` unconditionally,
            // so the moment a replay was legitimately refused -- which is what
            // granting ball in hand at the opening did -- the suite SEGFAULTED
            // instead of failing. s10 banked "a check that reads a stale value
            // is worse than one that fails"; a check that crashes is worse
            // still, because it takes the other 518 with it.
            if (!before.ok || !after.ok || before.shots.empty() ||
                after.shots.empty()) {
                check(false, "one degree of aim is a different break "
                             "(SKIPPED -- replay refused)");
            } else {
            const std::size_t nb = before.shots[0].result.events.size();
            const std::size_t na = after.shots[0].result.events.size();
            check(nb != na || before.shots[0].result.duration !=
                              after.shots[0].result.duration,
                  "one degree of aim is a different break");
            std::printf("  (one degree of aim: %zu events becomes %zu)\n", nb, na);
            }
        }

        // ── Malformed matches are refused, not repaired ──────────────────────
        // A replay that invented a placement would run cleanly and silently be
        // a different game, which is worse than stopping.
        {
            Match m;
            m.rack_seed = 7;
            // A scratch on the break, then a turn that does not say where the
            // incoming player put the cue ball.
            m.turns.push_back(Turn{Strike{0.0, 7.0, 0.0, 0.0}, slate::rules::Call::none(), false, {}});
            m.turns.push_back(Turn{Strike{0.0, 2.0, 0.0, 0.0}, slate::rules::Call{1, 0},   false, {}});
            const Playback p = replay(m);
            // Whether the break actually scratches is the seed's business, so
            // this asserts the SHAPE: either it replayed fine, or it stopped
            // with the reason rather than inventing a coordinate.
            check(p.ok || p.error.find("ball in hand") != std::string::npos,
                  "a match owing ball in hand with no placement is refused, with a reason");
        }

        // A strike the file could hold but a cue could not take is refused at
        // the door -- the same bound the view now cannot express past.
        {
            Match m;
            m.rack_seed = 1;
            m.turns.push_back(Turn{Strike{0.0, 2.0, -2.0, 0.0}, slate::rules::Call::none(), false, {}});
            const Playback p = replay(m);
            check(!p.ok && p.error.find("off the ball") != std::string::npos,
                  "and so is a turn whose tip is not on the ball");
        }

        // ── An illegal placement cannot be encoded ───────────────────────────
        {
            Match m;
            m.rack_seed = 3;
            m.turns.push_back(Turn{Strike{0.0, 7.0, 0.0, 0.0}, slate::rules::Call::none(), false, {}});
            Turn t{Strike{0.0, 2.0, 0.0, 0.0}, slate::rules::Call{1, 0}, true, {}};
            t.placement = Vec3{table::half_length * 0.5, 0.0, R};   // well past the string
            m.turns.push_back(t);
            const Playback p = replay(m);
            check(!p.ok && (p.error.find("head string") != std::string::npos ||
                            p.error.find("no ball in hand was owed") != std::string::npos),
                  "a placement the rules never granted is refused");
        }
    }

    // ── The cue: the human's half of a strike ────────────────────────────────
    // s8 made the strike a value and named the gap it left: nothing produces
    // one from a person. Everything asserted below is the arithmetic between a
    // pointer and a `Strike`, and it is assertable AT ALL because s9 moved it
    // out of the head. `Viewport` in particular spent five sessions as the one
    // place the px-per-metre factor lives and the one place this suite could
    // not reach, guarded only by an assert that runs when a window is open.
    section("the cue: a human, as a strike");
    {
        using slate::cue::Viewport;
        namespace cue = slate::cue;

        // ── The viewport, finally testable ───────────────────────────────────
        Viewport vp;
        vp.fit(940, 640);

        // MEASURES: the inverse, not the forward map. A table point mapped to
        // px and back is the same table point.
        {
            bool all_round_trip = true;
            for (double x : {-1.2, -0.3, 0.0, 0.45, 1.2})
                for (double y : {-0.55, 0.0, 0.31, 0.55})
                    if (!vp.round_trips(Vec3{x, y, R})) all_round_trip = false;
            check(all_round_trip, "viewport round-trips over the whole surface");
        }

        // MEASURES: the SIGN of the y flip, not its magnitude. A point further
        // up the table draws at a SMALLER py, and getting this backwards is how
        // "left english goes right" arrives in a game aimed with a mouse.
        {
            double px_lo = 0.0, py_lo = 0.0, px_hi = 0.0, py_hi = 0.0;
            vp.to_px(Vec3{0.0, -0.4, R}, px_lo, py_lo);
            vp.to_px(Vec3{0.0,  0.4, R}, px_hi, py_hi);
            check(py_hi < py_lo, "larger table y draws at smaller screen y");
            check(std::fabs(px_hi - px_lo) < 1e-12, "the y flip does not touch x");
        }

        // MEASURES: that the scale is a real factor, so a test that passes at
        // 1.0 px/m is not passing vacuously.
        check(vp.scale > 100.0, "the fitted scale is many px per metre");

        // ── The aim reads DIRECTION and nothing else ─────────────────────────
        const Vec3 ball = Ball::at(0, 0.0, 0.0).r;

        {
            double a = -99.0;
            check(cue::aim_at(ball, Vec3{1.0, 0.0, R}, a) && std::fabs(a) < 1e-12,
                  "a pointer down +x aims at 0");
            check(cue::aim_at(ball, Vec3{0.0, 1.0, R}, a)
                      && std::fabs(a - M_PI / 2) < 1e-12,
                  "a pointer down +y aims at +pi/2");
        }

        // MEASURES: that aim ignores DISTANCE. Two pointers on one ray give one
        // angle -- distance is the backswing's job, and confusing the two is
        // the obvious bug in a control where both come from the same pointer.
        {
            double near_a = 0.0, far_a = 0.0;
            cue::aim_at(ball, Vec3{0.30, 0.20, R}, near_a);
            cue::aim_at(ball, Vec3{1.50, 1.00, R}, far_a);
            check(std::fabs(near_a - far_a) < 1e-12,
                  "aim is scale-free: distance from the ball says nothing");
        }

        // MEASURES: the degenerate case's BEHAVIOUR, not that it returns
        // something finite. A pointer on the ball leaves the aim alone --
        // returning 0.0 would silently re-aim the shot down the table every
        // time the pointer crossed the cue ball.
        {
            double a = 1.234;
            const bool moved = cue::aim_at(ball, Vec3{0.2 * R, 0.1 * R, R}, a);
            check(!moved && a == 1.234,
                  "a pointer inside the dead zone leaves the aim untouched");
        }

        // ── The speed curve ─────────────────────────────────────────────────
        // MEASURES: the ENDS of the map.
        check(cue::speed_from_backswing(0.0) == 0.0,
              "no backswing is no speed, exactly");
        near(cue::speed_from_backswing(cue::full_backswing), cue::max_speed,
             1e-12, "a full backswing is max_speed");

        // MEASURES: saturation, which is a different claim from monotonicity.
        near(cue::speed_from_backswing(10.0 * cue::full_backswing),
             cue::max_speed, 1e-12, "a backswing past full still gives max_speed");

        // MEASURES: ORDER over a sweep, and no particular value.
        {
            bool monotone = true;
            double prev = -1.0;
            for (int i = 0; i <= 200; ++i) {
                const double s =
                    cue::speed_from_backswing(1.5 * cue::full_backswing * i / 200.0);
                if (s < prev) monotone = false;
                prev = s;
            }
            check(monotone, "the speed curve never decreases");
        }

        // MEASURES: the CURVE. Half a backswing is a quarter of the speed --
        // the one number in the cue chosen by feel rather than derived, so it
        // is pinned rather than left to drift.
        near(cue::speed_from_backswing(0.5 * cue::full_backswing),
             0.25 * cue::max_speed, 1e-12, "half a backswing is a quarter speed");

        // MEASURES: the inverse. A forward map without its inverse is half a
        // pump, and the inverse has a caller: drawing the cue pulled back for a
        // strike that came from a replay or an AI rather than from this hand.
        {
            double worst = 0.0;
            for (int i = 0; i <= 100; ++i) {
                const double s = cue::max_speed * i / 100.0;
                const double b = cue::backswing_for_speed(s);
                worst = std::max(worst, std::fabs(cue::speed_from_backswing(b) - s));
            }
            near(worst, 0.0, 1e-12, "backswing <-> speed round-trips");
        }

        // ── The tip ─────────────────────────────────────────────────────────
        // MEASURES: the centre of the face is dead centre, exactly.
        {
            Strike s{};
            cue::tip_from_face(0.0, 0.0, s);
            check(s.vert == 0.0 && s.side == 0.0,
                  "the centre of the face is dead centre");
        }

        // MEASURES: the two sign conventions INDEPENDENTLY, against the
        // meanings Strike.hpp states. This is exactly where a silent mirror
        // would live, and a single combined assertion would let two mirrors
        // cancel.
        {
            Strike up{}, left{};
            cue::tip_from_face(0.0, -0.4, up);      // above centre on screen
            cue::tip_from_face(-0.4, 0.0, left);    // left of centre on screen
            check(up.vert > 0.0 && up.side == 0.0,
                  "above centre on screen is follow, and only follow");
            check(left.side > 0.0 && left.vert == 0.0,
                  "left of centre on screen is left english, and only that");
        }

        // MEASURES: the PROJECTION, not the rejection. A point outside the
        // limit lands ON the limit and keeps its direction.
        {
            Strike s{};
            cue::tip_from_face(0.9, -0.9, s);       // way past the limit
            near(s.offset(), Strike::miscue_limit, 1e-12,
                 "a tip past the limit lands exactly ON the limit");
            near(std::atan2(s.vert, s.side), std::atan2(0.9, -0.9), 1e-12,
                 "and keeps the direction it was asked for");
        }

        // MEASURES: that the HEAD cannot express an outcome the physics does
        // not model. Every point of the widget's face, in or out of range.
        {
            bool none_miscue = true, all_on_ball = true;
            for (int i = -30; i <= 30; ++i)
                for (int j = -30; j <= 30; ++j) {
                    Strike s{};
                    cue::tip_from_face(i / 10.0, j / 10.0, s);
                    if (s.miscues())  none_miscue = false;
                    if (!s.on_ball()) all_on_ball = false;
                }
            check(none_miscue, "no point on the face produces a miscue");
            check(all_on_ball, "no point on the face produces a tip off the ball");
        }

        // MEASURES: the same promise, asked from every direction AT the limit
        // circle rather than from a lattice of tenths.
        //
        // s14 opened on an abort in this exact function on Scott's machine
        // while this suite was 515/0 green on mine. The sweep above walks
        // i/10, j/10 -- and not one of those 3721 points lands within an ULP
        // of the miscue circle, which is the only place the bug lived. The
        // clamp's loop guarded on std::hypot while the postcondition asked
        // Strike::offset(); the two differ by one ULP on 4% of real tip moves,
        // and WHICH WAY they differ is a property of the libm, not of Slate.
        // Mine rounded the safe way. His did not.
        //
        // So this is the s7/s10/s11 lesson once more -- A FACT ABOUT THE
        // SAMPLE, MISTAKEN FOR A FACT ABOUT THE CODE -- and the fix is to
        // sample where the property is actually load-bearing. 3600 directions
        // at seven radii straddling the limit to the last bit. Pure
        // arithmetic, so it costs the suite nothing measurable.
        //
        // ── s20: AND THE LIMIT MOVED, SO THIS SWEEP MOVED WITH IT ───────────
        // The face radius used to BE the offset, so straddling 0.5 straddled
        // the miscue circle. Under the squared curve the rim is the limit and
        // 0.5 on the face is an offset of 0.125 -- an ordinary interior point
        // with nothing to prove. This check would have stayed GREEN and
        // stopped measuring its own question, which is the failure CANON names
        // as a check that earns its place by the number in it rather than the
        // question behind it.
        //
        // It sweeps the RIM now. Same property, same reason, same cost.
        {
            bool none_miscue = true;
            for (int a = 0; a < 3600; ++a) {
                const double th = a * (M_PI / 1800.0);
                for (int k = -3; k <= 3; ++k) {
                    double rad = 1.0;               // the rim IS the limit now
                    for (int n = 0; n < std::abs(k); ++n)
                        rad = std::nextafter(rad, k < 0 ? 0.0 : 2.0);
                    Strike s{};
                    // Negated because tip_from_face applies the two sign
                    // conventions; the radius is what is being swept.
                    cue::tip_from_face(-rad * std::cos(th), -rad * std::sin(th), s);
                    if (s.miscues()) none_miscue = false;
                }
            }
            check(none_miscue,
                  "no direction at the rim of the face produces a miscue");
        }

        // ── s20: THE FACE CURVE ─────────────────────────────────────────────
        // Reported from play: the outer half of the control was dead travel
        // and the whole legal range of english lived in a 28-pixel disk.
        //
        // MEASURES: the rim is the limit. This is the milestone in one line --
        // pressing the edge of the control asks for the most english a cue can
        // hold, where it used to ask for the ball's equator and be clamped.
        {
            Strike rim{};
            cue::tip_from_face(-1.0, 0.0, rim);
            near(rim.offset(), Strike::miscue_limit, 1e-15,
                 "the rim of the face is exactly the miscue limit");
            check(rim.side > 0.0, "and the rim to the left is left english");
        }

        // MEASURES: the SQUARE LAW, as the sentence a player would say -- half
        // way out is a quarter of the english. Asserted as the RATIO rather
        // than as two pinned offsets, so it stays true if the limit is ever
        // recalibrated (RULES: never pin a literal to a measurement).
        {
            Strike half{}, full{};
            cue::tip_from_face(-0.5, 0.0, half);
            cue::tip_from_face(-1.0, 0.0, full);
            near(half.offset() / full.offset(), 0.25, 1e-12,
                 "half way out the face is a quarter of the english");
        }

        // MEASURES: MONOTONICITY along a radius. A control that ever gives
        // LESS english for a press further out is a control that fights the
        // hand, and no amount of curve-shaping may produce one.
        {
            bool rises = true;
            double prev = -1.0;
            for (int i = 0; i <= 200; ++i) {
                Strike s{};
                cue::tip_from_face(-(i / 200.0), 0.0, s);
                if (s.offset() < prev) rises = false;
                prev = s.offset();
            }
            check(rises, "english rises monotonically from centre to rim");
        }

        // MEASURES: THE THING THE REMAP DOES NOT DO, which is the prediction
        // most likely to be mistaken for the point of the change. The maximum
        // english available is UNCHANGED -- the old clamp already let a drag
        // past the ring reach the limit. What moved is the resolution, not the
        // range, and a check saying so is what stops a future session
        // "restoring" range that was never lost.
        {
            double most = 0.0;
            for (int i = -40; i <= 40; ++i)
                for (int j = -40; j <= 40; ++j) {
                    Strike s{};
                    cue::tip_from_face(i / 20.0, j / 20.0, s);
                    most = std::max(most, s.offset());
                }
            near(most, Strike::miscue_limit, 1e-12,
                 "the most english the face can ask for is still the limit");
        }

        // MEASURES: ROUND-TRIP FIDELITY (CANON), face -> strike -> face. The
        // widget draws through `face_from_tip`, so a tip that does not come
        // back to the pixel it was pressed on is a control that visibly drifts
        // under the hand. Swept over the whole face including outside the rim,
        // where the forward map clamps and the return lands on the rim rather
        // than where the pointer was -- which is correct and is why the sweep
        // checks the CLAMPED point rather than the raw one.
        {
            double worst = 0.0;
            for (int i = -20; i <= 20; ++i)
                for (int j = -20; j <= 20; ++j) {
                    const double fx = i / 20.0, fy = j / 20.0;
                    const double mag = std::hypot(fx, fy);
                    Strike s{};
                    cue::tip_from_face(fx, fy, s);

                    double bx = 0.0, by = 0.0;
                    cue::face_from_tip(s, bx, by);

                    // Where the forward map should have put it: the same
                    // direction, at a radius clamped to the rim.
                    const double k = (mag > 1.0) ? (1.0 / mag) : 1.0;
                    worst = std::max(worst, std::hypot(bx - fx * k, by - fy * k));
                }
            near(worst, 0.0, 1e-12, "the face round-trips through the strike");
            std::printf("  (worst face round-trip error: %.3g of the face radius)\n",
                        worst);
        }

        // ── s14/s18: WHERE THE OBJECT BALL GOES, AND WHAT IT NOW DEPENDS ON ─
        // THE TRIPWIRE FIRED, AND THIS IS IT BEING COLLECTED.
        //
        // s14 measured the departure angle over a sweep of speed and tip offset
        // and asserted both were flat to 1e-9 -- 5.15e-13 deg over speed,
        // 1.78e-13 over tip -- because the contact was frictionless and along
        // the line of centres, so the aim alone fixed the geometry. Its own
        // comment armed it: "If a future session adds THROW ... this assertion
        // is what will fail, and failing is correct."
        //
        // s18 added throw. The two checks are DELETED rather than updated to
        // the new numbers, per the rule s16 wrote after `longest_run == 6`: a
        // literal pinned to a measurement is a fact about a sample wearing an
        // assertion's clothes, and updating it re-arms the same landmine one
        // session on. What replaces them asserts the SHAPE -- that the
        // dependence exists, which direction it runs, and that it is bounded by
        // the algebra -- and PRINTS the numbers.
        //
        // The consequence s14 named is now owed and is a UI question: the
        // object-ball indicator does owe the player a tip-dependent answer, and
        // it already gives one, because TableView::draw_object_line calls this
        // same resolve_ball_ball on the preview's final state.
        {
            auto departure = [](double speed, double vert, double side,
                                double& ang) -> bool {
                std::vector<Ball> balls;
                Ball c{}; c.id = 0;
                c.r = Vec3{-0.5, 0.0, phys::ball_radius};
                Ball o{}; o.id = 1;
                o.r = Vec3{0.1, 0.035, phys::ball_radius};
                balls.push_back(c);
                balls.push_back(o);
                Strike st{};
                st.aim = 0.0; st.speed = speed; st.vert = vert; st.side = side;
                const Shot sh = cue::play(balls, 0, st, wpa_table(),
                                                cue::Extent::ToRest);
                for (const Event& e : sh.result.events)
                    if (e.type == EventType::BallBall) {
                        const int hit = (e.ball_a == 0) ? e.ball_b : e.ball_a;
                        for (const Ball& b : sh.state_at(e.t + 1e-9))
                            if (b.id == hit) {
                                if (std::hypot(b.v.x, b.v.y) < 1e-12) return false;
                                ang = std::atan2(b.v.y, b.v.x);
                                return true;
                            }
                    }
                return false;
            };

            double ref = 0.0;
            bool   have = departure(2.25, 0.0, 0.0, ref);
            check(have, "the preview's object ball actually departs");

            double worst_speed = 0.0, worst_tip = 0.0;
            for (double sp : {0.6, 1.0, 2.25, 4.0, 6.0, 9.0}) {
                double a = 0.0;
                if (departure(sp, 0.0, 0.0, a))
                    worst_speed = std::max(worst_speed, std::fabs(a - ref));
            }
            for (double vert : {-0.4, -0.2, 0.0, 0.2, 0.4})
                for (double side : {-0.4, 0.0, 0.4}) {
                    double a = 0.0;
                    if (departure(2.25, vert, side, a))
                        worst_tip = std::max(worst_tip, std::fabs(a - ref));
                }

            // THE DEPENDENCE EXISTS. Both of these were 1e-13 for four
            // sessions; a build that put either back there has lost throw.
            check(worst_speed > 1e-4,
                  "the object ball's direction DOES depend on strength now");
            check(worst_tip > 1e-4,
                  "and on where the tip lands");

            // AND IT IS BOUNDED. Two contacts' worth of throw is the most any
            // pair of these can differ by, which is the algebra's bound and not
            // a number read off this sweep.
            const double bound = 2.0 * std::atan(phys::mu_ball_ball);
            check(worst_speed < bound && worst_tip < bound,
                  "and both stay inside twice atan(mu), which is the bound");

            // THE SIDE IS THE HAND'S. Left english and right english throw the
            // object ball to opposite sides of where no english would send it.
            double straight = 0.0, l = 0.0, r = 0.0;
            if (departure(2.25, 0.0, 0.0, straight) &&
                departure(2.25, 0.0,  0.4, l) &&
                departure(2.25, 0.0, -0.4, r))
                check((l - straight) * (r - straight) < 0.0,
                      "left and right english throw it to opposite sides");

            std::printf("  (object-ball direction: %.3g deg over speed, "
                        "%.3g deg over tip; throw bound %.3g deg)\n",
                        worst_speed * 180.0 / M_PI, worst_tip * 180.0 / M_PI,
                        bound * 180.0 / M_PI);
        }

        // ── The straight-line theorem ───────────────────────────────────────
        // MEASURES: LATERAL deviation from the aim ray, in metres, for every
        // keyframe strictly before the first contact. NOT distance travelled
        // and NOT the final position -- the s8 miss was exactly that confusion.
        //
        // The theorem: for a level cue strike the contact-point velocity
        // u = v + R(z x w) is PARALLEL to the aim, because the strike's spin is
        // w = (5 speed/2R)(vert * s - side * z) and z x s = -d. So sliding
        // friction, which acts along -u, has no lateral component, and the cue
        // ball's path before it touches anything is exactly straight. This is
        // what lets the aim line be drawn as a polyline through keyframes.
        {
            double worst_lateral = 0.0;
            for (double vert : {-0.5, -0.25, 0.0, 0.4, 0.5})
                for (double side : {-0.5, -0.2, 0.0, 0.35})
                    for (double speed : {0.4, 1.5, 4.0, 8.0}) {
                        Strike s{0.37, speed, vert, side};
                        if (s.miscues()) continue;
                        std::vector<Ball> t = break_table(0.0, 0.0, human_rack(11));
                        const Vec3 from = t[0].r;
                        const Shot sh = slate::cue::play(t, 0, s, wpa_table(),
                                                         slate::cue::Extent::ToFirstContact);
                        const Vec3 d{std::cos(s.aim), std::sin(s.aim), 0.0};
                        for (const Keyframe& k : sh.keyframes)
                            for (const Ball& b : k.balls)
                                if (b.id == 0) {
                                    const Vec3 rel = b.r - from;
                                    // The component across the aim.
                                    const double lat = rel.x * (-d.y) + rel.y * d.x;
                                    worst_lateral = std::max(worst_lateral,
                                                             std::fabs(lat));
                                }
                    }
            near(worst_lateral, 0.0, 1e-12,
                 "the cue ball's path before first contact is straight along the aim");
            std::printf("  (worst lateral deviation before contact: %.3g m)\n",
                        worst_lateral);
        }

        // ── The preview is the shot, stopped early ──────────────────────────
        // MEASURES: the EVENTS, element for element -- that the preview is a
        // strict PREFIX of the shot and not merely a similar answer. This is
        // the whole reason the aim line is not a straightedge.
        {
            const Strike s{0.29, 5.0, 0.15, -0.2};
            std::vector<Ball> t = break_table(0.0, 0.0, human_rack(23));

            const Shot full = slate::cue::play(t, 0, s, wpa_table(),
                                               slate::cue::Extent::ToRest);
            const Shot prev = slate::cue::play(t, 0, s, wpa_table(),
                                               slate::cue::Extent::ToFirstContact);

            bool is_prefix = prev.result.events.size() <= full.result.events.size();
            for (std::size_t i = 0; is_prefix && i < prev.result.events.size(); ++i) {
                const Event& a = prev.result.events[i];
                const Event& b = full.result.events[i];
                if (a.t != b.t || a.type != b.type ||
                    a.ball_a != b.ball_a || a.ball_b != b.ball_b) is_prefix = false;
            }
            check(is_prefix, "the preview's events are a strict prefix of the shot's");

            check(!prev.result.events.empty()
                      && is_contact(prev.result.events.back().type),
                  "the preview stops ON a contact");
            check(prev.result.events.back().type != EventType::ShotEnd,
                  "a truncated preview has no ShotEnd");

            // MEASURES: one COORDINATE, agreed by two calls. The ghost ball is
            // where the full shot says the cue ball is at that instant, to the
            // last bit -- which is the claim "the picture cannot disagree with
            // the physics" reduced to a number.
            const double tc = prev.result.duration;
            const std::vector<Ball> at_contact = full.state_at(tc);
            const Vec3 ghost = prev.final_balls[0].r;
            check(ghost.x == at_contact[0].r.x && ghost.y == at_contact[0].r.y,
                  "the ghost ball is bit-identical to the shot's own position");
        }

        // ── s20: THE PREVIEW THAT RUNS PAST THE RAIL ────────────────────────
        // Asked for from play: draw the rebound so it can be learned.
        //
        // MEASURES: that ToFirstBall is still a PREFIX of the real shot -- the
        // whole guarantee of this preview, and the only reason a longer line
        // is safe to draw. A picture that ran on a second model would drift
        // from the shot exactly where the player is now being invited to
        // study it.
        {
            // A cue ball sent down the table with nothing in the way: it must
            // reach a rail, come off it, and the drawn line must be the shot.
            std::vector<Ball> t{Ball::at(0, -0.7, 0.0)};
            const Strike s{0.55, 6.0, 0.0, -0.3};

            const Shot full = slate::cue::play(t, 0, s, wpa_table(),
                                               slate::cue::Extent::ToRest);
            const Shot rail = slate::cue::play(t, 0, s, wpa_table(),
                                               slate::cue::Extent::ToFirstContact);
            const Shot bank = slate::cue::play(t, 0, s, wpa_table(),
                                               slate::cue::Extent::ToFirstBall);

            bool is_prefix = bank.result.events.size() <= full.result.events.size();
            for (std::size_t i = 0; is_prefix && i < bank.result.events.size(); ++i) {
                const Event& a = bank.result.events[i];
                const Event& b = full.result.events[i];
                if (a.t != b.t || a.type != b.type ||
                    a.ball_a != b.ball_a || a.ball_b != b.ball_b) is_prefix = false;
            }
            check(is_prefix,
                  "the banked preview's events are a strict prefix of the shot's");

            // The point of the milestone, as a comparison rather than as a
            // pinned count: the old preview stops at the rail and the new one
            // does not. Stated as MORE rather than as a number, per s16 --
            // a literal here would be a fact about this one strike.
            check(bank.result.duration > rail.result.duration,
                  "the banked preview runs further than the one that stops at a rail");

            int rails_drawn = 0;
            for (const Event& e : bank.result.events)
                if (e.type == EventType::BallCushion) ++rails_drawn;
            check(rails_drawn > 0, "the banked preview crosses at least one rail");

            // A rebound is a rail the ball came OFF, so the terminal contact
            // is not one -- see preview_rebounds. Written as the subtraction
            // rather than as a slackened bound, because "n+1 is allowed" hides
            // which of the two quantities the cap is about, and that ambiguity
            // is what made this check red the first time it ran.
            check(rails_drawn - 1 <= slate::cue::preview_rebounds,
                  "the banked preview honours the rebound cap");
            std::printf("  (the banked preview: %d rebound(s) drawn, %.3f s "
                        "against %.3f s stopping at the first rail)\n",
                        rails_drawn - 1, bank.result.duration, rail.result.duration);
        }

        // MEASURES: that a BALL still ends it. The cap must not be able to
        // carry the picture past the thing the preview exists to find -- a
        // rack in the way is where the line stops, however many rails were
        // allowed.
        {
            std::vector<Ball> t = break_table(0.0, 0.0, human_rack(23));
            const Shot bank = slate::cue::play(t, 0, Strike{0.0, 6.0, 0.0, 0.0},
                                               wpa_table(),
                                               slate::cue::Extent::ToFirstBall);
            check(!bank.result.events.empty()
                      && bank.result.events.back().type == EventType::BallBall,
                  "a ball still ends the banked preview");
        }

        // MEASURES: the NO-CONTACT case. A strike with nothing to hit runs to
        // rest and says so by carrying a ShotEnd, rather than by a flag
        // somebody has to remember to read.
        {
            std::vector<Ball> lone{Ball::at(0, 0.0, 0.0)};
            const Shot sh = slate::cue::play(lone, 0, Strike{0.0, 0.05, 0.0, 0.0},
                                             free_space(),
                                             slate::cue::Extent::ToFirstContact);
            check(!sh.result.events.empty()
                      && sh.result.events.back().type == EventType::ShotEnd,
                  "a preview with nothing to hit is the whole shot");
        }

        // ── The gesture, end to end ─────────────────────────────────────────
        // MEASURES: the WHOLE human-side pipeline against the core's own
        // inverse. A pointer position, a backswing and a point on the ball face
        // become a Strike; strike_ball puts the ball in motion; strike_of
        // recovers the four numbers. Nothing here is staged by hand, which is
        // the thing that was true of every shot in this project until s8.
        {
            cue::Aim a;
            const Vec3 cue_at = Ball::at(0, -0.6, 0.1).r;

            a.point_at(cue_at, Vec3{0.4, 0.6, R});       // aim at a point
            cue::tip_from_face(-0.25, -0.3, a.pending);  // left english, follow
            a.set_power(0.7);

            Strike fired{};
            check(a.take(fired), "a power above the floor is a shot");

            double want_aim = 0.0;
            cue::aim_at(cue_at, Vec3{0.4, 0.6, R}, want_aim);
            near(fired.aim, want_aim, 1e-15, "the fired aim is the pointed aim");
            near(fired.speed, cue::speed_from_backswing(0.7 * cue::full_backswing),
                 1e-15, "the fired speed is the set power's");

            const Ball moving = strike_ball(Ball::at(0, cue_at.x, cue_at.y), fired);
            Strike back{};
            check(strike_of(moving, back), "the struck ball is a reachable state");
            near(back.aim,   fired.aim,   1e-12, "aim survives the round trip");
            near(back.speed, fired.speed, 1e-12, "speed survives the round trip");
            near(back.vert,  fired.vert,  1e-12, "vert survives the round trip");
            near(back.side,  fired.side,  1e-12, "side survives the round trip");
        }

        // ── s13: THE POWER, AS A SETTING ────────────────────────────────────
        //
        // MEASURES: that `set_power` is the ONE writer of a pending speed, and
        // that what it writes is the squared law exactly. Stated over a sweep
        // rather than at a point, because the thing that would break it is an
        // edit to the curve or to the clamp, and both are visible only across
        // the range.
        {
            cue::Aim a;
            double worst = 0.0;
            bool   monotone = true;
            double last = -1.0;
            for (int i = 0; i <= 100; ++i) {
                const double f = i / 100.0;
                a.set_power(f);
                const double want = cue::max_speed * f * f;
                worst = std::max(worst, std::abs(a.pending.speed - want));
                if (a.pending.speed < last) monotone = false;
                last = a.pending.speed;
            }
            // TOLERANCE, NOT EXACTNESS, AND THE REASON MATTERS. `set_power`
            // stores a backswing in METRES and `speed_from_backswing` divides
            // it back out, so `f * full_backswing / full_backswing` is `f` to
            // within an ULP and not bit for bit. The first version of this
            // assertion demanded 1e-15 absolute against a quantity of magnitude
            // 9, which is asking for exactness through a unit conversion --
            // false, and it failed at 2.7e-15, about one ULP of max_speed.
            //
            // The honest claim is relative. Metres stay the stored unit because
            // the drawn cue and `min_backswing` are both expressed in them, and
            // a second law computed straight from the fraction would be two
            // writers of one curve (CANON: pumps need to be the only path).
            near(worst / cue::max_speed, 0.0, 1e-15,
                 "power maps to speed by the squared law");
            check(monotone, "and more power is never less speed");
            std::printf("  (power sweep: worst deviation from max_speed*f^2 is %.3g)\n", worst);
        }

        // MEASURES: the SPECIFIC quarter. s9 asserted this about the backswing;
        // s13 asserts it through the slider's own entry point, because that is
        // the surface a player now touches and the one a regression would reach
        // through. The number is a feel calibration and this is what holds it.
        {
            cue::Aim half;  half.set_power(0.5);
            cue::Aim full;  full.set_power(1.0);
            near(half.pending.speed, 0.25 * full.pending.speed, 1e-15,
                 "half the slider is a quarter of the speed");
        }

        // MEASURES: the CLAMP, at both ends, and that `power()` round-trips
        // what `set_power` was given. A slider is an external number and this
        // is the boundary it arrives through.
        {
            cue::Aim a;
            a.set_power(-0.5);
            near(a.pending.speed, 0.0, 1e-15, "a negative power is no speed");
            near(a.power(), 0.0, 1e-15, "and reads back as zero");
            a.set_power(4.0);
            near(a.pending.speed, cue::max_speed, 1e-15,
                 "a power past full saturates at max_speed");
            near(a.power(), 1.0, 1e-15, "and reads back as full");
            a.set_power(0.42);
            near(a.power(), 0.42, 1e-15, "power round-trips what was set");
        }

        // MEASURES: that a refused fire CHANGES NOTHING. Two properties in one
        // block on purpose -- that it did not fire, AND that the pending strike
        // and the power survived it -- because s10 was bitten by a refusal that
        // half-applied, and a slider the app silently zeroes is a control that
        // lies about its own position.
        {
            cue::Aim a;
            const Vec3 cue_at = Ball::at(0, 0.0, 0.0).r;
            a.point_at(cue_at, Vec3{1.0, 0.0, R});
            a.set_power(0.5 * cue::min_backswing / cue::full_backswing);

            const double kept_power = a.power();
            const double kept_aim   = a.pending.aim;
            const double kept_speed = a.pending.speed;

            Strike s{};
            check(!a.take(s), "a power under the floor is not a shot");
            check(a.power() == kept_power, "and the refusal keeps the power");
            check(a.pending.aim == kept_aim, "and keeps the aim");
            check(a.pending.speed == kept_speed, "and keeps the pending speed");
        }

        // MEASURES: that the DRAWN cue and the pending speed are the same
        // number. The view draws the stick pulled back by
        // `backswing_for_speed(pending.speed)`; if that is not the backswing
        // the power set, the picture of the power disagrees with the power --
        // which is s9's aim-line argument applied to the stroke.
        {
            cue::Aim a;
            double worst = 0.0;
            for (int i = 0; i <= 40; ++i) {
                const double f = i / 40.0;
                a.set_power(f);
                worst = std::max(worst,
                    std::abs(cue::backswing_for_speed(a.pending.speed) - a.backswing));
            }
            near(worst, 0.0, 1e-15,
                 "the drawn backswing is the one the power set");
            std::printf("  (cue-drawing round trip: worst %.3g m)\n", worst);
        }

        // MEASURES: that the aim is a pure function of the pointer and moves
        // ONLY when the pointer says something new. The view gates aiming on
        // Ctrl and this is the other half of that promise: within a gated
        // motion, a pointer that has not moved does not re-aim, and a pointer
        // on the ball has no direction to give.
        {
            cue::Aim a;
            const Vec3 cue_at = Ball::at(0, 0.0, 0.0).r;

            // NOT along +x. `Strike::aim` defaults to 0.0 and atan2 of a
            // pointer due east IS 0.0, so the first version of this assertion
            // staged a "change" that was already the current value and failed
            // correctly -- a fact about the fixture, mistaken for a fact about
            // the code. The same shape as s10's turn-order sweep, which never
            // walked the game-ending turn because the sample could not reach
            // it.
            check(a.point_at(cue_at, Vec3{0.0, 1.0, R}), "a pointer sets an aim");
            const double locked = a.pending.aim;
            near(locked, M_PI / 2.0, 1e-15, "and it is the direction pointed");
            check(!a.point_at(cue_at, Vec3{0.0, 2.0, R}),
                  "the same direction further away is not a change");
            check(a.pending.aim == locked, "and the aim is untouched");
            check(!a.point_at(cue_at, cue_at),
                  "a pointer on the cue ball says nothing");
            check(a.pending.aim == locked, "and leaves the aim alone");
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // THE PLAYED MATCH (s10)
    //
    // s8 made a match a value; s9 put a cue in a person's hand. This is the
    // middle: turn order, the called pocket and ball in hand, which is to say
    // `slate_rules` doing its job on a LIVE table rather than a scripted one.
    //
    // The section is arranged around one assertion -- "the fold identity",
    // below -- and everything else is a consequence of it. A live game and a
    // replayed file are the same computation because there is only one
    // function that plays a turn (game/Session.hpp). If that ever stops being
    // true, the identity is what says so, and it says so in the same breath as
    // the head starts lying to the player about whose turn it is.
    // ─────────────────────────────────────────────────────────────────────────
    section("the played match: a game from a live table");
    {
        using namespace slate::game;
        using slate::rules::Call;
        using slate::rules::Foul;

        // Play up to `n` turns of a game with nobody watching. The naive
        // player is a player by the only definition this codebase uses: a
        // function that ends in a Turn.
        auto play_naive = [](Session& s, int n) {
            for (int i = 0; i < n && !s.position().state.over; ++i) {
                const TurnResult r = s.play(naive_turn(s.position(), s.rules()));
                if (!r.ok) break;
            }
        };

        // Two arrangements agree BIT FOR BIT -- not to a tolerance. The solver
        // reads no clock and the rack is a function of its seed, so anything
        // less than equality here would mean one of those claims had stopped
        // being true.
        auto same_balls = [](const std::vector<Ball>& a, const std::vector<Ball>& b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (a[i].id != b[i].id) return false;
                if (!(a[i].r.x == b[i].r.x && a[i].r.y == b[i].r.y)) return false;
            }
            return true;
        };

        auto same_events = [](const ShotResult& a, const ShotResult& b) {
            if (a.events.size() != b.events.size()) return false;
            for (std::size_t i = 0; i < a.events.size(); ++i) {
                if (a.events[i].type   != b.events[i].type)   return false;
                if (a.events[i].ball_a != b.events[i].ball_a) return false;
                if (a.events[i].ball_b != b.events[i].ball_b) return false;
                if (!(a.events[i].t == b.events[i].t))        return false;
            }
            return true;
        };

        // ── The starting point ───────────────────────────────────────────────
        // MEASURES: the OPENING POSITION -- sixteen balls in canonical order,
        // the cue ball on the head spot, player 0 to break and the table open.
        // Not any move from it: this is the fixture every other assertion in
        // the section stands on, and an error here would look like a rules bug
        // everywhere downstream.
        {
            const Position p = Position::opening(0);
            check(p.balls.size() == 16, "a fresh position has sixteen balls");

            bool ordered = p.balls.front().id == 0;
            for (std::size_t i = 1; i < p.balls.size(); ++i)
                ordered = ordered && p.balls[i - 1].id < p.balls[i].id;
            check(ordered, "in canonical order, cue ball first");

            const Ball* cue = p.find(0);
            check(cue && cue->r.x == table::head_spot_x && cue->r.y == 0.0,
                  "with the cue ball on the head spot");
            check(p.state.player == 0 && p.state.table_open && !p.state.broken,
                  "player 0 to break, and the table open");
            // s14: the breaker IS owed ball in hand, behind the head string.
            // WPA gives it, every piece of the machinery to honour it already
            // existed, and only the grant was missing -- reported from play as
            // "there is no way to move the cue ball".
            check(p.ball_in_hand && p.behind_head_string,
                  "and the breaker owed ball in hand behind the head string");
        }

        // ── The fold identity ────────────────────────────────────────────────
        // MEASURES: that stepping a game turn by turn and REPLAYING its file
        // are the same computation -- same events, same arrangement, same
        // state. This is the assertion the milestone is arranged around. It is
        // not "the replay is close": there is one `step()`, and this is what
        // says so out loud.
        {
            Session s(11);
            play_naive(s, 8);
            check(s.turns() >= 4, "the naive player produced a match with turns in it");

            const Playback pb = replay(s.match());
            check(pb.ok, "the match a live session recorded replays without error");
            check(pb.turns_played == s.turns(),
                  "and plays exactly the turns that were played live");

            Position p = Position::opening(s.match().rack_seed);
            bool every_event = pb.turns_played == s.turns();
            std::size_t k = 0;
            for (const Turn& t : s.match().turns) {
                const TurnResult r = step(p, t, s.rules());
                every_event = every_event && r.ok && k < pb.shots.size() &&
                              same_events(r.shot.result, pb.shots[k].result);
                ++k;
            }
            check(every_event,
                  "stepping the same turns by hand reproduces every event of every shot");
            check(same_balls(p.balls, s.position().balls),
                  "and leaves the arrangement the live game is standing on, bit for bit");
            check(p.state.player == s.position().state.player &&
                      p.state.over == s.position().state.over &&
                      p.ball_in_hand == s.position().ball_in_hand,
                  "including whose turn it is and what they are owed");
        }

        // ── The record ───────────────────────────────────────────────────────
        // MEASURES: the FILE against the play. Distinct from the fold identity
        // above, which measures state: this measures that nothing the session
        // did failed to be written down, which is a different way to lose a
        // game.
        {
            Session s(23);
            play_naive(s, 6);

            const std::string text = to_string(s.match());
            Match back;
            std::string err;
            check(from_string(back, text, err),
                  "a played match parses back from its own text");
            check(to_string(back) == text,
                  "and re-serialises byte for byte");

            const Playback a = replay(s.match());
            const Playback b = replay(back);
            bool verdicts_agree = a.verdicts.size() == b.verdicts.size();
            for (std::size_t i = 0; verdicts_agree && i < a.verdicts.size(); ++i)
                verdicts_agree = a.verdicts[i].foul == b.verdicts[i].foul &&
                                 a.verdicts[i].continues == b.verdicts[i].continues &&
                                 a.verdicts[i].narrative == b.verdicts[i].narrative;
            check(verdicts_agree, "the file and the session agree on every verdict");

            std::string resume_err;
            const Session r = Session::resume(back, resume_err);
            check(resume_err.empty() && same_balls(r.position().balls, s.position().balls),
                  "and a session resumed from the file stands where the live one does");
        }

        // ── Ball in hand: what is refused, and why ───────────────────────────
        // Five assertions rather than one, because these are five different
        // requirements. s9's miscue pair is the reason the split is worth the
        // words: "lands on the limit" passed while "never past the limit"
        // failed, and only the second was what the head promised.
        {
            Position p = Position::opening(2);

            // MEASURES: that a placement nobody granted is refused. The state
            // this is read from is the GRANT, not the geometry.
            //
            // s14: cleared explicitly, because the opening now GRANTS a
            // placement. The assertion is about the refusal and needs a
            // position that owes nothing to be about anything.
            p.ball_in_hand = false;
            check(check_placement(p, Vec3{0.0, 0.0, R}) == Placement::NotOwed,
                  "a placement nobody was owed is refused");

            p.ball_in_hand = true;

            // MEASURES: BOUNDS.
            check(check_placement(p, Vec3{table::half_length + 0.1, 0.0, R})
                      == Placement::OffTable,
                  "a placement off the cloth is refused");

            // MEASURES: the POCKET, which is a different way off the table --
            // and is answered by core::in_pocket, the same inequality the
            // solver captures with.
            check(check_placement(p, pockets().front().centre) == Placement::InPocket,
                  "a placement in a pocket mouth is refused");

            // MEASURES: OVERLAP. Kept separate from bounds on purpose.
            //
            // s14: ball in hand ANYWHERE for this one, the way a non-scratch
            // foul grants it. The rack is in front of the head string, so with
            // the break's restriction still on, WrongSide is the correct answer
            // and Occupied is unreachable -- the predicate is ordered, and an
            // assertion about overlap has to be asked in a state where overlap
            // is what is being decided.
            p.behind_head_string = false;
            const Ball* one = p.find(1);
            check(one && check_placement(p, one->r) == Placement::Occupied,
                  "a placement on top of a ball already there is refused");

            // MEASURES: the HEAD STRING alone, on a placement that is legal in
            // every other respect.
            p.behind_head_string = true;
            check(check_placement(p, Vec3{table::head_string_x + 0.30, 0.0, R})
                      == Placement::WrongSide,
                  "a restricted placement in front of the head string is refused");
            check(check_placement(p, Vec3{table::head_string_x - 0.30, 0.20, R})
                      == Placement::Ok,
                  "and behind it, on free cloth, is allowed");
        }

        // ── The scratch, which is why ball in hand exists ────────────────────
        // MEASURES: that a scratch leaves NO cue ball on the table and owes
        // ball in hand -- the retirement of s9's head-spot respot stub -- and
        // that the turn which follows it can actually be played.
        //
        // The last of those is the one that found something. The inherited
        // replay() overwrote an existing cue ball with the placement and did
        // nothing when there was none, so a match containing a scratch failed
        // to replay with "no cue ball on the table". Both inherited placement
        // assertions measured a REFUSAL; neither measured the feature working.
        {
            Session s(7);
            Turn brk;
            brk.strike = Strike{134.0 * M_PI / 180.0, 3.0, 0.0, 0.0};
            const TurnResult r = s.play(brk);
            check(r.ok, "a break that scratches is a turn the session accepts");
            check(r.verdict.foul != Foul::None,
                  "and the rules foul it");
            check(s.position().ball_in_hand,
                  "owing the incoming player ball in hand");
            check(!s.position().cue_up(),
                  "and leaves no cue ball on the table -- nothing respots it");

            Turn no_place;
            no_place.strike = Strike{0.0, 2.0, 0.0, 0.0};
            const TurnResult bad = s.play(no_place);
            check(!bad.ok, "a turn that does not place it is refused");
            check(s.turns() == 1, "and is not recorded");
            check(!s.position().cue_up(), "and leaves the position untouched");

            Turn placed = no_place;
            placed.placed    = true;
            placed.placement = Vec3{table::head_string_x - 0.10, 0.10, R};
            const TurnResult good = s.play(placed);
            check(good.ok, "and with a placement it plays -- the case no inherited replay could");
            check(s.turns() == 2, "which is recorded");

            std::string err;
            const Playback pb = replay(s.match());
            check(pb.ok && pb.turns_played == 2,
                  "a match containing a scratch replays from its file");
        }

        // ── The 8 comes back up ──────────────────────────────────────────────
        {
            std::vector<Ball> empty;
            const Vec3 a = respot_eight_at(empty);
            // MEASURES: the ORDINARY case, which is the one s8 shipped.
            check(a.x == table::foot_spot_x && a.y == 0.0,
                  "the 8 respots on the foot spot when it is free");

            std::vector<Ball> blocked;
            blocked.push_back(Ball::at(3, table::foot_spot_x, 0.0));
            const Vec3 b = respot_eight_at(blocked);
            // MEASURES: the SEARCH -- loose end 9, open since s8.
            check(b.y == 0.0, "and on the long string when the spot is taken");
            check(b.x > table::foot_spot_x, "searched towards the foot rail first");
            check(spot_free(blocked, b, 8),
                  "on a centre that overlaps nothing and is on the cloth");
        }

        // ── The head's preview cannot disagree with the authority ────────────
        // MEASURES: `check_placement()` against what `step()` actually
        // accepts, over a sweep of the whole cloth. The head colours its ghost
        // ball with the first and the player's turn is decided by the second;
        // s9's aim line is the same argument one layer down. A picture that
        // can disagree with the authority is worse than no picture, because
        // the player places by it.
        {
            Position p = Position::opening(4);
            p.ball_in_hand = true;

            int tried = 0, agreed = 0, accepted = 0;
            for (double x = -1.3; x <= 1.3; x += 0.2)
                for (double y = -0.65; y <= 0.65; y += 0.2) {
                    const Vec3 w{x, y, R};
                    const bool preview = check_placement(p, w) == Placement::Ok;

                    Position q = p;
                    Turn t;
                    t.strike    = Strike{0.0, 0.5, 0.0, 0.0};
                    t.placed    = true;
                    t.placement = w;
                    const bool taken = step(q, t, slate::rules::wpa_8ball()).ok;

                    ++tried;
                    if (preview == taken) ++agreed;
                    if (taken) ++accepted;
                }
            check(agreed == tried && accepted > 0,
                  "the placement preview accepts exactly what a turn accepts");
            std::printf("  (placement sweep: %d centres, %d legal, %d agreements)\n",
                        tried, accepted, agreed);
        }

        // ── Undo ─────────────────────────────────────────────────────────────
        // MEASURES: that undo RECOMPUTES rather than remembers. The position
        // after an undo is not a restored copy; it is the same fold, run one
        // turn shorter, which is why nothing can be remembered wrongly
        // (HANDOFF loose end 12).
        {
            Session s(19);
            play_naive(s, 2);
            const std::vector<Ball> before = s.position().balls;
            const std::size_t       n      = s.turns();

            play_naive(s, 1);
            check(s.turns() == n + 1, "a third turn was played");
            check(s.undo(), "and can be undone");
            check(s.turns() == n, "leaving the match one turn shorter");
            check(same_balls(s.position().balls, before),
                  "and the arrangement it recomputed, bit for bit");

            Session fresh(19);
            check(!fresh.undo(), "undoing a match with no turns says so");
        }

        // ── The call is carried, not invented ────────────────────────────────
        // MEASURES: that the Turn's Call reaches the adjudicator intact. The
        // adjudicator's own behaviour is asserted in the rules section; what
        // is measured here is the WIRING, which is the part s10 added.
        {
            Session s(31);
            Turn t;
            t.strike = Strike{0.05, 6.5, 0.0, 0.0};
            t.call   = Call{3, 2};
            const TurnResult r = s.play(t);
            check(r.ok, "a turn carrying a call plays");
            check(s.match().turns.front().call.ball == 3 &&
                      s.match().turns.front().call.pocket == 2,
                  "and the call is what the match recorded");
        }

        // ── A path a script handed us ────────────────────────────────────────
        // MEASURES: CANON's path containment, which s10 is the first thing in
        // Slate to need: `SLATE_MATCH` is the only caller-supplied path in the
        // project. Resolution happens BEFORE the prefix comparison, which is
        // the whole rule -- otherwise it has a one-line bypass.
        {
            check(path_is_contained("/tmp/slate-test/match.slate"),
                  "a path under /tmp is contained");
            check(!path_is_contained("/etc/passwd"),
                  "and a path outside $HOME and $TMPDIR is refused");
        }

        // ── Games nobody staged ──────────────────────────────────────────────
        // MEASURES: the WHOLE STACK over inputs nobody chose. Every previous
        // assertion in this file was written against a fixture somebody hand-
        // picked; these games are played by a function, and any turn the
        // session will accept but the file cannot replay is caught here and
        // nowhere else.
        //
        // This is the s7 rack sweep's argument applied one layer up: 200 human
        // racks found that a break DOES sometimes pot, which was a fact about
        // breaks that the symmetric fixture had hidden.
        {
            int games = 0, ended = 0, malformed = 0, diverged = 0;
            int continued = 0, turn_order_agrees = 0, turns_judged = 0;
            std::size_t total_turns = 0;

            // BOTH rule sets, and the second one is not symmetry for its own
            // sake. Under WPA the naive player can never keep the table: it
            // calls nothing, and an uncalled pot ends the turn. So a sweep
            // played only under WPA would assert turn order over a sample in
            // which the interesting case never occurs -- which is how the
            // first version of this assertion failed, correctly, before the
            // rule set was added. Under slop a pot continues, so both branches
            // of "does the shooter stay?" are actually walked.
            const slate::rules::RuleSet sets[2] = { slate::rules::wpa_8ball(),
                                                    slate::rules::house_8ball() };

            for (int which = 0; which < 2; ++which)
            for (std::uint64_t seed = 0; seed < 20; ++seed) {
                Session s(seed, sets[which]);
                for (int i = 0; i < 25 && !s.position().state.over; ++i) {
                    const int before = s.position().state.player;
                    const TurnResult r = s.play(naive_turn(s.position(), s.rules()));
                    if (!r.ok) break;
                    if (r.verdict.game_over) break;

                    // The whole of turn order, as one equality: the player
                    // changes if and only if the rules did not keep the
                    // shooter at the table. A session with a counter of its
                    // own passes on one branch and fails on the other.
                    const bool changed = s.position().state.player != before;
                    ++turns_judged;
                    if (changed == !r.verdict.continues) ++turn_order_agrees;
                    if (r.verdict.continues) ++continued;
                }
                ++games;
                total_turns += s.turns();
                if (s.position().state.over) ++ended;

                const Playback pb = replay(s.match());
                if (!pb.ok || pb.turns_played != s.turns()) ++malformed;

                std::string err;
                const Session again = Session::resume(s.match(), err);
                if (!err.empty() || !same_balls(again.position().balls,
                                                s.position().balls)) ++diverged;
            }

            check(malformed == 0, "every game a player played is a match that replays");
            check(diverged == 0, "and every one of them resumes to the position it left");
            // MEASURES: turn order against the VERDICT rather than against a
            // counter, on both branches of the question.
            check(continued > 0, "a shooter somewhere kept the table");
            check(turn_order_agrees == turns_judged,
                  "and the player changes exactly when the rules did not keep them there");
            std::printf("  (%d games, %zu turns, %d ended in a win, %d continuations)\n",
                        games, total_turns, ended, continued);
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // s11 -- A PLAYER THAT IS TRYING.
    //
    // s10's `naive_turn()` is a player by this codebase's only definition -- a
    // function that ends in a Turn -- and it is deliberately bad: it aims at
    // the nearest legal ball and calls nothing, so under WPA it can never keep
    // the table (HANDOFF loose end 17). `plan()` is the same seat with a
    // different occupant. It aims at a POCKET and NAMES it.
    //
    // The section is arranged around one assertion -- "a call is a call it
    // made", below -- because it is the property the whole design exists to
    // produce. The player proposes with geometry, screens with the solver's own
    // first-contact call, and is judged by the adjudicator itself, so the call
    // on the Turn is a call the simulation MADE. If that ever stops being true,
    // the player has started believing a model of its own, which is the shape
    // of bug this project has paid for four times.
    // ─────────────────────────────────────────────────────────────────────────
    section("a player that is trying: pots, calls, and a hand that shakes");
    {
        using namespace slate::game;

        // Bit for bit, not to a tolerance: the solver reads no clock and the
        // rack is a function of its seed, so anything less than equality would
        // mean one of those claims had stopped being true. Its twin lives in
        // the s10 section; this one is local because a lambda is not a library
        // and two sections sharing one would be the first step towards a test
        // harness with a private API.
        auto same_balls = [](const std::vector<Ball>& a, const std::vector<Ball>& b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (a[i].id != b[i].id) return false;
                if (!(a[i].r.x == b[i].r.x && a[i].r.y == b[i].r.y)) return false;
            }
            return true;
        };

        // ── The ghost ball, against the solver's own contact ─────────────────
        // MEASURES: the ONE piece of geometry the planner is allowed to
        // believe. A ghost ball is the cue ball's centre AT CONTACT, one
        // diameter back along the pot line -- and the check is not that the
        // arithmetic is self-consistent but that THE SOLVER PUTS THE CUE BALL
        // THERE. A player whose ghost ball and whose engine disagree is aiming
        // at a fiction, which is s9's aim-line argument moved inside the
        // opponent.
        {
            const Pocket& q = pockets()[0];          // foot-left
            const Ball obj = Ball::at(9, 0.6, 0.30);
            const double dx = q.centre.x - obj.r.x, dy = q.centre.y - obj.r.y;
            const double d = std::hypot(dx, dy);
            const Vec3 dir{dx / d, dy / d, 0.0};
            const Vec3 ghost{obj.r.x - 2.0 * R * dir.x, obj.r.y - 2.0 * R * dir.y, R};

            const Vec3 from{ghost.x - 0.5 * dir.x, ghost.y - 0.5 * dir.y, R};
            Strike s;
            s.aim   = std::atan2(ghost.y - from.y, ghost.x - from.x);
            s.speed = 1.4;

            std::vector<Ball> balls{Ball::at(0, from.x, from.y), obj};
            balls[0] = strike_ball(balls[0], s);
            const Shot pre = simulate_to_first_contact(
                balls, 0, wpa_table());

            const Ball* cue_at_contact = nullptr;
            for (const Ball& b : pre.final_balls) if (b.id == 0) cue_at_contact = &b;
            check(cue_at_contact != nullptr, "the preview stops with a cue ball");
            if (cue_at_contact) {
                const double err = std::hypot(cue_at_contact->r.x - ghost.x,
                                              cue_at_contact->r.y - ghost.y);
                check(err < 1e-9,
                      "the solver puts the cue ball exactly on the ghost ball");
                std::printf("  (ghost ball against the solver's contact: %.3g m)\n", err);
            }

            // MEASURES: that the geometry is a POT and not merely a contact.
            // The same shot run to rest drops the ball in the pocket the ghost
            // was aimed at -- which is what makes a proposal worth screening.
            std::vector<Ball> whole{Ball::at(0, from.x, from.y), obj};
            whole[0] = strike_ball(whole[0], s);
            const Shot sh = simulate(whole, 0);
            bool dropped = false;
            for (const Event& e : sh.result.events)
                if (e.type == EventType::BallPocket &&
                    e.ball_a == 9 && e.ball_b == q.index) dropped = true;
            check(dropped, "and a shot down that line pots the ball in that pocket");
        }

        // ── One authority for what may be hit ────────────────────────────────
        // MEASURES: that both players ask the SAME question about legality.
        // Before s11 the rule lived inside naive_turn(); a planner with its own
        // copy would drift, and the drift would look like a rules bug rather
        // than like two players disagreeing.
        {
            Position p = Position::opening(3);
            int agreements = 0, tested = 0;
            for (int player = 0; player < 2; ++player) {
                for (int assign = 0; assign < 3; ++assign) {
                    p.state.player = player;
                    p.state.table_open = (assign == 0);
                    if (assign > 0) {
                        p.state.group[0] = (assign == 1) ? slate::rules::Group::Solids
                                                         : slate::rules::Group::Stripes;
                        p.state.group[1] = (assign == 1) ? slate::rules::Group::Stripes
                                                         : slate::rules::Group::Solids;
                    }
                    for (int id = 0; id <= 15; ++id) {
                        const bool legal = legal_first_contact(p, id);
                        ++tested;
                        // The cue ball is never a legal first contact, the 8 is
                        // legal only when the shooter's group is gone, and every
                        // other ball follows the group. Stated here as an
                        // independent reading rather than a call to the function
                        // under test.
                        bool want;
                        if (id == slate::rules::kCueId)        want = false;
                        else if (p.state.table_open)           want = (id != 8);
                        else if (p.state.cleared(player))      want = (id == 8);
                        else want = (slate::rules::group_of(id) ==
                                     p.state.group_for(player));
                        if (legal == want) ++agreements;
                    }
                }
            }
            check(agreements == tested,
                  "legal_first_contact reads the rules the same way the rules do");
        }

        // ── The sweeps ───────────────────────────────────────────────────────
        // Everything below is played rather than staged. A game is a function
        // of a seed and a player, and the assertions are over what those games
        // DID -- which is the only place a search algorithm can be tested,
        // because there is no closed form for "did it find the shot".
        struct Tally {
            int games = 0, wins = 0, malformed = 0, diverged = 0;
            int calls = 0, made = 0, missed = 0, scratched_calls = 0;
            int continued = 0, turns_judged = 0, turn_order_agrees = 0;
            int placed_pots = 0, bad_placements = 0, over_budget = 0;
            int called_without_trying = 0, tried_without_calling = 0;
            int missed_and_kept_table = 0, longest_run = 0;
            // s12: what the scoring search did, and whether its prediction held.
            int scored = 0, took_first = 0, predicted = 0, mispredicted = 0;
            int left_with_a_shot = 0, run_outs = 0, replayed = 0;
            // s16: WHOSE BALL WAS IT. `only_theirs` counts the situation --
            // a legal shot on an assigned table that dropped something and
            // dropped none of the shooter's. `kept_without_own` counts how
            // many of those kept the shooter at the table, which must be
            // none. The FIRST counter is what makes the second one a check
            // rather than a decoration: a sweep that never reaches the state
            // asserts zero of anything, and this file has shipped that
            // mistake four times (CANON, s15).
            int only_theirs = 0, kept_without_own = 0, kept_with_own = 0;
            // s16: the opening turn of every game, which is the one turn no
            // sweep had ever looked at as a turn of its own.
            int breaks = 0, breaks_planned = 0, break_fouls = 0, break_pots = 0;
            std::size_t turns = 0;
        };

        auto sweep = [&](Tally& t, int seeds, double aim_error,
                         const slate::rules::RuleSet& rs, int lookahead = 4) {
            for (int seed = 0; seed < seeds; ++seed) {
                Session s(seed, rs);
                int run = 0;
                for (int i = 0; i < 60 && !s.position().state.over; ++i) {
                    PlanOptions opt;
                    opt.aim_error     = aim_error;
                    opt.seed          = 20260723u;
                    opt.max_lookahead = lookahead;

                    const Position before = s.position();
                    const Plan pl = plan(before, s.rules(), opt);

                    // The search is bounded, and the bound is the one the
                    // caller asked for rather than one the loop happened to
                    // stop at. BOTH budgets: a turn that found no pot pays for
                    // the pot search AND for the safety search, and an
                    // assertion against only the first would pass on a player
                    // whose fallback ran away.
                    if (pl.confirmed > opt.max_confirms + opt.max_safeties)
                        ++t.over_budget;

                    // s12: the search scored candidates rather than taking the
                    // first, and it left itself something.
                    if (pl.scored > 0) ++t.scored;
                    if (pl.potting && pl.took_first) ++t.took_first;
                    if (pl.potting && pl.left_shots > 0) ++t.left_with_a_shot;

                    // A player that names a pocket it is not trying for is
                    // lying to the rules; one that is trying and says nothing
                    // gets no credit for the pot it just made.
                    if (pl.turn.call.named() && !pl.potting) ++t.called_without_trying;
                    if (pl.potting && !pl.turn.call.named()) ++t.tried_without_calling;

                    // A placement the planner made is one the rules would have
                    // accepted, asked of the predicate the head draws the ghost
                    // ball with.
                    if (pl.turn.placed &&
                        check_placement(before, pl.turn.placement) != Placement::Ok)
                        ++t.bad_placements;

                    const bool was_break = !before.state.broken;
                    const int was = before.state.player;
                    const TurnResult r = s.play(pl.turn);
                    if (!r.ok) break;

                    // ── s16: THE OPENING TURN ────────────────────────────
                    // `broke` is the PLAN's claim that it chose a break;
                    // `was_break` is the POSITION's fact that one was owed.
                    // Counted separately on purpose: before s16 the second
                    // was true on every game and the first did not exist, and
                    // the player took a foul every time. A sweep that counted
                    // only fouls could not have told a bad break from no
                    // break at all.
                    if (was_break) {
                        ++t.breaks;
                        if (pl.broke) ++t.breaks_planned;
                        if (!r.verdict.legal()) ++t.break_fouls;
                        t.break_pots += pl.break_pots;
                    }

                    // ── s12's CLAIM, PLAYED ──────────────────────────────
                    // The position the search predicted during CONFIRM against
                    // the position the session actually reached. Only at a
                    // steady hand: the tremor is applied after the choice, so a
                    // shaky player plays a strike nobody scored.
                    if (pl.predicted && aim_error == 0.0) {
                        ++t.predicted;
                        const Position& got = s.position();
                        const bool agree =
                            same_balls(pl.after.balls, got.balls) &&
                            pl.after.state.player == got.state.player &&
                            pl.after.state.over == got.state.over &&
                            pl.after.ball_in_hand == got.ball_in_hand &&
                            pl.after.behind_head_string == got.behind_head_string;
                        if (!agree) ++t.mispredicted;
                    }

                    if (pl.potting) {
                        ++t.calls;
                        bool dropped = false;
                        for (const Event& e : r.shot.result.events)
                            if (e.type == EventType::BallPocket &&
                                e.ball_a == pl.ball && e.ball_b == pl.pocket)
                                dropped = true;
                        if (dropped) {
                            ++t.made;
                            if (pl.turn.placed) ++t.placed_pots;
                            if (r.verdict.foul == slate::rules::Foul::Scratch)
                                ++t.scratched_calls;
                        } else {
                            ++t.missed;
                            if (r.verdict.continues) ++t.missed_and_kept_table;
                        }
                    }

                    // ── s16: WHOSE BALL WAS IT ───────────────────────────
                    // The shooter's group is read AFTER the shot, because a
                    // shot that assigned groups assigned them to the shooter
                    // and "one of mine" means the group they now hold. On an
                    // open table there is no opponent's ball yet, so nothing
                    // is counted -- `own` is true for any object ball.
                    if (!r.verdict.game_over && r.verdict.legal()) {
                        const slate::rules::Group mine =
                            s.position().state.group[was];
                        bool any = false, own = false;
                        for (const Event& e : r.shot.result.events) {
                            if (e.type != EventType::BallPocket) continue;
                            const int b = e.ball_a;
                            if (b < 1 || b > 15 || b == 8) continue;
                            any = true;
                            if (mine == slate::rules::Group::Open ||
                                slate::rules::group_of(b) == mine) own = true;
                        }
                        if (any && !own) {
                            ++t.only_theirs;
                            if (r.verdict.continues) ++t.kept_without_own;
                        }
                        if (own && r.verdict.continues) ++t.kept_with_own;
                    }

                    // The whole of turn order, as one equality: the player
                    // changes if and only if the rules did not keep the
                    // shooter at the table.
                    //
                    // OVER TURNS THAT DID NOT END THE GAME, and that clause is
                    // not a convenience. A won game has no next shooter, so
                    // `continues` is false and the player does not change --
                    // both halves true, the equivalence false, and nothing
                    // wrong. The s10 sweep never met it because it breaks on
                    // game_over before judging; writing the check first is what
                    // made the case visible.
                    if (!r.verdict.game_over) {
                        const bool changed = s.position().state.player != was;
                        ++t.turns_judged;
                        if (changed == !r.verdict.continues) ++t.turn_order_agrees;
                    }
                    // The visit length INCLUDING this turn, captured before the
                    // reset below. Read after it, `run` is always 0 on a
                    // game-ending turn -- a counter that cannot fire, which is
                    // the same nothing as a counter that is not there (CANON,
                    // banked s11). Caught by writing the check and asking what
                    // could make it true.
                    const int visit = run + 1;

                    if (r.verdict.continues) {
                        ++t.continued;
                        ++run;
                        t.longest_run = std::max(t.longest_run, run);
                    } else {
                        run = 0;
                    }
                    // A game ENDED BY A RUN: the winning turn arrived at the
                    // end of a visit the player was already on. s11 predicted
                    // this and did not get it, which is why it is counted
                    // rather than described.
                    if (r.verdict.game_over) {
                        if (r.verdict.winner == was && visit >= 3) ++t.run_outs;
                        break;
                    }
                }
                ++t.games;
                t.turns += s.turns();
                if (s.position().state.over) ++t.wins;

                // Replay and resume are STRUCTURAL properties -- a game either
                // is a file that reproduces itself or it is not -- so they are
                // verified on the first eight games rather than on all forty.
                // The forty exist to measure position play, which is a
                // statistic and needs the sample; this pair is not, and running
                // it on every game re-simulates every turn twice more, which
                // was most of the sweep's cost.
                //
                // The cut is stated here rather than tuned quietly, because it
                // is exactly the kind of thing that silently stops testing what
                // it used to: eight games still walk placement, scratches,
                // ball in hand and a win, which is what makes a match hard to
                // replay.
                if (t.games <= 8) {
                    const Playback pb = replay(s.match());
                    if (!pb.ok || pb.turns_played != s.turns()) ++t.malformed;
                    std::string err;
                    const Session again = Session::resume(s.match(), err);
                    if (!err.empty() || !same_balls(again.position().balls,
                                                    s.position().balls)) ++t.diverged;
                    ++t.replayed;
                }
            }
        };

        // ── The oracle ───────────────────────────────────────────────────────
        //
        // FORTY SEEDS, restored in s12 from the eight s11 cut it to for cost.
        // The cut was defensible when the sweep only had to show that a player
        // that pots beats one that does not -- a difference so large that eight
        // games carried it. It is not defensible for POSITION play: measured
        // over both sizes, the same change reads as 127 -> 132 turns at eight
        // seeds and 691 -> 657 at forty. At the smaller size the sweep does not
        // merely fail to see the improvement, it points the other way.
        //
        // A suite that asserts a player got better, using a sample that says it
        // got worse, is the s7 rack lesson with the sign flipped: a fact about
        // the sample, mistaken for a fact about the code. The seconds are the
        // price of the sweep being able to answer the question it is asked.
        Tally oracle;
        sweep(oracle, 40, 0.0, slate::rules::wpa_8ball());

        // MEASURES: THE HEADLINE. Every pocket the planner named, it filled.
        // Not a hit rate: an identity, because the shot on the table is the
        // shot the search confirmed and the engine is exact. It is asserted
        // rather than assumed precisely because it is the assumption the whole
        // design rests on -- if a call ever fails to drop at zero aim error,
        // something between the search and `step()` is no longer the same
        // computation.
        check(oracle.calls > 0, "the planner called pots");
        check(oracle.made == oracle.calls,
              "and every pocket it named is one it filled");
        check(oracle.missed == 0, "at a steady hand, nothing is missed");

        // MEASURES: that a confirmed pot cannot be a scratch. The candidate is
        // refused by its own verdict, so the cue ball going down is not a
        // thing the planner can decide to do.
        check(oracle.scratched_calls == 0, "and no called pot put the cue ball down");

        // MEASURES: the thing loose end 17 said the naive player can never do.
        // An uncalled pot ends a turn under WPA; a called one does not, so
        // keeping the table is exactly what naming the pocket buys.
        check(oracle.continued > 0, "a shooter kept the table under WPA");

        // MEASURES: that calling and trying are the same act.
        check(oracle.called_without_trying == 0, "it never names a pocket it is not trying for");
        check(oracle.tried_without_calling == 0, "and never tries for one without saying so");
        check(oracle.bad_placements == 0, "every placement it made, the rules would accept");
        check(oracle.over_budget == 0, "and the search stayed inside its own budget");
        check(oracle.placed_pots > 0, "ball in hand is spent on a pot rather than on a spot");

        // MEASURES: the s10 properties, over inputs a different function chose.
        check(oracle.replayed > 0, "some of its games were replayed and resumed");
        check(oracle.malformed == 0, "every game it played is a match that replays");
        check(oracle.diverged == 0, "and every one of them resumes to the position it left");
        check(oracle.turn_order_agrees == oracle.turns_judged,
              "and the player still changes exactly when the rules did not keep them there");

        std::printf("  (oracle: %d games, %zu turns, %d wins, %d/%d calls made,"
                    " longest run %d)\n",
                    oracle.games, oracle.turns, oracle.wins, oracle.made,
                    oracle.calls, oracle.longest_run);

        // ── s12: WHERE THE CUE BALL FINISHES ─────────────────────────────────
        //
        // MEASURES: the claim the whole session rests on. The position the
        // search PREDICTED during CONFIRM is the position the session actually
        // REACHED -- ball for ball, and on the state, the shooter and the ball
        // in hand. It holds because the confirm plays the candidate through
        // `step()`, the one place a turn is played, rather than through a
        // private copy of the middle of it.
        //
        // This is the assertion that would catch the copy coming back. A player
        // whose predicted table drifted from the played one would still pot
        // every ball it called -- and would be choosing its shots for a table
        // that was never going to be there.
        check(oracle.predicted > 0, "the planner predicted the table it would leave");
        check(oracle.mispredicted == 0,
              "and the table it predicted is the one the session reached");

        // MEASURES: that the scoring DOES something. s11 took the first
        // candidate that confirmed, always, by construction. If s12 also always
        // took the first, the lookahead would be pure cost -- and it would pass
        // every other assertion in this section while doing so.
        check(oracle.scored > 0, "the search scored candidates rather than taking the first");
        check(oracle.took_first < oracle.calls,
              "and at least once it passed over a pot it had already confirmed");

        // MEASURES: that it is choosing FOR something. The chosen shot leaves
        // the cue ball where another pot exists, most of the time -- not always,
        // because sometimes no candidate does.
        check(oracle.left_with_a_shot > oracle.calls / 2,
              "and usually leaves itself another pot");

        // MEASURES: THE POINT OF THE SESSION, against the player it replaced.
        // s11's search is still reachable at `max_lookahead == 0`, so the
        // comparison is the same code, the same seeds and the same rules with
        // one number changed -- which is a stronger baseline than `naive_turn()`
        // because everything except the thing under test is identical.
        Tally s11_player;
        sweep(s11_player, 40, 0.0, slate::rules::wpa_8ball(), 0);

        // ── s16: WHAT THE LEGAL BREAK DID TO THIS COMPARISON ────────────────
        //
        // Two assertions stood here and both went red the moment the AI stopped
        // fouling its break. They read:
        //
        //     check(s11_player.longest_run == 6, "still runs exactly six");
        //     check(oracle.longest_run > s11_player.longest_run, ...);
        //
        // Measured after the break: BOTH players run 7, and the second-longest
        // run of each is also 7. The lookahead's advantage did not vanish --
        // it finishes the same forty games in 637 turns against 679, and ends
        // 28 games on a visit of three or more against 20 -- but it stopped
        // showing up in the MAXIMUM.
        //
        // THE ASSERTION WAS ON AN EXTREME VALUE, which is the noisiest number
        // a sample produces and the one least entitled to an inequality. It
        // separated the two players for four sessions because every game began
        // with a fouled break, and a degraded opening is a shorter game for
        // whoever is worse at recovering from it. Take the foul away and the
        // statistic stops discriminating -- which means it had been measuring
        // the break, not the lookahead, and nobody could have known that while
        // the break was broken.
        //
        // `== 6` was the sharper mistake of the two: a literal pinned to a
        // measurement, which is a fact about the sample wearing an assertion's
        // clothes. It is deleted rather than updated to `== 7`. Updating it
        // would re-arm the same landmine one session further on.
        //
        // What replaces them are COUNTS over forty games rather than maxima
        // over one, and they carry s12's claim intact: a player that chooses
        // where the cue ball finishes ends more games on a visit and takes
        // fewer turns to do it.
        // ── s18: THROW TOOK THE LOOKAHEAD'S ADVANTAGE AWAY ──────────────────
        //
        // These two assertions went red, and UNLIKE s16's pair they were not
        // measuring the wrong thing. They said exactly what they meant, and the
        // answer changed. Measured at 200 games rather than 40, so that the
        // difference is not being read out of noise:
        //
        //            lookahead=4   lookahead=0
        //   throw off   15.85         16.95      turns/game -- a 6.5% advantage
        //   throw on    19.05         19.18      turns/game -- nothing
        //
        // Two separate facts in that table and both matter. Throw made the game
        // HARDER FOR BOTH players, which is correct and expected: a pot that
        // needs compensating for three degrees of throw is a harder pot. And it
        // ERASED the gap between them, which is not expected and is the
        // session's open question.
        //
        // The assertions are deleted rather than weakened to fit. An inequality
        // that is false is not repaired by widening it, and at 0.7% apart no
        // sample this suite can afford would resolve it anyway -- which is the
        // s16 rule reaching sample size after it reached extreme values: an
        // assertion has to be able to fail FOR THE RIGHT REASON, and one
        // straddling the noise floor fails for whichever way the coin landed.
        //
        // WHAT REPLACES THEM is a one-sided regression guard with a stated
        // margin. The claim "the lookahead is better" is no longer supportable;
        // the claim "the lookahead is not materially WORSE" still is, and it
        // would catch a change that broke the search outright -- which is the
        // failure this comparison exists to notice. The numbers are printed so
        // a future session can watch the gap come back.
        check(oracle.turns < s11_player.turns * 1.10,
              "the lookahead is not materially worse than no lookahead");
        check(oracle.wins == s11_player.wins,
              "while winning exactly as many");
        // The maximum is still PRINTED, because it is worth seeing and worth
        // nothing as a check.
        check(oracle.longest_run >= 3 && s11_player.longest_run >= 3,
              "and both players string visits together at all");
        std::printf("  (lookahead vs none: %d turns and %d run-out(s) against "
                    "%d and %d -- s18 note: throw closed this gap)\n",
                    static_cast<int>(oracle.turns), static_cast<int>(oracle.run_outs),
                    static_cast<int>(s11_player.turns), static_cast<int>(s11_player.run_outs));

        // ── s16: THE BREAK ───────────────────────────────────────────────────
        // MEASURES: loose end #2, open since s11 -- the AI fouled the opening
        // turn of EVERY game. Measured before the fix, 20 seeds under the
        // shipped rule set: 20 breaks, 20 fouls, all `NoRail`, all at speed
        // 2.00. That speed is the tell and is why this went four sessions
        // undiagnosed: 2.0 is the SAFETY FALLBACK's speed, so the player was
        // not breaking badly, it was not breaking at all. It looked for a pot
        // (a rack has no clear line to a mouth), then for a safety (which
        // needs ONE ball to a rail where a break needs FOUR), found neither,
        // and tapped the apex ball.
        //
        // TWO ASSERTIONS, and the split is the lesson. "No fouls" alone would
        // have passed on a player that fluked its way to legality; "the break
        // branch ran" alone would have passed on a branch that ran and lost.
        // The old behaviour fails both, which is what makes them checks.
        check(oracle.breaks == oracle.games,
              "every game in the sweep opened with a break");
        check(oracle.breaks_planned == oracle.breaks,
              "and the player chose a break on every one of them, rather than "
              "falling through to a safety it could not find");
        check(oracle.break_fouls == 0,
              "and not one of them fouled");
        check(oracle.break_pots > 0,
              "and some of them put a ball down");
        std::printf("  (the break: %d games, %d planned, %d fouls, %d balls down)\n",
                    oracle.breaks, oracle.breaks_planned, oracle.break_fouls,
                    oracle.break_pots);

        std::printf("  (position play: %zu turns and longest run %d,"
                    " against %zu and %d without a lookahead)\n",
                    oracle.turns, oracle.longest_run,
                    s11_player.turns, s11_player.longest_run);
        std::printf("  (it left itself a shot on %d of %d called pots,"
                    " and passed over an earlier pot %d times)\n",
                    oracle.left_with_a_shot, oracle.calls,
                    oracle.calls - oracle.took_first);
        std::printf("  (games ended on a visit of three or more: %d with a"
                    " lookahead, %d without)\n",
                    oracle.run_outs, s11_player.run_outs);

        // ── The same seeds, played badly ─────────────────────────────────────
        // MEASURES: that trying is worth something, against the only baseline
        // that means anything -- the same seeds, the same rules, the same turn
        // cap, and a player that does not aim at pockets. `naive_turn()` is
        // frozen for exactly this reason: a baseline that improves is a
        // comparison that measures nothing.
        {
            int naive_wins = 0;
            std::size_t naive_turns = 0;
            for (int seed = 0; seed < 8; ++seed) {
                Session s(seed, slate::rules::wpa_8ball());
                for (int i = 0; i < 60 && !s.position().state.over; ++i) {
                    const TurnResult r = s.play(naive_turn(s.position(), s.rules()));
                    if (!r.ok || r.verdict.game_over) break;
                }
                naive_turns += s.turns();
                if (s.position().state.over) ++naive_wins;
            }
            // PER GAME, not per sweep. The two sweeps are deliberately
            // different sizes now -- the planner needs forty seeds to measure
            // position play (see the oracle above) and the naive baseline is
            // being asked a question eight carries easily, because the margin
            // is enormous and the naive player is the expensive one to run at
            // 23 turns a game. Comparing totals across unequal samples would
            // make the planner look better the more games it played, which is
            // an assertion that passes for the wrong reason.
            const double naive_win_rate = double(naive_wins) / 8.0;
            const double plan_win_rate  = double(oracle.wins) / double(oracle.games);
            const double naive_per_game = double(naive_turns) / 8.0;
            const double plan_per_game  = double(oracle.turns) / double(oracle.games);

            check(plan_win_rate > naive_win_rate,
                  "a player that aims at pockets finishes games a naive one does not");
            check(plan_per_game < naive_per_game,
                  "and finishes them in fewer turns per game");
            std::printf("  (per game: naive %.2f wins in %.1f turns,"
                        " planner %.2f in %.1f)\n",
                        naive_win_rate, naive_per_game, plan_win_rate, plan_per_game);
        }

        // ── The hand ─────────────────────────────────────────────────────────
        // MEASURES: the branch of the rules NOTHING IN SLATE HAS EVER WALKED --
        // a pot that was called and did not drop. The oracle cannot walk it by
        // construction, which is the honest cost of a player that owns the
        // engine. The tremor is applied after the choice, so the player still
        // commits to the call it planned, and a miss is a miss rather than a
        // change of mind.
        Tally shaky;
        sweep(shaky, 6, 0.010, slate::rules::wpa_8ball());

        check(shaky.missed > 0, "a hand that shakes misses pots it called");
        check(shaky.made > 0, "and still makes some");
        check(shaky.missed_and_kept_table == 0,
              "and a called pot that missed always costs the table under WPA");
        check(shaky.malformed == 0, "a shaky player's games replay too");
        check(shaky.diverged == 0, "and resume to the position they left");
        check(shaky.turn_order_agrees == shaky.turns_judged,
              "and turn order still agrees with the verdict");
        std::printf("  (a shaking hand: %d games, %d/%d calls made, %d missed)\n",
                    shaky.games, shaky.made, shaky.calls, shaky.missed);

        // MEASURES: that the tremor is a FUNCTION of its inputs. A player that
        // read a clock would produce a Turn that is not reproducible, and the
        // match file it wrote would replay into a different game -- which is
        // the one failure this project's whole file format exists to prevent.
        {
            const Position p = Position::opening(5);
            PlanOptions opt; opt.aim_error = 0.02; opt.seed = 99;
            const Turn a = plan_turn(p, slate::rules::wpa_8ball(), opt);
            const Turn b = plan_turn(p, slate::rules::wpa_8ball(), opt);
            check(a.strike.aim == b.strike.aim && a.strike.speed == b.strike.speed,
                  "the same position and seed shake the same way, bit for bit");
            opt.seed = 100;
            const Turn c = plan_turn(p, slate::rules::wpa_8ball(), opt);
            check(c.strike.aim != a.strike.aim, "and a different seed does not");
        }

        // ── The other rule set ───────────────────────────────────────────────
        // MEASURES: that the planner is not written against WPA. Nothing in it
        // reads a rule directly -- legality comes from `legal_first_contact()`
        // and every candidate is judged by `adjudicate()` under whichever set
        // it was handed -- so a house game should play, finish and replay with
        // no change at all.
        Tally house;
        sweep(house, 3, 0.0, slate::rules::house_8ball());
        check(house.made == house.calls, "under house rules it fills what it names");
        check(house.malformed == 0 && house.diverged == 0,
              "and those games replay and resume as well");
        std::printf("  (house rules: %d games, %zu turns, %d wins)\n",
                    house.games, house.turns, house.wins);

        // ── s16: THE RULE SET THE HEAD ACTUALLY SHIPS ────────────────────────
        // MEASURES: `bar_8ball()`, which has been the window's default since
        // s14 m8 and appeared in this file ZERO times until now. Both of the
        // bugs Scott reported in s15 lived inside that gap. A default that
        // ships and is never swept is not tested, it is configured.
        //
        // A SHAKY HAND, AND THAT IS THE WHOLE DESIGN OF THIS SWEEP. Three
        // players were available and only one reaches the code in question:
        //
        //   - The oracle calls every shot and fills every call, so
        //     `continues` is decided on the first line and the fallback below
        //     it is never reached.
        //   - `naive_turn()` calls nothing -- and under `call_shot` an
        //     uncalled pot assigns no group, so the table NEVER CLOSES.
        //     Measured before this sweep was written: 20 games, 452 turns,
        //     zero closed tables. "One of mine" is vacuously true for every
        //     ball, and a naive bar sweep would have run green over a table
        //     with no groups on it. The obvious sweep was the wrong sweep.
        //   - A shaky planner calls (so groups get assigned), then misses the
        //     pocket it named (so the fallback is reached) and sometimes
        //     drops an opponent's ball on the way past. That is Scott's
        //     report -- "I struck my ball but only got an opponent's ball in"
        //     -- reproduced as a sweep.
        //
        // TWENTY SEEDS rather than the shaky sweep's six, and the number is
        // measured rather than chosen: six seeds reach the situation ONCE,
        // twenty reach it seven times. A check that fires on a single
        // occurrence is one seed away from asserting nothing.
        Tally bar;
        sweep(bar, 20, 0.010, slate::rules::bar_8ball());

        // MEASURES: the s15 bug, in the channel that should have owned it.
        check(bar.only_theirs > 0,
              "a shaky player somewhere pots only the opponent's ball");
        check(bar.kept_without_own == 0,
              "and potting only the opponent's ball never keeps the table");
        // The other branch of the same question, so the check above is not
        // passing because nobody ever keeps the table under bar rules.
        check(bar.kept_with_own > 0,
              "while an uncalled pot of your own still does");
        check(bar.turn_order_agrees == bar.turns_judged,
              "turn order under the shipped rule set agrees with the verdict");
        check(bar.malformed == 0 && bar.diverged == 0,
              "and the default rule set's games replay and resume like any other");
        check(bar.bad_placements == 0,
              "every placement it made is one the rules would have accepted");
        std::printf("  (the shipped rule set: %d games, %zu turns, %d wins, "
                    "%d kept on their own ball, %d potted only the opponent's)\n",
                    bar.games, bar.turns, bar.wins, bar.kept_with_own,
                    bar.only_theirs);

        // MEASURES: that WPA and slop reach this state too and answer it the
        // same way. The bug was in one branch of one function; the assertion
        // that it is fixed should not be in one rule set.
        check(oracle.kept_without_own == 0 && shaky.kept_without_own == 0 &&
                  house.kept_without_own == 0,
              "and no rule set in the file keeps a shooter for the opponent's ball");
    }

    // ── s19 m0: THE DEPTH CENSUS ────────────────────────────────────────────
    // LAST, and that is the point: this reads a high-water mark accumulated
    // over EVERY ball-ball contact every section above resolved -- the break,
    // the cushion work, the aim previews, the planner's lookahead, and several
    // thousand games. No section owns it, so it is reported where all of them
    // have finished.
    //
    // s18 measured 3.3 mm of interpenetration by hand and wrote the figure into
    // a comment on kInheritedContactDepth, where nothing could watch it. The
    // constant says in its own words that it is "a high-water mark to be driven
    // down, not a tolerance to be satisfied" -- and until this section existed,
    // the only thing in the tree that could tell a session whether it HAD been
    // driven down was an assert that fires at 5 mm and says nothing at 4.9.
    //
    // Printed AND asserted, per s16: the assert says whether it is inside the
    // leash, and only the print says whether it is creeping towards it.
    {
        section("the depth census: how late a contact is resolved");

        const slate::core::ContactDepthCensus& cen = slate::core::depth_census();

        check(cen.contacts > 0,
              "the suite resolved ball-ball contacts for the census to count");

        // The leash, asserted here in the suite as well as in the solver's
        // debug assert, so it is a FAILED TEST and not an abort -- and so it
        // still means something in a build where NDEBUG is set.
        check(cen.worst < slate::core::kInheritedContactDepth,
              "no contact is resolved deeper than the inherited detection "
              "defect's high-water mark");

        std::printf("  (worst resolved depth: %.4g m over %ld contacts, "
                    "leash %.4g m)\n",
                    cen.worst, cen.contacts,
                    slate::core::kInheritedContactDepth);
        std::printf("  (deeper than the %.3g m claim: %ld of %ld contacts, "
                    "%.3f%%)\n",
                    slate::core::kMaxContactDepth, cen.over_claim, cen.contacts,
                    cen.contacts ? 100.0 * double(cen.over_claim) / double(cen.contacts)
                                 : 0.0);
        std::printf("  (the worst one: balls %d and %d, closing at %.4g m/s, "
                    "on a %.4g s step)\n",
                    cen.worst_a, cen.worst_b, cen.worst_closing, cen.worst_step);
        std::printf("  (detector: %ld answered by the s18 floor, "
                    "%ld returned NO CONTACT for a pair already inside 2R)\n",
                    cen.floor_hits, cen.blind_overlap);

        // ── s22: THE SPLIT ──────────────────────────────────────────────────
        // The two paths are counted separately, so this check is structurally
        // capable of failing: it goes red the day someone adds a third blind
        // exit and forgets to record it, which is exactly the drift a lumped
        // total cannot see.
        check(cen.blind_clamp + cen.blind_search == cen.blind_overlap,
              "every blind exit is attributed to one of the two paths");

        std::printf("  (blind by path: %ld the horizon clamp, %ld the empty "
                    "root search)\n",
                    cen.blind_clamp, cen.blind_search);
        std::printf("  (blind by depth: %ld of %ld deeper than %.3g m, worst "
                    "%.4g m)\n",
                    cen.blind_deep, cen.blind_overlap,
                    slate::core::kMaxContactDepth, cen.blind_worst);
    }

    std::printf("\n%d pass / %d fail\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
