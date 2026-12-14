#include "App.hpp"
#include "Shell.hpp"
#include "Appearance.hpp"
#include "Log.hpp"

#include <cstdlib>

namespace slate {

Glib::RefPtr<App> App::create() {
    log::init();   // area loggers up before anything logs
    return Glib::make_refptr_for_instance(new App());
}

App::App() : Gtk::Application("io.github.scott8420.Slate") {}

void App::on_activate() {
    // ── s17: THE DESKTOP'S LIGHT/DARK PREFERENCE, BEFORE ANY WINDOW EXISTS ──
    // Reported from use: Slate came up light on a dark Fedora 44 desktop. The
    // cause is not a bug in the window -- Slate has no stylesheet and every
    // chrome widget is stock. GTK4 simply does not follow the preference on
    // its own (see Appearance.hpp), and Slate never asked.
    //
    // Asking HERE, ahead of `new Shell()`, is the difference between starting
    // dark and starting light and repainting. A first frame in the wrong
    // colour is a flash the player sees every launch.
    appearance::follow_system();

    // The window icon, by name: the svg is compiled in (data/slate.gresource.xml)
    // and installed into hicolor, so it resolves either way.
    Gtk::Window::set_default_icon_name("io.github.scott8420.Slate");

    m_shell = new Shell();
    add_window(*m_shell);
    m_shell->build_ui();

    // ── ACCELERATORS, and why they arrived in s9 ────────────────────────────
    // The smoke has always driven the shot bar by clicking PIXEL COORDINATES
    // guessed from the window width. That worked for six sessions and broke the
    // moment this milestone added a row to the body: every button shifted, the
    // click meant for Reset landed on Pot, and the cue step that followed was
    // aiming across a table it thought had just been re-racked. It failed
    // correctly and for a reason that had nothing to do with the code under
    // test -- the most expensive kind of red.
    //
    // A key is an ADDRESS. Binding one per action makes the harness say which
    // verb it wants rather than where it believes the verb is drawn, which is
    // the same reasoning that makes widgets carry names (Named<W>) and the
    // pocket checker read the app's own published geometry rather than keeping
    // a copy. It is also, incidentally, what a person wants: a pool game where
    // the break is a keystroke.
    set_accel_for_action("win.reset",         "<Control>r");
    set_accel_for_action("win.shoot-stun",    "<Control>1");
    set_accel_for_action("win.shoot-draw",    "<Control>2");
    set_accel_for_action("win.shoot-follow",  "<Control>3");
    set_accel_for_action("win.shoot-english", "<Control>4");
    set_accel_for_action("win.shoot-bank",    "<Control>5");
    set_accel_for_action("win.shoot-pot",     "<Control>6");
    set_accel_for_action("win.shoot-break",   "<Control>b");
    // s10's verbs, on the same principle. A pool game where the break is a
    // keystroke is also a pool game a script can play a whole match through.
    set_accel_for_action("win.new-game",      "<Control>g");
    set_accel_for_action("win.save-match",    "<Control>s");
    set_accel_for_action("win.open-match",    "<Control>o");
    set_accel_for_action("win.watch-match",   "<Control>p");
    set_accel_for_action("win.undo-turn",     "<Control>z");
    set_accel_for_action("win.ball-in-hand",  "<Control>h");
    set_accel_for_action("win.call-pocket",   "<Control>k");
    set_accel_for_action("win.clear-call",    "<Control>l");
    // s20: the tip back to dead centre. Under the squared face curve the
    // centre is a four-pixel target, and a control a hand cannot reliably
    // return to is one a player stops using.
    set_accel_for_action("win.center-tip",    "<Control>e");
    // s11: the opponent takes a turn. An ACCELERATOR and not a button-only
    // verb, because a key is an address and a pixel is a guess about where an
    // address is drawn -- twice-learned, in s9 and again in s10.
    set_accel_for_action("win.opponent-turn", "<Control>t");

    // s14: the assist gets an address like everything else. A toggle only a
    // pointer can reach is a verb no harness can drive, which is exactly what
    // s13 spent a session retiring for the human strike.
    set_accel_for_action("win.show-paths",    "<Control>d");
    set_accel_for_action("win.show-rules",    "F1");
    set_accel_for_action("win.show-keys",     "F2");
    // s13: the human strike. A BARE Space, because that is what a person
    // reaches for and because the harness needs a key that means "shoot" and
    // nothing else. It is also the least defended accelerator in the app --
    // any focused widget that wants Space takes it first -- which is why Shell
    // installs two key controllers as a fallback rather than trusting this
    // line alone (Shell_bindings.cpp, and CANON: belt-and-braces controllers).
    set_accel_for_action("win.fire",          "space");
    set_accel_for_action("win.quit",          "<Control>q");

    // Open on a racked game, ready to break, rather than the practice table.
    // SLATE_PRACTICE=1 keeps the old start for the harnesses in tools/, whose
    // early steps measure the practice table.
    if (const char* p = std::getenv("SLATE_PRACTICE"); !(p && *p && *p != '0'))
        m_shell->activate_action("win.new-game");

    m_shell->present();
    if (auto lg = log::get(log::Area::App)) lg->info("Slate activated");
}

}  // namespace slate
