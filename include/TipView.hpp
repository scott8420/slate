#pragma once
#include "core/Strike.hpp"
#include "widgets/Widgets.hpp"

#include <string_view>

// ─────────────────────────────────────────────────────────────────────────────
// TipView -- the cue ball's face, as a control. WHERE ON THE BALL THE TIP GOES.
//
// The third of the strike's three controls, and the only one that is not about
// the table, which is why it is a separate widget rather than an overlay drawn
// in a corner of the cloth. That separation is structural rather than tidy: two
// widgets cannot be confused for one another by a pointer. An overlay would put
// "set the tip" and "aim the shot" on the SAME surface, and every click near the
// boundary would have to be adjudicated by hit-testing -- a masking layer
// between the gesture and its effect, in a project whose working rules name
// exactly that gap as where bugs live.
//
// ── IT KEEPS NO TRUTH ────────────────────────────────────────────────────────
//
// The offsets live in ONE place: TableView's pending `cue::Aim`. This widget is
// handed them back to draw and reports the face coordinates a pointer landed
// on; it never decides what they are, and it never reads back its own drawing.
// That is the same relation the ball on screen has to the timeline it is
// sampled from -- a display of a value held elsewhere, never stored back --
// and it is here for the same reason: two copies of one truth are free to
// drift, which is the bug that made the rack scenery until s3 and the pockets
// scenery until s6.
//
// The clamp is NOT here either. A pointer past the miscue limit is projected
// onto it by `cue::tip_from_face`, which is GTK-free and asserted; this widget
// draws the limit circle so the player can see the edge it is being held
// inside, and that is the whole of its opinion about the matter.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate {

class TipView : public widgets::DrawingArea {
public:
    explicit TipView(std::string_view name);

    // What to DRAW. Called by the owner whenever the pending strike changes,
    // including on reset and after a shot -- so a strike that arrived from
    // anywhere else (a replayed match, an AI) shows up here without this widget
    // needing to know where it came from.
    void set_offset(double vert, double side);

    // What the POINTER SAID, in face coordinates: fractions of the radius, `fx`
    // right and `fy` DOWN, unrotated and unflipped. The widget reports what it
    // measured in its own frame and resolves no sign conventions; those live in
    // cue::tip_from_face where the suite can reach them.
    sigc::signal<void(double, double)>& signal_tip() { return m_tip; }

    // s20: put the tip back on dead centre. Emits through the same signal a
    // press does, so the offsets keep one writer and this widget keeps none.
    void center();

private:
    // ── s10: THE FACE, IN THE COORDINATES A HARNESS CAN CLICK ───────────────
    // `report()` publishes the face in WIDGET coordinates, which is what the
    // check needs to verify a click AFTER it has landed. It is not what a
    // script needs to decide WHERE TO CLICK, and s10 is where that difference
    // cost something: adding one row to the shell's body re-seated this widget,
    // the smoke's guessed coordinate landed below the face centre instead of
    // above it, and a correct build reported "that is not follow".
    //
    // Same shape as s9's button click landing on the wrong button, one session
    // later, from the same kind of edit. So the widget publishes its face in
    // ROOT coordinates as well, once, and the harness computes the point it
    // wants instead of guessing where that point is drawn.
    void publish_geometry();
    bool m_published = false;

    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    void report(double px, double py);

    // Geometry of the drawn face, recomputed every draw and read by the
    // pointer handlers. One place, like the table's viewport.
    struct Face { double cx = 0.0, cy = 0.0, r = 1.0; };
    Face face(int w, int h) const;

    double m_vert = 0.0;      // a display cache of the owner's value
    double m_side = 0.0;
    sigc::signal<void(double, double)> m_tip;
};

}  // namespace slate
