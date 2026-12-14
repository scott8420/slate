#include "cue/Aim.hpp"
#include "core/Table.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace slate::cue {

using core::Ball;
using core::Strike;
using core::Vec3;

// ── The speed curve ──────────────────────────────────────────────────────────
double speed_from_backswing(double metres) {
    const double f = std::clamp(metres / full_backswing, 0.0, 1.0);
    return max_speed * f * f;
}

double backswing_for_speed(double speed) {
    const double f = std::sqrt(std::clamp(speed / max_speed, 0.0, 1.0));
    return full_backswing * f;
}

// ── The aim ──────────────────────────────────────────────────────────────────
bool aim_at(const Vec3& cue_ball, const Vec3& pointer, double& out) {
    const double dx = pointer.x - cue_ball.x;
    const double dy = pointer.y - cue_ball.y;
    if (std::hypot(dx, dy) < aim_dead_zone) return false;
    out = std::atan2(dy, dx);
    return true;
}

// ── The tip ──────────────────────────────────────────────────────────────────
void tip_from_face(double fx, double fy, Strike& s) {
    // ── s20: THE FACE IS THE LIMIT, UNDER A SQUARED CURVE ───────────────────
    // See Aim.hpp. `f` is how far out on the control the player pressed, as a
    // fraction of its drawn radius; the offset it asks for is
    // miscue_limit * f^2, along the same direction.
    const double f_raw = std::hypot(fx, fy);

    // Dead centre has no direction to preserve, and dividing by it would be
    // the only way this function could produce a NaN. Answered rather than
    // guarded against: a press exactly on the middle is a request for no
    // english at all, which is a shot and a common one.
    if (f_raw <= 0.0) {
        s.vert = 0.0;
        s.side = 0.0;
        assert(!s.miscues());
        return;
    }

    const double f      = std::clamp(f_raw, 0.0, 1.0);
    const double offset = Strike::miscue_limit * f * f;

    // The two sign conventions, resolved in one place. See Aim.hpp.
    double vert = -(fy / f_raw) * offset;
    double side = -(fx / f_raw) * offset;

    // Clamp to the miscue limit, KEEPING THE DIRECTION. A player dragging past
    // the edge of the face slides around the limit circle rather than snapping
    // to centre or sticking at the last legal point, which is what a tip does
    // when a hand asks for more than the chalk can hold.
    //
    // ── AND THEN LAND INSIDE IT, NOT ON IT ───────────────────────────────────
    // Scaling by limit/offset is the projection onto the circle in exact
    // arithmetic. In floating point it lands within an ULP of the circle, which
    // is EITHER SIDE of it -- and half the time that is a Strike whose
    // `miscues()` is true by 1e-17. "Lands on the limit" and "never exceeds the
    // limit" are not the same requirement, and only the second one is what this
    // head promises: the physics does not model a miscue, so the UI must not be
    // able to produce one. Stepping down by ULPs satisfies both to the only
    // precision either can be stated at. The loop terminates because both
    // components move strictly toward zero.
    //
    // Found by the suite, and worth naming: the assertion that this lands ON
    // the limit PASSED while the assertion that no face point miscues FAILED.
    // Two assertions measuring two things, and the disagreement was the signal.
    // ── s14: THE GUARD AND THE POSTCONDITION ARE ONE COMPUTATION ─────────────
    // This loop used to ask `std::hypot(vert, side) > miscue_limit` while the
    // assert below asks `s.miscues()` -- which is `sqrt(vert*vert + side*side)`
    // through `Strike::offset()`. Two computations of one quantity, and only
    // one of them is the authority. They agree on the sandbox's libm (glibc
    // 2.39: 14.3M face points, 5M random pairs, 280M ULP probes around the
    // limit circle, zero disagreements) and they did NOT agree on Scott's: the
    // loop exited because hypot said 0.5, the assert fired because offset()
    // said one ULP more, and the app aborted on a drag across the ball face.
    // glibc replaced its hypot implementation in 2.34, which is exactly the
    // kind of thing a proxy for an authority is free to differ on.
    //
    // So the loop now runs on the predicate the postcondition states. The
    // assert becomes unfailable BY CONSTRUCTION rather than by agreement --
    // which is the whole of s9's note above finally being true: "lands on the
    // limit" and "never exceeds the limit" are different requirements, and
    // only the second one can be checked by the function that promises it.
    //
    // CANON: one factor, one truth. s13's two power bugs, one more time -- a
    // quantity with two writers, or a question with two answerers, is a liar
    // waiting to happen.
    //
    // Terminates for the reason it always did: both components move strictly
    // toward zero, so the offset strictly decreases.
    s.vert = vert;
    s.side = side;
    if (s.miscues()) {
        const double k = Strike::miscue_limit / s.offset();
        s.vert *= k;
        s.side *= k;
        while (s.miscues()) {
            s.vert = std::nextafter(s.vert, 0.0);
            s.side = std::nextafter(s.side, 0.0);
        }
    }

    // The postcondition this function exists for, stated as the promise and
    // not as a tolerance: a head cannot produce a miscue, because the outcome
    // of one is not modelled. Cheap, and it fires the moment somebody edits the
    // clamp without the limit.
    assert(!s.miscues());
}

