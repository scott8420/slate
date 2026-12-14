#include "AboutWindow.hpp"

#include <gtkmm/headerbar.h>

#ifndef SLATE_VERSION
#define SLATE_VERSION "0.1.0"
#endif

namespace slate {

AboutWindow::AboutWindow()
    : m_page(widgets::unregistered, "about.page", Gtk::Orientation::VERTICAL)
    , m_name(widgets::unregistered, "about.name")
    , m_tagline(widgets::unregistered, "about.tagline",
                "Eight-ball pool on exact, deterministic physics.")
    , m_version(widgets::unregistered, "about.version", "Version " SLATE_VERSION)
    , m_copyright(widgets::unregistered, "about.copyright")
    , m_link("https://github.com/scott8420/slate", "github.com/scott8420/slate")
    , m_close(widgets::unregistered, "about.close", "Close") {
    set_title("About Slate");
    set_modal(true);
    set_resizable(false);
    set_default_size(380, -1);
    set_hide_on_close(true);

    auto* hb = Gtk::make_managed<Gtk::HeaderBar>();
    hb->set_show_title_buttons(true);
    set_titlebar(*hb);

    m_page.set_spacing(8);
    m_page.set_margin(28);
    m_page.set_margin_top(12);
    m_page.set_halign(Gtk::Align::CENTER);

    m_logo.set_from_icon_name("io.github.scott8420.Slate");
    m_logo.set_pixel_size(128);
    m_page.append(m_logo);

    m_name.set_markup("<span size='xx-large' weight='bold'>Slate</span>");
    m_page.append(m_name);

    m_tagline.set_wrap(true);
    m_tagline.set_justify(Gtk::Justification::CENTER);
    m_tagline.set_max_width_chars(36);
    m_page.append(m_tagline);

    m_version.add_css_class("dim-label");
    m_page.append(m_version);

    m_copyright.set_markup("© 2026 Scott\nMIT licence");
    m_copyright.set_justify(Gtk::Justification::CENTER);
    m_copyright.add_css_class("dim-label");
    m_copyright.set_margin_top(6);
    m_page.append(m_copyright);

    m_page.append(m_link);

    m_close.add_css_class("suggested-action");
    m_close.set_halign(Gtk::Align::CENTER);
    m_close.set_margin_top(6);
    m_close.signal_clicked().connect([this]() { close(); });
    m_page.append(m_close);

    set_child(m_page);
}

}  // namespace slate
