#pragma once
#include "widgets/Named.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/label.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/scale.h>

// The wrapper aliases. Widen on demand, not for symmetry (CANON) -- this list
// is exactly what s1 constructs, and each new line is the whole cost of making
// another GTK widget name-mandatory in Slate's app code.
namespace slate::widgets {

using Box         = Named<Gtk::Box>;
using Button      = Named<Gtk::Button>;
using DrawingArea = Named<Gtk::DrawingArea>;
using Label       = Named<Gtk::Label>;
using MenuButton  = Named<Gtk::MenuButton>;
// s13, first site: the power slider. Widened here rather than added ahead of
// demand, per CANON -- the call site that needed it is what explains it.
using Scale       = Named<Gtk::Scale>;

}  // namespace slate::widgets
