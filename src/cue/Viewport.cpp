#include "cue/Viewport.hpp"

#include <algorithm>
#include <cmath>

namespace slate::cue {

using core::Vec3;
namespace phys  = core::phys;
namespace table = core::table;

void Viewport::fit(int widget_w, int widget_h) {
    // Leave room for the rails and a margin, then take the tighter of the two
    // fits so the table's 2:1 aspect is preserved rather than stretched.
    const double margin = 24.0;

    // Two reserved bands, and the table is centred BETWEEN them rather than in
    // the widget.
    const double top_band    = tray_band;
    const double bottom_band = hud_band;

    const double avail_w = static_cast<double>(widget_w) - 2.0 * margin;
    const double avail_h = static_cast<double>(widget_h)
                         - top_band - bottom_band - 2.0 * margin;
    const double sx = avail_w / (table::length + 4.0 * phys::ball_radius);
    const double sy = avail_h / (table::width  + 4.0 * phys::ball_radius);
    scale = std::max(1.0, std::min(sx, sy));
    cx = widget_w * 0.5;
    cy = top_band + 0.5 * (static_cast<double>(widget_h) - top_band - bottom_band);
}

void Viewport::to_px(const Vec3& p, double& px, double& py) const {
    px = cx + p.x * scale;
    py = cy - p.y * scale;      // the Y flip, in its one and only home
}

Vec3 Viewport::to_table(double px, double py) const {
    return Vec3{(px - cx) / scale, (cy - py) / scale, phys::ball_radius};
}

bool Viewport::round_trips(const Vec3& p, double tol) const {
    double px = 0.0, py = 0.0;
    to_px(p, px, py);
    const Vec3 back = to_table(px, py);
    return std::fabs(back.x - p.x) < tol && std::fabs(back.y - p.y) < tol;
}

}  // namespace slate::cue
