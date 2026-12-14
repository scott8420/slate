#include "core/Ball.hpp"
#include "core/Collision.hpp"
#include "core/Cushion.hpp"
#include "core/Motion.hpp"
#include "core/Table.hpp"
#include "core/Strike.hpp"
#include "core/Units.hpp"
#include <cmath>
#include <cstdio>

// ── s22: THE ENGLISH SWEEP ───────────────────────────────────────────────────
//
// Prints the table in Units.hpp's mu_cushion comment. It exists because s20
// measured that table by hand, recorded the two sides transposed, and the
// error stood for two sessions with nothing in the tree able to contradict it.
// A calibration defended by a figure in a comment is defended by nobody; this
// is the gauge beside the bound, the same argument s19's census makes.
//
//     g++ -std=c++17 -O2 -Iinclude tools/english_sweep.cpp \
//         build/libslate_core.a -o /tmp/english_sweep && /tmp/english_sweep
//
// Deliberately NOT part of the selftest. It asserts nothing -- it is a map of
// what a knob buys, read by a person deciding where to set it, and a check
// that pinned any cell of it would be a measurement wearing an assertion's
// clothes (RULES: an assertion on a maximum).
using namespace slate::core;

// Deflection of the rebound against the no-english rebound, in degrees, for a
// ball arriving at the foot rail at 45 degrees with maximum legal english.
static double deflect(double mu, double speed, double sign) {
    const Table& t = wpa_table();
    const Cushion* foot = nullptr;
    for (const auto& c : t.rails)
        if (c.form == CushionForm::Plane && c.n.x > 0.5) foot = &c;
    if (!foot) return 0.0;

    auto go = [&](double wz) {
        Ball b = Ball::at(0, 0.0, 0.0);
        b.v = Vec3{speed / std::sqrt(2.0), speed / std::sqrt(2.0), 0.0};
        b.w = rolling_spin_for(b.v);
        // max legal english: offset = miscue_limit, w_z = 5 v offset / (2R)
        b.w.z = wz * (5.0 * speed * Strike::miscue_limit)
                   / (2.0 * phys::ball_radius);
        b.r = Vec3{foot->offset, 0.0, 0.0};
        b.s = classify(b);
        resolve_ball_cushion(b, *foot, phys::e_cushion, mu);
        return std::atan2(b.v.y, b.v.x);
    };
    return (go(sign) - go(0.0)) * 180.0 / M_PI;
}

int main() {
    std::printf("%-6s %-8s %10s %10s\n", "mu", "speed", "left(deg)", "right(deg)");
    for (double mu : {0.14, 0.20, 0.25, 0.30, 0.35, 0.40, 0.45, 0.55, 0.70})
        for (double sp : {1.0, 3.0, 6.0})
            std::printf("%-6.2f %-8.1f %10.3f %10.3f\n",
                        mu, sp, deflect(mu, sp, -1.0), deflect(mu, sp, +1.0));
    return 0;
}
