#pragma once
#include "TableView.hpp"
#include "TipView.hpp"
#include "AboutWindow.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/applicationwindow.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/window.h>
#include "rules/Rules.hpp"

#include <cstdlib>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the app window, AND the split-class exemplar.
//
// Split across TUs by CATEGORY OF CODE, not by feature (CANON: "vocabulary
// first, file layout second" + "the header is the index"). The split costs
// nothing while the parts are small and is a multi-session migration once the
// class is thousands of lines, so it is installed on day one. The header below
// IS the index -- every method carries a trailing `// category:` tag naming the
// file its body lives in.
//
// Vocabulary
// ----------
//   Zones    -- construction of named regions: window frame, header, the
//               table view, the shot bar.  File: src/Shell_zones.cpp
//   Bindings -- what is wired to what: Gio actions, accelerators.
//               File: src/Shell_bindings.cpp
//   Handlers -- slot bodies (on_*): what a user action actually does.
//               File: src/Shell_handlers.cpp
//   Glue     -- what stays in Shell.cpp: the ctor + build_ui()'s ordered pass.
//
// There is deliberately no Shell_helpers.cpp yet: s1 has no shared
// orchestration to put in it, and creating the file for symmetry would be a
// category with no members (CANON: widen on demand, not for symmetry).
//
// Finding things
// --------------
//   "Where is the window built?"      -> Shell_zones.cpp    (build_shell)
//   "Where are actions registered?"   -> Shell_bindings.cpp (bind_actions)
//   "What does 'Stun' do?"            -> Shell_handlers.cpp (on_shoot)
// ─────────────────────────────────────────────────────────────────────────────
namespace slate {

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                              // category: glue

private:
    // ── zones ───────────────────────────────────────────────────────────────
    void build_shell();                           // category: zone: window + header
    void build_body();                            // category: zone: table view + shot bar
    Glib::RefPtr<Gio::Menu> build_menu();         // category: zone: hamburger model

    // ── bindings ────────────────────────────────────────────────────────────
    void bind_actions();                          // category: bindings: win.* actions

    // ── handlers ────────────────────────────────────────────────────────────
    void on_shoot(TableView::Demo d);             // category: handler: fire a demo shot
    void on_reset();                              // category: handler: clear the table
    void on_dump_registry();                      // category: handler: print the live tree
    void on_tip(double fx, double fy);            // category: handler: the ball-face widget moved
    void on_aim_changed();                        // category: handler: the pending strike changed
    void on_trace_physics();                      // category: handler: physics area -> TRACE
    void on_show_paths();                         // category: handler: the assist, toggled
    void on_ruleset(const Glib::ustring& which);  // category: handler: which game
    void on_show_rules();                         // category: handler: print the rules
    void on_about();                              // category: handler: the About box

    // ── s14: ONE TABLE, so the menu and the session cannot disagree about
    // what "bar" means -- the same shape as aim_error_for() above.
    static rules::RuleSet ruleset_for(const Glib::ustring& which) {
        if (which == "wpa")   return rules::wpa_8ball();
        if (which == "house") return rules::house_8ball();
        return rules::bar_8ball();
    }
    void on_difficulty(const Glib::ustring& level);  // category: handler: the opponent's hand

    // ── s14: ONE TABLE, so the menu, the handler and the startup default
    // cannot disagree about what "club" means. The numbers are the suite's
    // own measurements: at 0.010 rad the player makes 72 of 124 called pots,
    // and every miss hands the table back.
    static double aim_error_for(const Glib::ustring& level) {
        if (level == "perfect") return 0.000;   // the oracle: never misses
        if (level == "sharp")   return 0.004;
        if (level == "club")    return 0.010;
        return 0.020;                           // "loose"
    }

