#pragma once
#include <array>

// ─────────────────────────────────────────────────────────────────────────────
// core/Poly -- real roots of a polynomial of degree <= 4 inside a window.
//
// This file knows nothing about pool. That is the point: the quartic is the
// numerically delicate part of s2, and isolating it from the physics means it
// can be asserted against polynomials whose roots are known exactly, rather
// than only against trajectories whose roots are the thing being tested.
//
// WHY NOT FERRARI. The textbook move is the closed-form quartic -- resolvent
// cubic, Ferrari's substitution, four roots in one shot. It was considered and
// rejected, and the reason is specific rather than a general distrust of
// closed forms: Ferrari's accuracy collapses near a DOUBLE ROOT, and a double
// root of the separation polynomial is exactly a GRAZING CONTACT. Thin cuts
// are not an exotic corner of pool; they are half the game. The one input
// shape the closed form handles worst is the one the game produces most.
//
// WHAT IS HERE INSTEAD. Derivative bracketing, applied recursively:
//
//     the roots of p' partition the window into intervals on which p is
//     MONOTONE, so each interval holds at most one root, and a sign change
//     across it detects that root exactly. Recurse to find the roots of p'.
//
// Degree 4 -> 3 -> 2 -> 1, bottoming out at a linear solve. Each bracketed
// root is then closed by bisection until the interval cannot be halved again
// -- machine precision, in about sixty evaluations of a four-term Horner.
//
// What this preserves, which is the whole reason to care:
//
//   * EXHAUSTIVE. Every sign change in the window is found. There is no
//     stepping and therefore nothing to step over: the no-tunnelling property
//     that the closed-form solver has by construction survives into the
//     collision search.
//   * DETERMINISTIC. Fixed iteration counts, no tolerances that depend on
//     magnitude, no early exit that depends on how the compiler ordered a
//     sum. Bit-identical replay still holds, and the selftest asserts it.
//   * DEGENERACY-PROOF. A near-zero leading coefficient is the case that
//     makes closed forms misbehave, and it happens whenever two balls share
//     an acceleration (two balls rolling on parallel lines, say). Bracketing
//     does not care: a quartic with a 1e-30 quartic term simply has no
//     critical points in the window and gets treated as the quadratic it
//     effectively is, with no threshold anywhere to tune.
//
// The cost is the honest one: a bisection is a convergence loop, and s1's
// notes say the solver has none. The distinction worth being precise about is
// that the loop converges on the ROOT OF A KNOWN POLYNOMIAL, not on the
// trajectory. Time still advances in exact jumps between events; nothing is
// integrated; the answer is a property of the coefficients and not of how
// often anything was sampled. See docs/physics-notes.md.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// ── The polynomial ───────────────────────────────────────────────────────────
// c[i] is the coefficient of t^i, so c[0] is the constant term. `degree` is
// the highest index that counts; coefficients above it are ignored rather than
// required to be zero.
struct Poly {
    std::array<double, 5> c{};
    int degree = 0;

    // Horner. Evaluated the same way everywhere so two callers cannot get
    // different last bits for the same t.
    double eval(double t) const;

    Poly derivative() const;

    // Drop leading coefficients that are EXACTLY zero. Deliberately not a
    // relative-magnitude test: a threshold here would be one more constant to
    // tune, and bracketing already handles a tiny-but-nonzero leading term
    // correctly (see the header block above). Exact zeros still need dropping
    // so the recursion knows when it has reached a linear solve.
    Poly trimmed() const;
};

// Every real root of `p` in the closed interval [lo, hi], in ASCENDING order.
// Writes at most four and returns how many were written.
//
// A root exactly at an endpoint is reported. A double root that the polynomial
// touches without crossing is reported only if it lands exactly on zero --
// which is the right answer for the physics: a trajectory that misses by 1e-18
// metres missed, and one that grazes with zero closing speed exchanges zero
// impulse either way.
int real_roots_in(const Poly& p, double lo, double hi, double out[4]);

}  // namespace slate::core
