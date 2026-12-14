#include "core/Strike.hpp"

#include <cassert>
#include <cmath>

namespace slate::core {

namespace {

// The strike's own frame. `d` is where the ball goes, `s` is to its LEFT.
// Written once and used by both directions of the map, so the forward and the
// inverse cannot pick different conventions -- which is the classic way a
// round-trip develops a sign error that only shows up as mirrored english.
inline void frame(double aim, Vec3& d, Vec3& s) {
    d = Vec3{std::cos(aim), std::sin(aim), 0.0};
    s = cross(Z_HAT, d);              // = (-sin, cos, 0), the left normal
}

// The one factor in the model: 5 * speed / 2R, from J = m*speed and
// I = (2/5) m R^2. Every spin this file produces is this number times an
// offset (CANON: one factor, one truth).
inline double spin_factor(double speed) {
    return 5.0 * speed / (2.0 * phys::ball_radius);
}

}  // namespace

double Strike::offset() const {
    return std::sqrt(vert * vert + side * side);
}

// ── Forward ──────────────────────────────────────────────────────────────────
Ball strike_ball(Ball cue, const Strike& st) {
    // A tip past the equator is contacting nothing. This is geometry, not
    // difficulty, so it fails loudly rather than returning a plausible answer
    // (CANON: an un-run reference is worse than nothing).
    assert(st.on_ball() && "cue tip is off the ball -- |offset| > 1");
    assert(st.speed >= 0.0 && "a strike cannot have negative speed");

    Vec3 d, s;
    frame(st.aim, d, s);

    const double k = spin_factor(st.speed);

    cue.v = d * st.speed;

    // w = k * (vert * s - side * z). The inward component of the contact point
    // lies along d and contributes nothing to c x J, so it never appears.
    cue.w = s * (k * st.vert) - Z_HAT * (k * st.side);

    // Which motion state the ball leaves in. A strike at exactly the natural
    // roll offset produces a ball already on the rolling manifold, and calling
    // it Sliding would hand the solver a slide phase of length zero to resolve
    // -- so ask the same question the solver asks, through the same function,
    // rather than assuming Sliding because a cue was involved.
    const Vec3 u = contact_velocity(cue);
    const double u2 = dot(u, u);
    if (st.speed == 0.0 && u2 == 0.0)
        cue.s = MotionState::Stationary;
    else
        cue.s = (u2 > 0.0) ? MotionState::Sliding : MotionState::Rolling;

    return cue;
}

// ── Inverse ──────────────────────────────────────────────────────────────────
bool strike_of(const Ball& b, Strike& out) {
    const double speed = std::sqrt(b.v.x * b.v.x + b.v.y * b.v.y);

    // A ball at rest has no aim to recover. Not a failure of the model: there
    // is genuinely no strike that leaves a ball motionless, because the
    // impulse that produces zero velocity is the zero impulse.
    if (speed <= 0.0) return false;

    // A level cue puts no spin about the direction of travel (see the header).
    // A ball carrying some did not get there from a strike -- it got there
    // from a cushion, which reads spin, or from a collision. Report that
    // rather than projecting it away and returning a strike that is nearly
    // right, which is the failure mode a round-trip exists to catch.
    const Vec3 d{b.v.x / speed, b.v.y / speed, 0.0};
    const double along = dot(b.w, d);
    if (std::fabs(along) > 1e-9) return false;

    // Also planar: a strike cannot lift a ball off the cloth.
    if (b.v.z != 0.0) return false;

    const Vec3 s = cross(Z_HAT, d);
    const double k = spin_factor(speed);

    out.aim   = std::atan2(b.v.y, b.v.x);
    out.speed = speed;
    out.vert  =  dot(b.w, s)     / k;
    out.side  = -dot(b.w, Z_HAT) / k;
    return true;
}

}  // namespace slate::core