// ── The face, recovered ──────────────────────────────────────────────────────
void face_from_tip(const Strike& s, double& fx, double& fy) {
    const double offset = s.offset();
    if (offset <= 0.0) { fx = 0.0; fy = 0.0; return; }

    // Invert offset = limit * f^2. Clamped before the square root rather than
    // after, because a Strike that arrived from somewhere this head does not
    // own -- a match file, a demo, a future model that DOES allow a miscue --
    // can legitimately carry an offset past the limit, and the honest picture
    // of it is a tip pressed against the rim rather than a NaN.
    const double f = std::sqrt(std::clamp(offset / Strike::miscue_limit, 0.0, 1.0));

    // Back through the two sign conventions, which is the whole reason this
    // lives beside the forward map instead of in the widget.
    fx = -(s.side / offset) * f;
    fy = -(s.vert / offset) * f;
}

// ── The aim, the power, and the shot ─────────────────────────────────────────
bool Aim::point_at(const Vec3& cue_ball, const Vec3& pointer) {
    // No stroke gate any more, because there is no stroke. WHEN a pointer may
    // aim is the view's question (it holds the modifier) and this is only the
    // arithmetic of whether the pointer said anything: a pointer sitting on the
    // cue ball has no direction from it, and an aim that did not change is not
    // a change.
    double a = pending.aim;
    if (!aim_at(cue_ball, pointer, a)) return false;
    if (a == pending.aim) return false;
    pending.aim = a;
    return true;
}

void Aim::set_power(double f) {
    // The ONE writer of a pending speed. Clamped at both ends: a slider cannot
    // ask for a negative backswing, and cannot ask for more than a full one --
    // the same saturation `speed_from_backswing` already promises, applied to
    // the stored quantity so that `power()` round-trips what was set.
    const double clamped = std::clamp(f, 0.0, 1.0);
    backswing     = clamped * full_backswing;
    pending.speed = speed_from_backswing(backswing);
}

bool Aim::take(Strike& out) const {
    // A refused fire changes NOTHING -- not the power, not the pending strike.
    // s10 was bitten by a refusal that half-applied (a placement the session
    // rejected after the position had already moved), and the shape of the fix
    // there was the same as the shape of the promise here: a verb that says no
    // leaves the world alone. Hence `const`.
    if (!would_fire()) return false;
    out = pending;
    return true;
}

// ── One call, two extents ────────────────────────────────────────────────────
core::Shot play(std::vector<Ball> balls, int cue_id, const Strike& s,
                const core::Table& table, Extent e) {
    // Find the cue ball by ID rather than trusting index 0. break_table()
    // guarantees cue-first, but a table that has been played on is whatever the
    // last shot left, and `slate_game` canonicalises ball order before every
    // shot for exactly this reason -- an assumption about index 0 would be one
    // pot away from being false.
    std::size_t k = balls.size();
    for (std::size_t i = 0; i < balls.size(); ++i)
        if (balls[i].id == cue_id) { k = i; break; }
    assert(k < balls.size() && "cue::play: no such ball on the table");

    balls[k] = core::strike_ball(balls[k], s);

    switch (e) {
        case Extent::ToFirstContact:
            return core::simulate_to_first_contact(std::move(balls), cue_id, table);
        case Extent::ToFirstBall:
            return core::simulate_to_first_ball(std::move(balls), cue_id, table,
                                                preview_rebounds);
        case Extent::ToRest:
            break;
    }
    return core::simulate(std::move(balls), cue_id, table);
}

}  // namespace slate::cue
