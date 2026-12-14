#pragma once
#include "widgets/Widgets.hpp"

#include <gtkmm/linkbutton.h>
#include <gtkmm/image.h>
#include <gtkmm/window.h>

// AboutWindow -- the app's About box. A plain Gtk::Window rather than
// Gtk::AboutDialog (deprecated in GTK4), built once by the Shell and
// re-presented: the close button hides it, so it never re-registers its
// named children mid-session -- the same lifetime as the rules window.
namespace slate {

class AboutWindow : public Gtk::Window {
public:
    AboutWindow();

private:
    widgets::Box    m_page;
    Gtk::Image      m_logo;
    widgets::Label  m_name;
    widgets::Label  m_tagline;
    widgets::Label  m_version;
    widgets::Label  m_copyright;
    Gtk::LinkButton m_link;
    widgets::Button m_close;
};

}  // namespace slate
