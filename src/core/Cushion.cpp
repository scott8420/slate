#include "core/Cushion.hpp"
#include "core/Motion.hpp"
#include "core/Poly.hpp"
#include "core/Table.hpp"
#include "core/Units.hpp"

#include <cmath>
#include <limits>

namespace slate::core {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// Build one plane segment from a boundary rail edge. The contact plane the
// ball CENTRE reaches is R inside the nose, so offset = dot(n, nose) - R.
// Pre-baking the radius here is what lets the detector be radius-blind (CANON:
// the geometry carries the constant, the algorithm does not re-derive it).
//
// The extent comes straight off the edge's own endpoints, which is the point
// of deriving from the loop: a rail cannot disagree with the pocket that ends
// it, because the mouth begins at the same vertex this segment stops at.
Cushion make_plane(const BoundaryEdge& e) {
    Cushion c;
    c.form   = CushionForm::Plane;
    c.n      = outward_normal(e);
    c.t      = cross(Z_HAT, c.n);          // {n, t, z_hat} right-handed, and
                                           // equal to the edge's own direction
    c.offset = dot(c.n, e.a) - phys::ball_radius;
    c.t_min  = dot(c.t, e.a);
    c.t_max  = dot(c.t, e.b);
    c.index  = e.id;
    return c;
}

Cushion make_tip(const Vec3& vertex, int rail_id) {
    Cushion c;
    c.form  = CushionForm::Tip;
    c.tip   = Vec3{vertex.x, vertex.y, 0.0};
    c.index = rail_id;
    return c;
}

// Earliest approaching contact with a jaw tip: |r(t) - tip| == R in the table
// plane. Structurally identical to the ball-ball quartic with one body held
// still and 2R replaced by R, and it goes through the same core/Poly
// bracketing -- which is the machinery this milestone did NOT have to add.
double time_to_tip(const Ball& b, const Cushion& c, double horizon) {
    const Vec3 a = acceleration(b);

    const Vec3 c0 = planar_delta(b.r, c.tip);
    const Vec3 c1 = Vec3{b.v.x, b.v.y, 0.0};
    const Vec3 c2 = Vec3{a.x, a.y, 0.0} * 0.5;

    // Conservative early out, the same bound the pair detector uses: over
    // [0, T] the separation cannot change by more than |c1| T + |c2| T^2.
    const double reach = c1.norm() * horizon + c2.norm() * horizon * horizon;
    if (c0.norm() - phys::ball_radius > reach) return kInf;

    Poly p;
    p.degree = 4;
    p.c[4] = dot(c2, c2);
    p.c[3] = 2.0 * dot(c1, c2);
    p.c[2] = dot(c1, c1) + 2.0 * dot(c0, c2);
    p.c[1] = 2.0 * dot(c0, c1);
    p.c[0] = dot(c0, c0) - phys::ball_radius * phys::ball_radius;

    const Poly dp = p.derivative();

    double roots[4];
    const int n = real_roots_in(p, 0.0, horizon, roots);

    // Ascending, so the first CLOSING root is the contact. A non-negative
    // derivative is the ball coming away from the tip -- the exit side of an
    // overlap, a tip just resolved at this instant, or the exact tangency a
    // ball tracking along the rail makes as it passes the tip it is level
    // with. That last one is why the test is strict: a ball hugging the rail
    // GRAZES every tip it passes at exactly distance R, and a graze with no
    // approach is not a contact.
    for (int i = 0; i < n; ++i)
        if (dp.eval(roots[i]) < 0.0) return roots[i];

    return kInf;
}

// Earliest approaching contact with a plane segment, within its extent.
double time_to_plane(const Ball& b, const Cushion& c, double horizon) {
    const Vec3 a = acceleration(b);

    // f(t) = dot(n, r(t)) - offset, the ball centre's signed distance past the
    // contact plane. r(t) = r0 + v0 t + (a/2) t^2, so f is a quadratic in t:
    //
    //   f(t) = [dot(n,r0) - offset] + dot(n,v0) t + (dot(n,a)/2) t^2
    //
    // A quadratic is a degenerate quartic; core/Poly handles it with the same
    // bracketing that finds the ball-ball roots, so there is no second root
    // finder to keep consistent with the first.
    const double f0 = dot(c.n, b.r) - c.offset;
    const double f1 = dot(c.n, b.v);
    const double f2 = 0.5 * dot(c.n, a);

    // Conservative early out, mirroring the ball-ball detector. Over [0, T] the
    // centre's motion along n cannot change by more than |f1| T + |f2| T^2, so
    // a ball further inside than that cannot reach the plane. A bound, not a
    // heuristic: it can only reject balls that provably do not touch the rail.
    const double reach = std::fabs(f1) * horizon + std::fabs(f2) * horizon * horizon;
    if (-f0 > reach) return kInf;

    Poly p;
    p.degree = 2;
    p.c[0] = f0;
    p.c[1] = f1;
    p.c[2] = f2;

    double roots[4];
    const int n = real_roots_in(p, 0.0, horizon, roots);

    // Ascending order, so the first APPROACHING root INSIDE THE SEGMENT is the
    // contact. Two independent rejections, and they differ in kind:
    //
    //  * a non-positive f'(t) is the ball moving AWAY from the plane -- the
    //    exit side of an overlap, or a rail just resolved at this instant
    //    (whose outgoing normal velocity is negative by construction, so its
    //    root at t = 0 goes on physics rather than on a tolerance, exactly as
    //    the ball-ball detector rejects a just-resolved pair);
    //
    //  * a contact point outside [t_min, t_max] is the ball reaching the
    //    plane WHERE THIS SEGMENT IS NOT -- out in a pocket mouth. That root
    //    is skipped and the search continues, because the plane is a fiction
    //    out there while the segment further along is not.
    //
    // The second rejection is the one m2b could not make, and the reason it
    // could not be bolted onto the old return-on-first-root: the answer is not
    // "no contact", it is "not this root".
    for (int i = 0; i < n; ++i) {
        if (!(f1 + 2.0 * f2 * roots[i] > 0.0)) continue;

        const double s  = roots[i];
        const Vec3   rc = b.r + b.v * s + a * (0.5 * s * s);
        const double tt = dot(c.t, rc);
        if (tt < c.t_min || tt > c.t_max) continue;

        return s;
    }

    return kInf;
}

}  // namespace

