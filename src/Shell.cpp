#include "Shell.hpp"
#include "Log.hpp"
#include "Registry.hpp"

// Shell.cpp -- GLUE. The ctor and the ordered build_ui() pass live here; every
// other method body lives in a category file (see the index in Shell.hpp).

namespace slate {

Shell::Shell()
    : m_menu_button("shell.menu_button"),
      m_body("shell.body", Gtk::Orientation::VERTICAL),
      m_game_bar("shell.game_bar", Gtk::Orientation::HORIZONTAL),
      m_turn_label("shell.game.turn"),
      m_new_game("shell.game.new", "New game"),
      m_undo("shell.game.undo", "Undo turn"),
      m_save("shell.game.save", "Save"),
      m_open("shell.game.open", "Open"),
      m_watch("shell.game.watch", "Watch"),
      m_opponent("shell.game.opponent", "Opponent"),
      m_cue_bar("shell.cue_bar", Gtk::Orientation::HORIZONTAL),
      m_status_box("shell.status_box", Gtk::Orientation::VERTICAL),
      m_strike_readout("shell.cue.readout"),
      m_detail_label("shell.game.detail"),
      m_tip("shell.cue.tip"),
      // s13: the power and the trigger. Named like every other widget, because
      // Named<W> makes the alternative inexpressible -- this ctor did not
      // compile until these four lines existed, which is the invariant working
      // rather than a convention being remembered.
      m_power_box("shell.cue.power_box", Gtk::Orientation::VERTICAL),
      m_power_label("shell.cue.power_label"),
      m_power("shell.cue.power", Gtk::Orientation::HORIZONTAL),
      m_shoot("shell.cue.shoot", "Shoot"),
      m_table("shell.table") {
    set_name("shell.window");
}

Shell::~Shell() = default;

// The ordered pass: construct the shell, build the body, bind actions, paint.
// Each step is one call into a category file.
void Shell::build_ui() {
    build_shell();     // zone
    build_body();      // zone
    bind_actions();    // bindings

    if (auto lg = log::get(log::Area::Shell))
        lg->info("ready -- {} widget(s) registered", registry::size());
}

}  // namespace slate
