#include "Shell.hpp"
#include "Log.hpp"
#include "Registry.hpp"

#include <glibmm/markup.h>
#include <glibmm/ustring.h>

#include <iomanip>

// Shell_handlers.cpp -- HANDLERS. Slot bodies: what a user action does.

namespace slate {

void Shell::on_shoot(TableView::Demo d) {  // handler: fire a demo shot
    m_table.shoot(d);
}

void Shell::on_reset() {  // handler: clear the table
    m_table.reset();
}

// ── s10: the played match ────────────────────────────────────────────────────
// Every body here is one call. The Shell knows the VERBS a match has and
// nothing about what they mean -- the meaning is `game::Session`'s, reached
// through TableView, which is the same code a replayed file runs through.
void Shell::on_new_game()     { m_table.new_game(); }         // handler
void Shell::on_save_match()   { m_table.save_match(); }       // handler
void Shell::on_open_match()   { m_table.open_match(); }       // handler
void Shell::on_watch_match()  { m_table.watch_match(); }      // handler
void Shell::on_undo_turn()    { m_table.undo_turn(); }        // handler
void Shell::on_ball_in_hand() { m_table.take_ball_in_hand(); }// handler
void Shell::on_call_pocket()  { m_table.cycle_call_pocket(); }// handler
void Shell::on_clear_call()   { m_table.clear_call(); }       // handler

void Shell::on_dump_registry() {  // handler: print the live widget tree
    registry::dump();
}

void Shell::on_tip(double fx, double fy) {  // handler: the ball-face widget moved
    // Straight through to the owner of the pending strike. The sign
    // conventions and the miscue clamp are applied there, in GTK-free code the
    // suite can reach; this handler deliberately does no arithmetic, so there
    // is no second place a mirrored axis could live.
    m_table.set_tip(fx, fy);
}

// ── s14: the opponent's hand ────────────────────────────────────────────────
// The action owns the level, the table owns the radians, and `aim_error_for`
// is the only place that converts between them.
void Shell::on_difficulty(const Glib::ustring& level) {  // handler: skill chosen
    m_difficulty_action->change_state(level);
    m_table.set_aim_error(aim_error_for(level));
}

void Shell::on_ruleset(const Glib::ustring& which) {  // handler: which game
    m_ruleset_action->change_state(which);
    m_table.set_ruleset(ruleset_for(which));
    // If the window is open, it is showing the OTHER ruleset's page.
    if (m_rules_win.get_visible())
        m_rules_text.set_text(rules::describe(m_table.ruleset()));
}

void Shell::on_about() {  // handler: the About box
    m_about.set_transient_for(*this);
    m_about.present();
}

void Shell::on_show_rules() {  // handler: print the rules
    m_rules_text.set_text(rules::describe(m_table.ruleset()));
    m_rules_win.set_transient_for(*this);
    m_rules_win.present();
}

// ── s14: the assist ─────────────────────────────────────────────────────────
// Reads the action's own state, flips it, writes it back, tells the view. The
// action is the one home for the answer; the view is told and does not vote.
void Shell::on_show_paths() {  // handler: the assist, toggled
    bool on = false;
    m_paths_action->get_state(on);
    on = !on;
    m_paths_action->change_state(on);
    m_table.set_show_paths(on);
}

// s21: the same one-writer shape as `on_show_paths` above -- the action holds
// the state, the view is TOLD, and the view keeps no opinion it could disagree
// with. Turning it on mid-game arms immediately if the machine is already at
// the table; see TableView::set_auto_opponent.
void Shell::on_auto_opponent() {  // handler: it plays itself, toggled
    bool on = false;
    m_auto_action->get_state(on);
    on = !on;
    m_auto_action->change_state(on);
    m_table.set_auto_opponent(on);
    if (auto lg = log::get(log::Area::Shell))
        lg->info("opponent: auto-play {}", on ? "ON" : "OFF");
}

void Shell::on_aim_changed() {  // handler: the pending strike changed
    // Both displays refresh FROM the one truth. The ball-face widget is told
    // what to draw rather than remembering what it reported, so a strike that
    // arrived from anywhere else -- a reset, a respot, a replayed match, an AI
    // -- shows up here without any of them knowing this widget exists.
    const cue::Aim& a = m_table.aim();
    m_tip.set_offset(a.pending.vert, a.pending.side);

    // s14: the turn rides the SAME signal, for the same reason -- one truth,
    // read by every display, so a label cannot go stale against the table it
    // describes. Escaped, because a group name is composed into markup.
    m_turn_label.set_markup(
        "<span size='x-large' weight='bold'>"
        + Glib::Markup::escape_text(m_table.turn_summary())
        + "</span>");

    // The second line of the same truth, from the same signal.
    m_detail_label.set_text(m_table.status_detail());

    m_strike_readout.set_text(Glib::ustring::compose(
        "aim %1 deg    speed %2 m/s    tip (%3, %4)    offset %5 R of %6",
        Glib::ustring::format(std::fixed, std::setprecision(1),
                              a.pending.aim * 180.0 / M_PI),
        Glib::ustring::format(std::fixed, std::setprecision(2),
                              cue::speed_from_backswing(a.backswing)),
        Glib::ustring::format(std::fixed, std::setprecision(2), a.pending.vert),
        Glib::ustring::format(std::fixed, std::setprecision(2), a.pending.side),
        Glib::ustring::format(std::fixed, std::setprecision(3),
                              a.pending.offset()),
        Glib::ustring::format(std::fixed, std::setprecision(2),
                              core::Strike::miscue_limit)));
}

void Shell::on_trace_physics() {  // handler: physics area -> TRACE
    // The runtime toggle CANON's logging entry exists for: turn the suspect
    // area up, reproduce, read the trace. Every subsequent shot prints its
    // full event list with exact transition times.
    log::set_level(log::Area::Physics, spdlog::level::trace);
    if (auto lg = log::get(log::Area::Physics))
        lg->info("physics area at TRACE -- take a shot");
}

void Shell::on_opponent_turn() {  // handler: it takes a turn
    m_table.opponent_turn();
}

void Shell::on_center_tip() {  // handler: the tip, back to centre
    // Straight to the widget, which reports through the same signal a press
    // does. The alternative -- reaching into the view and zeroing the pending
    // offsets -- would give the tip a SECOND writer, which is the exact shape
    // of s13's two power bugs (TipView.hpp: it keeps no truth).
    m_tip.center();
}

// ── s13: the cue's power and trigger ────────────────────────────────────────

void Shell::on_power() {  // handler: the slider moved
    // The widget reports PERCENT and `cue::Aim` wants a FRACTION. The division
    // is the whole of the conversion and it happens once, here, at the seam --
    // the slider is in the widget's units on one side and the cue's units on
    // the other, and nothing downstream sees a percentage again.
    m_table.set_power(m_power.get_value() / 100.0);
}

void Shell::on_fire() {  // handler: strike, from anywhere
    // One line, and that is the point: the button, the accelerator, the Space
    // fallback and any future script all land here, and here does nothing but
    // hand the verb to the view that owns the pending strike. A handler that
    // did its own checking would be a second opinion about whether a shot is
    // legal, and the view already asks the session.
    m_table.fire();
}

bool Shell::on_space(guint keyval, guint, Gdk::ModifierType state) {  // bindings: Space, arrows, WASD
    // The aim and ball-in-hand keys ride the same capture-phase controllers as
    // Space, for the same reason: the power slider would otherwise take the
    // arrow keys for itself whenever it has focus. Bare or with Shift (fine).
    {
        const auto other = state & (Gdk::ModifierType::CONTROL_MASK
                                  | Gdk::ModifierType::ALT_MASK);
        const bool fine  = (state & Gdk::ModifierType::SHIFT_MASK)
                           == Gdk::ModifierType::SHIFT_MASK;
        if (other == static_cast<Gdk::ModifierType>(0)) {
            const double deg  = fine ? 0.1 : 1.0;    // aim step
            const double step = fine ? 0.002 : 0.02; // cue ball step, metres
            switch (keyval) {
            case GDK_KEY_Left:  m_table.turn_aim( deg); return true;
            case GDK_KEY_Right: m_table.turn_aim(-deg); return true;
            case GDK_KEY_w: case GDK_KEY_W: m_table.nudge_cue( 0, -1, step); return true;
            case GDK_KEY_s: case GDK_KEY_S: m_table.nudge_cue( 0,  1, step); return true;
            case GDK_KEY_a: case GDK_KEY_A: m_table.nudge_cue(-1,  0, step); return true;
            case GDK_KEY_d: case GDK_KEY_D: m_table.nudge_cue( 1,  0, step); return true;
            case GDK_KEY_Return: case GDK_KEY_KP_Enter:
                activate_action("win.ball-in-hand"); return true;
            default: break;
            }
        }
    }

    if (keyval != GDK_KEY_space) return false;

    // A modifier means somebody meant something else by it. Bare Space only.
    const auto mods = state & (Gdk::ModifierType::CONTROL_MASK
                             | Gdk::ModifierType::ALT_MASK
                             | Gdk::ModifierType::SHIFT_MASK);
    if (mods != static_cast<Gdk::ModifierType>(0)) return false;

    activate_action("win.fire");
    return true;   // claimed, so the sibling controller cannot fire it twice
}

}  // namespace slate
