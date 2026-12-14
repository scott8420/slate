#include "Shell.hpp"

#include <gtkmm/headerbar.h>

// Shell_zones.cpp -- ZONES. Construction of the named regions.

namespace slate {

void Shell::build_shell() {  // zone: window + header
    set_title("Slate");
    set_default_size(940, 640);

    auto header = Gtk::make_managed<Gtk::HeaderBar>();
    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    header->pack_end(m_menu_button);

    // The About button, at the left like the other apps: the one-colour
    // 8-ball, compiled in with the app icon (data/slate.gresource.xml).
    m_about_button.set_icon_name("slate-logo-symbolic");
    m_about_button.set_tooltip_text("About Slate");
    m_about_button.set_action_name("win.about");
    header->pack_start(m_about_button);
    set_titlebar(*header);
}

void Shell::build_body() {  // zone: table view + shot bar
    m_table.set_hexpand(true);
    m_table.set_vexpand(true);

    // s14: the demo row is gone. The actions live on in the Demo submenu --
    // see build_menu(). Nothing about the shots themselves changed.

    // ── s9: the cue's own bar ───────────────────────────────────────────────
    // The ball-face widget and a readout of the pending strike, above the demo
    // buttons. Separate from the shot bar because the demos and the cue are two
    // different things: a demo is a staged physics exhibit, and the cue is a
    // player. They will not stay side by side forever -- the demos are a
    // diagnostic surface and the cue is the game -- but naming the split now
    // costs one Box (CANON: vocabulary first, file layout second).
    m_strike_readout.set_wrap(true);
    m_strike_readout.set_xalign(1.0);      // s14: right-aligned in its column
    m_strike_readout.set_hexpand(true);
    m_strike_readout.add_css_class("dim-label");

    // ── s13: THE POWER SLIDER ───────────────────────────────────────────────
    // Range is 0..100 in PERCENT OF A FULL BACKSWING, not m/s, because the
    // curve between them is squared and a slider labelled in m/s would be
    // wildly non-linear under the hand. What the number means is stated on the
    // readout beside it, which shows both the percent and the speed it implies
    // -- so the calibration is visible rather than hidden in the widget.
    //
    // 50% is the default because it is a firm positional shot (2.25 m/s) and
    // not a break, and because a slider that starts at zero makes the first
    // press of Shoot do nothing, which is the shape of bug this session exists
    // to stop shipping.
    m_power.set_range(0.0, 100.0);
    m_power.set_increments(1.0, 10.0);
    m_power.set_value(50.0);
    m_power.set_draw_value(true);
    m_power.set_value_pos(Gtk::PositionType::RIGHT);
    m_power.set_hexpand(true);
    m_power.set_size_request(220, -1);

    m_power_label.set_text("Power");
    m_power_label.set_xalign(0.0);

    m_power_box.set_orientation(Gtk::Orientation::VERTICAL);
    m_power_box.set_spacing(2);
    m_power_box.set_valign(Gtk::Align::CENTER);
    m_power_box.append(m_power_label);
    m_power_box.append(m_power);

    // The trigger. A button AND an accelerator, which is s9's lesson applied on
    // the way in: a key is an address and a pixel is a guess about where an
    // address is drawn. Both reach `win.fire`, so the person's path and the
    // harness's are ONE address rather than two implementations.
    m_shoot.set_label("Shoot");
    m_shoot.set_action_name("win.fire");
    m_shoot.set_tooltip_text("Strike the cue ball (Space)");
    m_shoot.add_css_class("suggested-action");
    m_shoot.set_valign(Gtk::Align::CENTER);

    // ── s14: the turn, in the corner that had the room ──────────────────────
    // Right-aligned and largest in the window, because the one thing a player
    // needs between shots is whose shot it is and what they are on. It sat at
    // the head of the game bar first, where it shared a row with six buttons;
    // the bottom right was empty apart from a line of tip diagnostics, which
    // is a lot of the widest space in the window spent on the least of it.
    m_turn_label.set_xalign(1.0);
    m_turn_label.set_hexpand(true);
    m_turn_label.set_markup("<span size='x-large' weight='bold'>Practice table"
                            "  --  New game to keep score</span>");

    m_status_box.set_spacing(2);
    m_status_box.set_valign(Gtk::Align::CENTER);
    m_status_box.set_hexpand(true);
    m_detail_label.set_xalign(1.0);
    m_detail_label.set_hexpand(true);
    m_detail_label.set_wrap(true);

    m_status_box.append(m_turn_label);
    m_status_box.append(m_detail_label);
    m_status_box.append(m_strike_readout);

    m_cue_bar.set_spacing(14);
    m_cue_bar.set_margin(10);
    m_cue_bar.append(m_tip);
    m_cue_bar.append(m_power_box);
    m_cue_bar.append(m_shoot);
    m_cue_bar.append(m_status_box);

    m_new_game.set_action_name("win.new-game");
    m_undo.set_action_name("win.undo-turn");
    m_save.set_action_name("win.save-match");
    m_open.set_action_name("win.open-match");
    m_watch.set_action_name("win.watch-match");
    m_opponent.set_action_name("win.opponent-turn");

    m_game_bar.set_spacing(8);
    m_game_bar.set_margin(10);
    m_game_bar.set_halign(Gtk::Align::CENTER);
    m_game_bar.append(m_new_game);
    m_game_bar.append(m_undo);
    m_game_bar.append(m_save);
    m_game_bar.append(m_open);
    m_game_bar.append(m_watch);
    m_game_bar.append(m_opponent);

    // ── s14: the rules window ───────────────────────────────────────────────
    // Built once and re-presented, so it keeps its size and does not stack up
    // one window per menu click.
    m_rules_text.set_xalign(0.0);
    m_rules_text.set_yalign(0.0);
    m_rules_text.set_margin(16);
    m_rules_text.set_selectable(true);
    m_rules_scroll.set_child(m_rules_text);
    m_rules_scroll.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    m_rules_win.set_title("Slate rules");
    m_rules_win.set_default_size(560, 620);
    m_rules_win.set_hide_on_close(true);
    m_rules_win.set_child(m_rules_scroll);

    m_body.append(m_table);
    m_body.append(m_cue_bar);
    m_body.append(m_game_bar);
    set_child(m_body);
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone: hamburger model
    auto menu = Gio::Menu::create();

    // ── s14: the demos, one level down ──────────────────────────────────────
    // A SUBMENU rather than a section, so the hamburger's top level reads as
    // the game's verbs and the diagnostics are a deliberate step away. Every
    // action is the one the retired button carried, unchanged.
    auto shots = Gio::Menu::create();
    shots->append("Stun shot",    "win.shoot-stun");
    shots->append("Draw shot",    "win.shoot-draw");
    shots->append("Follow shot",  "win.shoot-follow");
    shots->append("English shot", "win.shoot-english");
    shots->append("Bank shot",    "win.shoot-bank");
    shots->append("Pot",          "win.shoot-pot");
    shots->append("Break",        "win.shoot-break");
    shots->append("Reset table",  "win.reset");
    menu->append_submenu("Demo", shots);

    // The assist. A stateful action, so this draws as a checkbox and the menu
    // cannot disagree with the view about whether the lines are on.
    auto view = Gio::Menu::create();
    view->append("Ball paths", "win.show-paths");
    view->append("Key hints", "win.show-keys");
    view->append("Details", "win.show-details");
    // s21: a stateful action, so this draws as a checkbox for the same reason
    // Ball paths does -- the menu cannot disagree with the view about whether
    // the opponent is playing itself.
    view->append("Opponent plays itself", "win.auto-opponent");
    menu->append_section(view);

    // s14: how well the opponent shoots. Radio items, so the menu shows which
    // one is live and the state has a single home.
    auto skill = Gio::Menu::create();
    skill->append("Loose",                 "win.difficulty::loose");
    skill->append("Club",                  "win.difficulty::club");
    skill->append("Sharp",                 "win.difficulty::sharp");
    skill->append("Perfect (never misses)", "win.difficulty::perfect");
    menu->append_submenu("Opponent skill", skill);

    // ── s14: WHICH GAME WE ARE PLAYING, AND WHAT THAT MEANS ─────────────────
    // Radio items for the ruleset and one item that prints it. The page is
    // GENERATED by rules::describe() from the RuleSet the adjudicator reads,
    // so the window cannot describe a game the code is not playing -- which is
    // the whole reason it is not a hand-written help file.
    //
    // Named "Rules" and not "Game": there is already a game SECTION above
    // carrying New game / Undo / Save, and two things called Game in one menu
    // is one more than a person can navigate.
    auto rules_menu = Gio::Menu::create();
    rules_menu->append("Bar -- slop, call the 8",       "win.ruleset::bar");
    rules_menu->append("WPA -- call every shot",        "win.ruleset::wpa");
    rules_menu->append("House -- slop, 8 on the break", "win.ruleset::house");
    rules_menu->append("Show the rules... (F1)",        "win.show-rules");
    menu->append_submenu("Rules", rules_menu);

    auto game = Gio::Menu::create();
    game->append("New game",        "win.new-game");
    game->append("Undo turn",       "win.undo-turn");
    game->append("Ball in hand",    "win.ball-in-hand");
    game->append("Call pocket",     "win.call-pocket");
    game->append("Clear call",      "win.clear-call");
    game->append("Centre the tip",  "win.center-tip");
    game->append("Save match",      "win.save-match");
    game->append("Open match",      "win.open-match");
    game->append("Watch match",     "win.watch-match");
    menu->append_section(game);

    auto diag = Gio::Menu::create();
    diag->append("Dump registry",     "win.dump-registry");
    diag->append("Trace physics area", "win.trace-physics");
    menu->append_section(diag);

    auto app = Gio::Menu::create();
    app->append("About Slate", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace slate
