#include "Shell.hpp"
#include "Log.hpp"

#include <gtkmm/eventcontrollerkey.h>
#include <gdk/gdkkeysyms.h>
#include <string>

// Shell_bindings.cpp -- BINDINGS. What is wired to what. No slot bodies here.

namespace slate {

void Shell::bind_actions() {  // bindings: win.* actions
    // ── s9: the cue's two wires ─────────────────────────────────────────────
    // The ball-face widget reports where a pointer landed; the table view owns
    // the pending strike and says when it changed. Neither widget holds the
    // other's state -- the offsets live in ONE place and both of these wires
    // run TOWARDS it and back out again for display, which is why the readout
    // and the drawn tip cannot disagree with the strike that gets fired.
    m_tip.signal_tip().connect(sigc::mem_fun(*this, &Shell::on_tip));
    m_table.signal_aim_changed().connect(
        sigc::mem_fun(*this, &Shell::on_aim_changed));

    add_action("shoot-stun",   [this]() { on_shoot(TableView::Demo::Stun); });
    add_action("shoot-draw",   [this]() { on_shoot(TableView::Demo::Draw); });
    add_action("shoot-follow", [this]() { on_shoot(TableView::Demo::Follow); });
    add_action("shoot-english",[this]() { on_shoot(TableView::Demo::English); });
    add_action("shoot-bank",   [this]() { on_shoot(TableView::Demo::Bank);    });
    add_action("shoot-pot",    [this]() { on_shoot(TableView::Demo::Pot);     });
    add_action("shoot-break",  [this]() { on_shoot(TableView::Demo::Break);  });
    add_action("reset",          sigc::mem_fun(*this, &Shell::on_reset));
    add_action("dump-registry",  sigc::mem_fun(*this, &Shell::on_dump_registry));
    add_action("trace-physics",  sigc::mem_fun(*this, &Shell::on_trace_physics));

    // ── s14: the assist, as a stateful action ───────────────────────────────
    // `add_action_bool` gives the menu its checkmark AND gives the state one
    // home. The view is told; it does not keep its own opinion and it is not
    // asked. s13's power bugs were both a widget and a model disagreeing about
    // a value, from opposite directions, and the fix both times was one writer.
    m_paths_action = add_action_bool("show-paths",
        sigc::mem_fun(*this, &Shell::on_show_paths), false);

    // ── s14: the opponent's hand, and it is no longer an oracle by default ──
    // s11 built the tremor and nothing ever set it, so every game since has
    // been played against `aim_error == 0` -- a player with the exact engine,
    // which does not miss. The default is now a club player. "Perfect" is kept
    // and LABELLED, because it is the test instrument that proves the search
    // works and it should stay reachable, just not be what a person meets.
    //
    // s18: the startup level comes from `startup_difficulty()`, which reads
    // `SLATE_DIFFICULTY` and otherwise answers "club". ONE call, used for both
    // the radio's initial state and the table's aim error -- the same "one
    // table so the menu and the session cannot disagree" argument the helper
    // beside it makes. Reading the env twice would be two sources of truth for
    // one value, which is the s13 shape.
    const Glib::ustring level = startup_difficulty();
    m_difficulty_action = add_action_radio_string("difficulty",
        sigc::mem_fun(*this, &Shell::on_difficulty), level);
    m_table.set_aim_error(aim_error_for(level));
    if (auto lg = log::get(log::Area::Shell))
        lg->info("difficulty: {} at startup (aim error {:.3f} rad)",
                 level.c_str(), aim_error_for(level));

    // ── s14: which game ─────────────────────────────────────────────────────
    // Default "bar": slop on ordinary pots, the 8 called. That is what an
    // American bar table plays, and playing WPA silently is what made a legal
    // pot end a turn with nothing on screen saying why.
    m_ruleset_action = add_action_radio_string("ruleset",
        sigc::mem_fun(*this, &Shell::on_ruleset), "bar");
    m_table.set_ruleset(ruleset_for("bar"));
    add_action("show-rules", sigc::mem_fun(*this, &Shell::on_show_rules));
    add_action("about",      sigc::mem_fun(*this, &Shell::on_about));
    m_keys_action = add_action_bool("show-keys", [this]() {
        bool on = false;
        m_keys_action->get_state(on);
        on = !on;
        m_keys_action->change_state(on);
        m_table.set_show_keys(on);
    }, true);
    {
        const char* e = std::getenv("SLATE_DETAILS");
        const bool details = e && *e && *e != '0';
        m_table.set_show_details(details);
        m_details_action = add_action_bool("show-details", [this]() {
            bool on = false;
            m_details_action->get_state(on);
            on = !on;
            m_details_action->change_state(on);
            m_table.set_show_details(on);
        }, details);
    }

    // ── s10: the match's verbs ──────────────────────────────────────────────
    // Every one of them is an ACTION with an accelerator, which is the s9
    // lesson applied on the way in rather than after a harness broke: a key is
    // an address and a pixel is a guess about where an address is drawn. The
    // smoke drives a whole game through these names, and never clicks a button.
    add_action("new-game",     sigc::mem_fun(*this, &Shell::on_new_game));
    add_action("save-match",   sigc::mem_fun(*this, &Shell::on_save_match));
    add_action("open-match",   sigc::mem_fun(*this, &Shell::on_open_match));
    add_action("watch-match",  sigc::mem_fun(*this, &Shell::on_watch_match));
    add_action("undo-turn",    sigc::mem_fun(*this, &Shell::on_undo_turn));
    add_action("ball-in-hand", sigc::mem_fun(*this, &Shell::on_ball_in_hand));
    add_action("call-pocket",  sigc::mem_fun(*this, &Shell::on_call_pocket));
    add_action("clear-call",   sigc::mem_fun(*this, &Shell::on_clear_call));

    // ── s20: THE TIP, BACK TO DEAD CENTRE ───────────────────────────────────
    // A named verb as well as the widget's own double-click, because s11's
    // lesson is that a control reachable only by pixels is a control no
    // harness can drive and no keyboard can reach.
    add_action("center-tip",   sigc::mem_fun(*this, &Shell::on_center_tip));

    // ── s11: the opponent's verb ────────────────────────────────────────────
    // One action, because an opponent that takes ONE turn is a thing a person
    // can watch and a harness can count.
    //
    // s21: the note that used to end this paragraph said an auto-play toggle
    // "would be a second clock in a view that already has one, and nothing has
    // asked for it yet". Somebody asked. It is not a second clock either -- the
    // arming site is the frame clock's own end-of-shot branch, so there is
    // still exactly one thing in the view that knows a shot has finished.
    add_action("opponent-turn", sigc::mem_fun(*this, &Shell::on_opponent_turn));

    // ── s21: AND WHETHER IT REACHES FOR THAT VERB UNASKED ────────────────────
    // The state is set from the env FIRST and pushed into the view in the same
    // breath, because a menu whose checkbox says one thing while the table does
    // another is the s13 shape this project has now paid for three times. One
    // read, one writer, two surfaces told.
    const bool auto_on = startup_auto_opponent();
    m_auto_action = add_action_bool("auto-opponent",
        sigc::mem_fun(*this, &Shell::on_auto_opponent), auto_on);
    m_table.set_auto_opponent(auto_on);
    if (auto lg = log::get(log::Area::Shell))
        lg->info("opponent: auto-play {} at startup (seat {} is the machine's)",
                 auto_on ? "ON" : "OFF", rules::machine_seat + 1);

    // ── s13: THE HUMAN STRIKE, AS AN ADDRESS ────────────────────────────────
    // Until s13 a person's shot existed only as a pointer gesture, so the
    // harness could not make one and a keyboard could not take one. This is the
    // loose end the last two handoffs called the biggest thing between here and
    // a game, and the fix is the same one s11 applied to the opponent: give the
    // verb a name, and let the button, the key and the script all say the name.
    add_action("fire", sigc::mem_fun(*this, &Shell::on_fire));
    m_power.signal_value_changed().connect(sigc::mem_fun(*this, &Shell::on_power));

    // ── AND THEN PUSH IT ONCE, BECAUSE ORDER IS NOT AGREEMENT ───────────────
    // `build_body()` sets the slider to 50% and runs BEFORE this file connects
    // the handler, so the initial value was set to nobody. The slider read 50%,
    // `cue::Aim` held 0%, and the first press of Shoot refused with "the power
    // is below the floor" while the widget on screen said half power.
    //
    // The smoke caught it, and it is worth naming as the shape rather than the
    // incident: a control's POSITION and the model's VALUE agreeing at startup
    // is not something initialisation order gives you for free. Seeding from
    // the widget rather than re-typing 0.5 here keeps one source -- if the
    // default in `build_body()` changes, this follows it, and the two cannot
    // drift into a window whose slider lies about the shot it will take.
    on_power();

    add_action("quit",         [this]() { close(); });

    // ── SPACE, WITH BELT AND BRACES ─────────────────────────────────────────
    // `set_accel_for_action("win.fire", "space")` alone is not enough and the
    // reason is in CANON: GTK4 routes a keystroke through whichever widget
    // holds focus, and this window now contains a `Gtk::Scale` -- a widget that
    // consumes plain Space for its own purposes. Click the slider, press Space,
    // and the accelerator never runs.
    //
    // Two controllers, same handler, different anchors: one on the window in
    // CAPTURE phase for the general case, one on the slider itself for the case
    // where focus has already landed inside it. Either fires; the handler
    // claims the key by returning true so it cannot fire twice. They are
    // SIBLINGS, not duplicates -- each covers a different failure mode of focus
    // routing, and removing either re-opens the bug class it closes.
    auto win_key = Gtk::EventControllerKey::create();
    win_key->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    win_key->signal_key_pressed().connect(sigc::mem_fun(*this, &Shell::on_space), false);
    add_controller(win_key);

    auto slider_key = Gtk::EventControllerKey::create();
    slider_key->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    slider_key->signal_key_pressed().connect(sigc::mem_fun(*this, &Shell::on_space), false);
    m_power.add_controller(slider_key);

    // ── THE ADDRESSES, PUBLISHED ────────────────────────────────────────────
    // s9 and s10 both learned that a key is an address and a pixel is a guess
    // about where an address is drawn. s11 learned the next one down: an
    // address that was never registered is indistinguishable, from outside,
    // from a verb that ran and did nothing. `win.opponent-turn` had an
    // accelerator, a button and a handler, and no `add_action` -- so Ctrl+T
    // was silence, and the log said nothing because the code that would have
    // logged never ran.
    //
    // The window now publishes the list it actually holds. One line, and it
    // turns "the verb is dead" into "the verb is not there", which are
    // different bugs with different fixes.
    if (auto lg = log::get(log::Area::Shell)) {
        std::string names;
        for (const auto& n : list_actions()) { names += n; names += ' '; }
        lg->info("actions: {}", names);
    }
}

}  // namespace slate
