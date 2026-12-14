// tools/dump_finals -- print the exact final ball positions for a named demo
// shot, in the format tools/verify_render.py consumes.
//
// This exists so the third channel (see RULES.md, "Claude builds, Scott
// accepts") can be checked mechanically rather than by eye: the renderer's
// framebuffer is asserted against the SOLVER'S OWN answer, not against a
// previous screenshot. Comparing a render to a stored image only tells you it
// changed; comparing it to the core tells you which one is wrong.
//
// Links slate_core only -- no GTK, same as the selftest.
#include "core/Rack.hpp"
#include "core/Shot.hpp"
#include "core/Units.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace slate::core;

namespace {

// Must match TableView.cpp's staging exactly. Duplicated deliberately and
// noisily: this tool asserts the view, so silently sharing the view's
// constants would make it assert itself.
constexpr double kLaneY      = -table::half_width * 0.55;
constexpr double kBreakSpeed = 2.0;

std::vector<Ball> table_for(const std::string& shot) {
    if (shot == "break") return break_table(kBreakSpeed);

    const double R = phys::ball_radius;
    Ball cue = Ball::at(0, table::head_spot_x, kLaneY);
    if (shot == "stun") {
        cue.v = Vec3{0.68, 0.0, 0.0};
    } else if (shot == "draw") {
        cue.v = Vec3{0.55, 0.0, 0.0};
        cue.w = Vec3{0.0, -2.0 * 5.0 * 0.55 / (2.0 * R), 0.0};
    } else if (shot == "follow") {
        cue.v = Vec3{0.50, 0.0, 0.0};
        cue.w = Vec3{0.0, 1.5 * 0.50 / R, 0.0};
    }

    std::vector<Ball> balls;
    balls.push_back(cue);
    for (const Ball& b : rack_8ball()) balls.push_back(b);
    return balls;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string shot = (argc > 1) ? argv[1] : "stun";
    if (shot != "stun" && shot != "draw" && shot != "follow" && shot != "break") {
        std::fprintf(stderr, "usage: dump_finals <stun|draw|follow|break>\n");
        return 2;
    }

    const Shot sh = simulate(table_for(shot), 0);

    int hits = 0;
    for (const Event& e : sh.result.events)
        if (e.type == EventType::BallBall) ++hits;

    std::printf("# shot=%s duration=%.4f events=%zu collisions=%d\n",
                shot.c_str(), sh.result.duration, sh.result.events.size(), hits);
    for (const Ball& b : sh.final_balls)
        std::printf("%d %.6f %.6f\n", b.id, b.r.x, b.r.y);
    return 0;
}
