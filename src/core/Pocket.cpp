#include "core/Pocket.hpp"
#include "core/Motion.hpp"
#include "core/Poly.hpp"
#include "core/Table.hpp"
#include "core/Units.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace slate::core {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// Build one mouth from a boundary pocket edge. Note what is ABSENT next to
// make_plane's equivalent line: no ball radius. A rail's offset is pushed R
// inside the nose because a ball touches with its surface; a mouth's offset is
// the nose line itself because a ball falls when its centre crosses. The one
// radius is the whole difference between hitting a rail and going in.
Pocket make_mouth(const BoundaryEdge& e) {
    Pocket p;
    p.n      = outward_normal(e);
    p.t      = cross(Z_HAT, p.n);
    p.offset = dot(p.n, e.a);
    p.t_min  = dot(p.t, e.a);
    p.t_max  = dot(p.t, e.b);
    p.centre = (e.a + e.b) * 0.5;
    p.index  = e.id;
    return p;
}

}  // namespace

const std::vector<Pocket>& pockets() {
    static const std::vector<Pocket> list = [] {
        std::vector<Pocket> out;
        for (const BoundaryEdge& e : boundary())
            if (!e.rail) out.push_back(make_mouth(e));

        // Ordered by pocket index rather than by position in the loop, so the
        // index a BallPocket event carries is also the subscript a caller
        // reaches for. The loop's own order is a fact about the geometry; the
        // index is the contract (Table.hpp names them).
        std::sort(out.begin(), out.end(),
                  [](const Pocket& a, const Pocket& b) { return a.index < b.index; });
        return out;
    }();
    return list;
}

double time_to_pocket(const Ball& b, const Pocket& p, double horizon) {
    if (b.pocketed) return kInf;

    horizon = std::fmin(horizon, time_to_transition(b));
    if (!(horizon > 0.0)) return kInf;

    const Vec3 a = acceleration(b);

    // Same quadratic the rail detector solves, and for the same reason: the
    // mouth is a plane and the ball centre's motion along its normal is a
    // quadratic in t because acceleration is constant.
    const double f0 = dot(p.n, b.r) - p.offset;
    const double f1 = dot(p.n, b.v);
    const double f2 = 0.5 * dot(p.n, a);

    const double reach = std::fabs(f1) * horizon + std::fabs(f2) * horizon * horizon;
    if (-f0 > reach) return kInf;

    Poly poly;
    poly.degree = 2;
    poly.c[0] = f0;
    poly.c[1] = f1;
    poly.c[2] = f2;

    double roots[4];
    const int n = real_roots_in(poly, 0.0, horizon, roots);

    // Outward-crossing roots only, and only within the mouth. A ball drifting
    // back INWARD across the mouth line is a ball that was never captured --
    // which cannot happen once capture removes it from play, but the test is
    // written on the physics rather than on the bookkeeping, so it stays true
    // if the bookkeeping ever changes.
    for (int i = 0; i < n; ++i) {
        if (!(f1 + 2.0 * f2 * roots[i] > 0.0)) continue;

        const double s  = roots[i];
        const Vec3   rc = b.r + b.v * s + a * (0.5 * s * s);
        const double tt = dot(p.t, rc);
        if (tt < p.t_min || tt > p.t_max) continue;

        return s;
    }

    return kInf;
}

// The instant form of the same inequality time_to_pocket solves over an
// interval. Note there is no radius anywhere in it: capture is a statement
// about the CENTRE crossing the nose line, and the ball's size is already
// accounted for by the jaw tips being real contacts (see the struct comment).
bool in_pocket(const Vec3& centre) {
    for (const Pocket& p : pockets()) {
        if (dot(p.n, centre) < p.offset) continue;
        const double tt = dot(p.t, centre);
        if (tt < p.t_min || tt > p.t_max) continue;
        return true;
    }
    return false;
}

}  // namespace slate::core
