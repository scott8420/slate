#include "TipView.hpp"
#include "cue/Aim.hpp"
#include "Log.hpp"

#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/gesturedrag.h>
#include <gtkmm/window.h>

#include <algorithm>
#include <cmath>

namespace slate {

namespace {

// The drawn face leaves a margin so the limit circle and a tip sitting on it
// are not clipped by the widget edge.
constexpr double kMargin = 10.0;
constexpr int    kSide   = 132;      // widget-px, square

}  // namespace

TipView::TipView(std::string_view name)
    : widgets::DrawingArea(name) {
    set_draw_func(sigc::mem_fun(*this, &TipView::draw));
    set_content_width(kSide);
    set_content_height(kSide);
    set_valign(Gtk::Align::CENTER);
    set_tooltip_text("Where the tip meets the cue ball -- drag to place it. "
                     "The outer ring is the miscue limit.");

    // A press anywhere on the face sets the tip; a drag slides it. Both report
    // the same way, so holding and moving is continuous rather than a series of
    // jumps -- which matters because a quarter of a radius is four pixels here.
    auto drag = Gtk::GestureDrag::create();
    drag->signal_drag_begin().connect([this, drag](double x, double y) {
        report(x, y);
    });
    drag->signal_drag_update().connect([this, drag](double dx, double dy) {
        double sx = 0.0, sy = 0.0;
        drag->get_start_point(sx, sy);
        report(sx + dx, sy + dy);
    });
    add_controller(drag);

    // ── s20: BACK TO DEAD CENTRE, ON A DOUBLE-CLICK ─────────────────────────
    // Asked for with the face remap, and it is the same request: a control the
    // player can put anywhere needs a way back to the one position they will
    // want most often. Dead centre is a four-pixel target under a squared
    // curve -- reachable by hand and not reliably, which is the definition of
    // a control that needs a reset.
    //
    // It goes through `report()` like every other press, so the offsets still
    // have exactly one writer and this widget still keeps no truth of its own
    // (see the header). A double-click that assigned m_vert/m_side directly
    // would be this file holding an opinion about the strike, which is the
    // whole thing the header promises it does not do.
    auto click = Gtk::GestureClick::create();
    click->signal_pressed().connect([this](int n_press, double, double) {
        if (n_press == 2) report(get_width() * 0.5, get_height() * 0.5);
    });
    add_controller(click);
}

// The same reset, as an address rather than a gesture -- so a menu item, an
// accelerator and a harness can all reach it. s9's lesson, applied on the way
// in: a key is an address and a pixel is a guess about where an address is
// drawn.
void TipView::center() {
    report(get_width() * 0.5, get_height() * 0.5);
}

void TipView::set_offset(double vert, double side) {
    m_vert = vert;
    m_side = side;
    queue_draw();
}

TipView::Face TipView::face(int w, int h) const {
    Face f;
    f.cx = w * 0.5;
    f.cy = h * 0.5;
    f.r  = std::max(1.0, 0.5 * std::min(w, h) - kMargin);
    return f;
}

void TipView::report(double px, double py) {
    const Face f = face(get_width(), get_height());
    // Face coordinates: fractions of the radius, right and DOWN. No sign
    // convention is applied here -- see the header.
    const double fx = (px - f.cx) / f.r;
    const double fy = (py - f.cy) / f.r;

    // PUBLISH THE FACE, the same way TableView publishes the pocket geometry
    // for tools/verify_pockets.py. A harness driving this widget otherwise has
    // to GUESS where the face centre is and how big it is -- and s9's first
    // attempt at exactly that check asserted a vert it had guessed rather than
    // the mapping it meant to test, then failed on a correct strike. With the
    // face published, the harness can compute the strike this click MUST
    // produce and assert it, which tests the two sign conventions, the miscue
    // clamp and the whole signal path in one line.
    if (auto lg = log::get(log::Area::View))
        lg->info("tip: face {:.2f} {:.2f} r {:.2f} -> fx {:.9f} fy {:.9f}",
                 f.cx, f.cy, f.r, fx, fy);

    m_tip.emit(fx, fy);
}

// Once, at the first draw, when the allocation is real. `compute_bounds`
// against the root widget is the toolkit's own answer to "where is this drawn",
// which is the point: the harness reads an address the app computed rather than
// one it inferred from the window size.
void TipView::publish_geometry() {
    if (m_published) return;
    auto* root = dynamic_cast<Gtk::Widget*>(get_root());
    if (!root) return;

    const Face f = face(get_width(), get_height());
    double rx = 0.0, ry = 0.0;
    if (!translate_coordinates(*root, f.cx, f.cy, rx, ry)) return;

    m_published = true;
    if (auto lg = log::get(log::Area::View))
        lg->info("tip: geometry centre {:.2f} {:.2f} r {:.2f}", rx, ry, f.r);
}

void TipView::draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    const Face f = face(w, h);
    publish_geometry();