Vec3 planar_delta(const Vec3& a, const Vec3& b) {
    return Vec3{a.x - b.x, a.y - b.y, 0.0};
}

Vec3 cushion_normal(const Cushion& c, const Ball& b) {
    // A plane's normal is a property of the plane. A tip's is a property of
    // the CONTACT: the direction from the ball centre to the tip, which is why
    // a jaw deflects a ball through an angle that depends on where it was
    // clipped rather than by a fixed reflection. Same Han impulse either way
    // -- only the frame differs.
    if (c.form == CushionForm::Plane) return c.n;
    return unit(planar_delta(c.tip, b.r));
}

const std::vector<Cushion>& cushions() {
    // Derived once, on first call, from the boundary loop -- six plane
    // segments in loop order, then the twelve jaw tips in loop order. Nothing
    // here is typed in: every normal, offset and extent comes off an edge, so
    // the rails cannot drift from the pockets that interrupt them.
    static const std::vector<Cushion> list = [] {
        const std::vector<BoundaryEdge>& loop = boundary();
        std::vector<Cushion> out;

        for (const BoundaryEdge& e : loop)
            if (e.rail) out.push_back(make_plane(e));

        // One tip per vertex. Each vertex begins one edge and ends another,
        // and because the loop strictly alternates rail and mouth, exactly one
        // of the two is a rail -- so the tip's index is never ambiguous.
        const std::size_t n = loop.size();
        for (std::size_t i = 0; i < n; ++i) {
            const BoundaryEdge& here = loop[i];
            const BoundaryEdge& prev = loop[(i + n - 1) % n];
            out.push_back(make_tip(here.a, here.rail ? here.id : prev.id));
        }

        return out;
    }();
    return list;
}

double time_to_cushion(const Ball& b, const Cushion& c, double horizon) {
    if (b.pocketed) return kInf;

    // Clamp to where the ball's quadratic path is TRUE -- past its own
    // transition the acceleration changes and the parabola extrapolates into
    // fiction. Same discipline as time_to_contact's clamp, and found the same
    // way: an over-long window lets a decelerating ball's path curve back and
    // invent a rail contact it is moving away from.
    horizon = std::fmin(horizon, time_to_transition(b));
    if (!(horizon > 0.0)) return kInf;

    return (c.form == CushionForm::Plane) ? time_to_plane(b, c, horizon)
                                          : time_to_tip(b, c, horizon);
}

}  // namespace slate::core