    // ── s18: THE LEVEL A HARNESS CAN SET ────────────────────────────────────
    // `SLATE_DIFFICULTY=perfect`, honoured once at startup, and the third
    // member of a family that already existed: `SLATE_MATCH` (Session.hpp)
    // says where the match file goes, `SLATE_TRACE` (Log.cpp) says which areas
    // log at TRACE. This is deliberately NOT an accelerator.
    //
    // WHY IT HAD TO EXIST. tools/smoke.sh drives the opponent and then asserts
    // the join between "the player planned a pot" and "the narrative says a
    // ball dropped". Under `club` the opponent misses about 40% of its called
    // pots, so over the two or three turns the step drives, that assertion is
    // a coin flip wearing an assertion's clothes -- it passed for a session on
    // the turn ORDER happening to contain a made pot, and s16's continuation
    // fix changed the order. The question behind the check is real; it is only
    // structurally capable of failing FOR THE RIGHT REASON under the oracle,
    // which s14 keeps precisely as the instrument that proves the search works.
    //
    // WHY NOT AN ACCELERATOR, which was the other half of the fork. The
    // harness drives by key because a key is an address and a pixel is a guess
    // about where an address is drawn -- but that argument is about reaching
    // things a PLAYER reaches. Nobody has asked to change difficulty from the
    // keyboard, and growing the user-facing keymap to let a script in is the
    // tail wagging the dog. An env var is a harness-facing surface, and the
    // project already has two.
    //
    // UNKNOWN VALUES ARE IGNORED, not fatal and not silent: an unreadable
    // level falls back to the default and says so, the same contract
    // `SLATE_MATCH` documents for an unusable path.
    static Glib::ustring startup_difficulty() {
        const char* env = std::getenv("SLATE_DIFFICULTY");
        if (!env || !*env) return "club";
        const Glib::ustring want{env};
        if (want == "perfect" || want == "sharp" ||
            want == "club"    || want == "loose") return want;
        return "club";
    }

    // ── s21: WHETHER THE OPPONENT PLAYS ITSELF ──────────────────────────────
    // ON unless `SLATE_AUTO_OPPONENT` says otherwise, and the harness is the
    // reason the switch exists at all: smoke.sh and drive_eight.sh drive both
    // seats with Ctrl+T and grade on the turn counter, so a seat that plays
    // itself lands their presses on a moving table.
    //
    // An env var rather than an accelerator, on the same argument s18 wrote for
    // `SLATE_DIFFICULTY`: a key is for things a PLAYER reaches for, and growing
    // the user-facing keymap to let a script in is the tail wagging the dog.
    // The menu toggle is for the player; this is for the script.
    //
    // Anything other than "0" is on, including nonsense, and the shipped
    // default is on -- a game whose opponent waits to be invited is not a game.
    static bool startup_auto_opponent() {
        const char* env = std::getenv("SLATE_AUTO_OPPONENT");
        return !(env && *env && Glib::ustring{env} == "0");
    }

    // ── s10: the played match ───────────────────────────────────────────────
    void on_new_game();                           // category: handler: rack and record
    void on_save_match();                         // category: handler: write the file
    void on_open_match();                         // category: handler: read one back
    void on_watch_match();                        // category: handler: play one back
    void on_undo_turn();                          // category: handler: one turn shorter
    void on_ball_in_hand();                       // category: handler: place it, by name
    void on_call_pocket();                        // category: handler: cycle the called pocket
    void on_clear_call();                         // category: handler: unname it
    void on_center_tip();                         // category: handler: the tip, back to centre

    // ── s11: the opponent ───────────────────────────────────────────────────
    void on_opponent_turn();                      // category: handler: it takes a turn
    void on_auto_opponent();                      // category: handler: it plays itself, toggled

    // ── s13: the cue's power and trigger ────────────────────────────────────
    void on_power();                              // category: handler: the slider moved
    void on_fire();                               // category: handler: strike, from anywhere
    bool on_space(guint keyval, guint, Gdk::ModifierType);  // category: bindings: the Space fallback

    widgets::MenuButton m_menu_button;

    widgets::Box m_body;        // vertical: table view over the game's bars

    // ── s14: THE DEMO BUTTONS ARE GONE FROM THE WINDOW ──────────────────────
    // Seven buttons from s4-s8, each proving one milestone's physics, each
    // still asserted numerically in the suite. They were the window's widest
    // row and the first thing a person saw, which made Slate look like a
    // physics harness that happened to contain a game.
    //
    // The CODE stays and the ACTIONS stay -- `win.shoot-*` still exist, still
    // do exactly what they did, and are now reached from a Demo submenu in the
    // hamburger. Deleting a diagnostic because its surface was in the way is
    // how a project loses the thing that proves it works; moving the surface
    // costs one menu and keeps every one of them one click away.
    //
    // `win.reset` went with them into the submenu. It is not a demo, but it is
    // the practice table's verb rather than the game's, and `Ctrl+R` reaches
    // it from anywhere regardless of which menu draws it -- which is the whole
    // reason the smoke does not care that this row is gone.

