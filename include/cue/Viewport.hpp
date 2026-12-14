#pragma once
#include "core/Units.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// cue/Viewport -- table-metres <-> widget-px, and the ONE place the factor
// lives.
//
// ── WHY THIS FILE MOVED IN s9 ────────────────────────────────────────────────
//
// This struct spent five sessions inside `TableView.hpp`, which includes
// gtkmm. Nothing in it ever touched a toolkit -- it is six numbers and a
// multiply -- but its HEADER did, so it could not be named from anywhere that
// had no display, and the selftest could not reach it. The one place the
// project's most-warned-about factor lives was the one place the suite could
// not assert on. It was tested by an assert inside `TableView::draw()`, which
// runs only when a window is open, which is to say: not in the suite, not in
// CI, and not at all in the environment the core is proud of building in.
//
// The moment s9 needed to turn a MOUSE POSITION into a strike, that stopped
// being a curiosity. `to_table()` is the first half of every gesture in the
// game, it has had no caller since s3, and it was untestable. So it moved --
// not for tidiness, but because the seam the build graph enforces (no gtkmm on
// slate_core's link line) turns out to have a second citizen on the head's
// side of it: THE ARITHMETIC OF A HEAD IS NOT THE HEAD.
//
// CANON's three-spaces entry warns that the moment the px-per-metre factor
// stops being 1.0, every site that mixed the two spaces is wrong. The defence
// has always been that there is exactly one such site. What s9 adds is that
// the one site is now checkable without a screen.
//
// It also owns the Y FLIP: table +y points left along the table, screen +y
// points down. That inversion lives here and nowhere else -- a leaked Y flip
// is one of the classic ways geometry lands mirrored, and in a game where the
// player aims with a mouse it would land as "left english goes right", which
// is the kind of bug that gets argued about instead of measured.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::cue {

// The two reserved bands, in widget-px: the potted tray along the top, the HUD
// readout along the bottom. Reserved unconditionally, empty tray or not, so the
// table does not jump down the instant the first ball drops. Here rather than
// in the drawing code because `fit()` has to subtract them and the drawing code
// has to lay out inside them, and a number two functions must agree on belongs
// in one place.
inline constexpr double tray_band = 48.0;
inline constexpr double hud_band  = 48.0;

struct Viewport {
    double scale = 1.0;          // px per metre
    double cx    = 0.0;          // widget-px of the table centre
    double cy    = 0.0;

    void fit(int widget_w, int widget_h);

    void       to_px(const core::Vec3& p, double& px, double& py) const;
    core::Vec3 to_table(double px, double py) const;

    // Round-trip check, used by the view's own sanity assert and now by the
    // suite. A forward mapping without its inverse is half a pump (CANON).
    bool round_trips(const core::Vec3& p, double tol = 1e-9) const;
};

}  // namespace slate::cue