    // ── the ball ────────────────────────────────────────────────────────────
    auto grad = Cairo::RadialGradient::create(f.cx - f.r * 0.35, f.cy - f.r * 0.4,
                                              f.r * 0.05,
                                              f.cx, f.cy, f.r * 1.25);
    grad->add_color_stop_rgb(0.0, 1.00, 1.00, 0.98);
    grad->add_color_stop_rgb(1.0, 0.72, 0.71, 0.66);
    cr->set_source(grad);
    cr->arc(f.cx, f.cy, f.r, 0.0, 2.0 * M_PI);
    cr->fill();

    // ── the miscue limit IS the rim now (s20) ───────────────────────────────
    // It used to be a ring at half the radius with dead travel outside it.
    // The rim is the limit, so the ring and the edge of the control are the
    // same circle -- drawn in the limit's own colour, over the rim below, so
    // the thing the player is being held inside is still the thing they see.
    //
    // Two rings at a quarter and a half of the face mark where a QUARTER and
    // a HALF of the maximum english sit. Under the squared curve those are at
    // 0.5 and 0.71 of the way out, which is not somewhere an eye would guess,
    // and a control whose response the player has to infer from feel is a
    // control they will under-use. Same argument as drawing the limit at all.
    cr->set_source_rgba(0.55, 0.55, 0.55, 0.35);
    cr->set_line_width(1.0);
    for (const double frac : {0.25, 0.5}) {
        cr->arc(f.cx, f.cy, f.r * std::sqrt(frac), 0.0, 2.0 * M_PI);
        cr->stroke();
    }

    // ── natural roll ────────────────────────────────────────────────────────
    // vert = 0.4, EXACTLY, and no constant in the project can move it. The one
    // tip offset on the face that is a theorem rather than a calibration, so it
    // is marked as a tick rather than a ring.
    //
    // s20: placed through the SAME inverse the tip is drawn through, so the
    // tick and the tip cannot end up on different maps. It used to be
    // `f.r * natural_roll` -- correct only while the face was linear in the
    // offset, and silently wrong the moment the curve arrived.
    core::Strike roll{};
    roll.vert = core::Strike::natural_roll;
    double rfx = 0.0, rfy = 0.0;
    cue::face_from_tip(roll, rfx, rfy);
    const double nr = f.r * -rfy;
    cr->set_source_rgba(0.20, 0.45, 0.75, 0.9);
    cr->set_line_width(1.5);
    cr->move_to(f.cx - 5.0, f.cy - nr);
    cr->line_to(f.cx + 5.0, f.cy - nr);
    cr->stroke();

    // ── the crosshair ───────────────────────────────────────────────────────
    cr->set_source_rgba(0.35, 0.35, 0.35, 0.5);
    cr->set_line_width(1.0);
    cr->move_to(f.cx - f.r, f.cy);  cr->line_to(f.cx + f.r, f.cy);
    cr->move_to(f.cx, f.cy - f.r);  cr->line_to(f.cx, f.cy + f.r);
    cr->stroke();

    // ── the tip ─────────────────────────────────────────────────────────────
    // s20: through `cue::face_from_tip`, which is the inverse of the map the
    // pointer went out through -- the sign conventions AND the squared curve,
    // undone in the one place that owns both. This file used to undo the signs
    // itself with two minus signs, which was right for exactly as long as the
    // forward map was linear. A widget that undoes half of a mapping is a
    // second opinion about that mapping (CANON: one factor, one truth).
    core::Strike shown{};
    shown.vert = m_vert;
    shown.side = m_side;
    double sfx = 0.0, sfy = 0.0;
    cue::face_from_tip(shown, sfx, sfy);
    const double tx = f.cx + sfx * f.r;
    const double ty = f.cy + sfy * f.r;

    // A tip is roughly a quarter of a radius across (Strike.hpp), so it is
    // drawn at that size rather than as a dot -- the contact patch is a real
    // fraction of the face and drawing it smaller would suggest a precision the
    // shot does not have.
    cr->set_source_rgba(0.20, 0.55, 0.35, 0.95);
    cr->arc(tx, ty, f.r * 0.125, 0.0, 2.0 * M_PI);
    cr->fill();
    cr->set_source_rgba(0.10, 0.10, 0.10, 0.8);
    cr->set_line_width(1.0);
    cr->arc(tx, ty, f.r * 0.125, 0.0, 2.0 * M_PI);
    cr->stroke();

    // ── the rim ─────────────────────────────────────────────────────────────
    cr->set_source_rgba(0.15, 0.15, 0.15, 0.55);
    cr->arc(f.cx, f.cy, f.r, 0.0, 2.0 * M_PI);
    cr->stroke();
}

}  // namespace slate