    // ── s10: the game's own bar ─────────────────────────────────────────────
    // Separate from the shot bar, which is the DIAGNOSTIC surface. s9 named
    // the split ("the demos are a diagnostic surface and the cue is the game")
    // and left them side by side; s10 is where the game gets its own row,
    // because it now has verbs of its own that a demo has no meaning for.
    widgets::Box    m_game_bar;

    // ── s14: WHOSE TURN IT IS ───────────────────────────────────────────────
    // draw_game_hud has printed "player N to shoot" since s10, at 12px, on a
    // line beginning with the match seed -- and the report that opened this
    // was that you cannot tell who is shooting. The fact was never missing;
    // its legibility was. A real widget, in the bar, big enough to read
    // without leaning in.
    widgets::Label  m_turn_label;

    widgets::Button m_new_game;
    widgets::Button m_undo;
    widgets::Button m_save;
    widgets::Button m_open;
    widgets::Button m_watch;

    // s11: the opponent. A button AND an accelerator -- the button so a person
    // can watch it play, the accelerator so a harness never has to guess where
    // the button is drawn.
    widgets::Button m_opponent;

    // The cue's controls. The ball-face widget is a SIBLING of the table view
    // rather than an overlay on it, so a pointer cannot mean two things at
    // once (TipView.hpp).
    widgets::Box   m_cue_bar;    // horizontal: the face, then the status column

    // ── s14: THE STATUS COLUMN ──────────────────────────────────────────────
    // Bottom right, which was the widest empty space in the window and was
    // being spent on a line of diagnostics. The turn moved here from the head
    // of the game bar: it was competing with six buttons for the eye on a row
    // whose job is verbs, and it is not a verb.
    //
    // Two labels, one column, right-aligned. The turn is the headline and the
    // strike readout sits under it in small text -- still there, because it is
    // how you check the tip and the power, just no longer the biggest thing in
    // the corner.
    widgets::Box   m_status_box;
    widgets::Label m_strike_readout;

    // s14: the call / placement prompt, under the turn. It used to be drawn on
    // the cloth's top-left corner across the potted-ball tray; the bottom right
    // had the room and this is the half of it a player acts on.
    widgets::Label m_detail_label;
    TipView        m_tip;

    // ── s13: THE POWER AND THE TRIGGER ──────────────────────────────────────
    // The third control the cue has always claimed to have three of, finally
    // with a surface of its own. Aim is the pointer under Ctrl, tip is the
    // ball-face widget, and power was a drag on the table -- which meant the
    // pointer carried all three and none of them had a moment.
    //
    // The slider is a SETTING and not a gesture: it survives the shot, the way
    // a player's idea of "firm" survives one stroke.
    widgets::Box    m_power_box;    // vertical: the label over the slider
    widgets::Label  m_power_label;
    widgets::Scale  m_power;
    widgets::Button m_shoot;

    // s14: the assist toggle is STATEFUL, so the menu draws a checkmark and
    // the state has one home rather than a bool here and a bool in the view.
    Glib::RefPtr<Gio::SimpleAction> m_paths_action;
    Glib::RefPtr<Gio::SimpleAction> m_auto_action;   // s21: the opponent plays itself
    Glib::RefPtr<Gio::SimpleAction> m_ruleset_action;
    Glib::RefPtr<Gio::SimpleAction> m_keys_action;   // the on-table key legend
    Glib::RefPtr<Gio::SimpleAction> m_details_action; // the developer readout

    // ── s14: the rules, on demand ───────────────────────────────────────────
    // A transient window rather than a registered widget: it is not part of
    // the main tree, it has no place in `win.dump-registry`'s inventory, and
    // giving it one would make the registry's count mean two things.
    Gtk::Window         m_rules_win;
    AboutWindow         m_about;
    Gtk::Button         m_about_button;   // header, left: opens m_about
    Gtk::ScrolledWindow m_rules_scroll;
    Gtk::Label          m_rules_text;
    Glib::RefPtr<Gio::SimpleAction> m_difficulty_action;

    TableView m_table;
};

}  // namespace slate
