#pragma once
#include "core/Ball.hpp"
#include "cue/Aim.hpp"
#include "game/Player.hpp"
#include "game/Session.hpp"
#include "cue/Viewport.hpp"
#include "core/Event.hpp"
#include "core/Shot.hpp"
#include "core/Units.hpp"

#include "widgets/Widgets.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// TableView -- the Cairo head. Draws the table in widget-px and samples the
// core's closed-form timeline at the frame clock.
//
// This is the DIAGNOSTIC head, not a placeholder for a nicer one. It draws
// what the solver PREDICTS -- every ball's path, the transition markers, the
// motion state -- alongside where the balls actually are. That makes the two
// channels of convergent evidence comparable at a glance: the selftest asserts
// the 5/7 stun result and the break's invariants numerically, and this view
// lets Scott see the same shots. A GLArea perspective head can arrive later
// without displacing it.
//
// THE ONE RULE THIS FILE EXISTS TO ENFORCE: the renderer does not own time.
// It never integrates, never accumulates, and never advances the model. It
// asks the core "where is everything at t?" and draws the answer. So 30fps,
// 240fps, a stalled frame and a scrub backwards are all the same call, and
// nothing about the physics depends on how often it is painted.
//
// ── s3 m1b: THE VIEW ON THE MULTI-BALL SOLVER ────────────────────────────────
//
// s2 rewrote the core around simulate() and a keyframe timeline but left this
// file untouched on purpose, so that the first-ever GTK build and a solver
// rewrite would not land in the same ship. This milestone closes that gap and
// with it m1's visual channel. Three changes, all of them removing a way the
// view could disagree with the solver:
//
//   * Sampling is now Shot::state_at(t) over a timeline of EVERY ball, not
//     evolve(launch, t) over one. The cue ball no longer has a privileged
//     path through the renderer.
//   * The rack is LIVE. It was previously drawn from a private copy that the
//     solver never saw -- scenery that could not be hit. Both the arrangement
//     drawn and the arrangement simulated now come from core/Rack, so they
//     cannot drift (CANON: "Pumps need to be the only path").
//   * A Break shot exists, which is the first thing the view draws that the
//     s1 architecture could not have drawn at all.
//
// The property s1 established survives all three: state_at is a pure function
// of the timeline, so the ball on screen is still a SAMPLE and is never stored
// back. There is still nowhere for an integration error to accumulate.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate {

// Derives from widgets::DrawingArea (== Named<Gtk::DrawingArea>), not from
// Gtk::DrawingArea. Until s4 this file hand-rolled set_name() + registry::add()
// in the ctor and registry::remove() in the dtor -- the raw-widget
// short-circuit Named<W> exists to make inexpressible (CANON: discipline
// through inheritance). One widget doing it by hand is how the wrapper stops
// being mandatory in practice while still being mandatory on paper.
class TableView : public widgets::DrawingArea {
public:
    explicit TableView(std::string_view name);
    ~TableView() override;

    // The demo shots. Stun, Draw and Follow correspond one-for-one with three
    // selftest sections; Break corresponds to the selftest's break section.
    // The numeric and visual channels are testing the same claims.
    // English is the s4 m2a shot. It is the first demo whose point is NOT
    // where the ball goes -- the path is identical to Stun's, bitwise, which
    // the selftest asserts. What it shows is that the SHOT outlives the ball:
    // the cue ball stops travelling and keeps spinning, and the timeline runs
    // on past the last movement until the english is spent.
    // Bank is the s5 m2b shot: a ball sent into a rail with english, so the
    // rebound is DEFLECTED by the spin -- the thing the cushion section
    // asserts numerically, made visible. It is the first demo whose point is a
    // ball-cushion contact, and the first shot on the s1 lane that does not
    // eventually roll off the end, because the rails now hold it.
    enum class Demo { Stun, Draw, Follow, English, Bank, Pot, Break };

    void shoot(Demo d);
    void reset();

    // ── s9: THE CUE ─────────────────────────────────────────────────────────
    // The tip offset, set by the ball-face widget next door. The offsets live
    // in ONE place -- this view's pending Aim -- and TipView is handed them
    // back to draw. It keeps no copy it could disagree with, in the same
    // relation as the ball on screen and the timeline it is sampled from.
    void set_tip(double fx, double fy);
    const cue::Aim& aim() const { return m_aim; }

    // ── s13: THE POWER, AND THE FIRE ────────────────────────────────────────
    // `f` is a fraction of a full backswing, [0,1] -- the power slider's only
    // way in. `fire()` is public now because it is an ACTION: the same verb a
    // button, a keystroke and a harness all reach, the way `opponent_turn()`
    // has been since s11. A strike that could only be produced by a pointer
    // gesture was a strike a script could not make and a keyboard could not
    // take.
    void set_power(double f);
    void fire();

    // Keyboard control, so the two things a player does most have keys as
    // well as a pointer. `turn_aim` turns the aim by `degrees` (positive turns
    // the line counter-clockwise on screen). `nudge_cue` moves the cue ball
    // while it is in hand, by (dx, dy) screen steps of `step_m` metres; it does
    // nothing when no ball is owed, because only ball in hand lets it move.
    void turn_aim(double degrees);
    void nudge_cue(int dx, int dy, double step_m);

    // The on-table key legend, on by default.
    void set_show_keys(bool on) { m_show_keys = on; queue_draw(); }
    bool show_keys() const { return m_show_keys; }

    // The developer readout (seed, turn, aim, speed, clock, opponent's last
    // stroke). Off by default; on with SLATE_DETAILS=1 or the menu.
    void set_show_details(bool on) { m_show_details = on; queue_draw(); }
    bool show_details() const { return m_show_details; }

    // Emitted whenever the pending strike changes, so the shot bar's readout
    // and the ball-face widget refresh from the one truth rather than tracking
    // their own.
    sigc::signal<void()>& signal_aim_changed() { return m_aim_changed; }

    // ── s14: WHOSE TURN IT IS, AS A SENTENCE ────────────────────────────────
    // The information was always on screen -- draw_game_hud has printed
    // "player N to shoot" since s10 -- and Scott could not tell who was
    // shooting. That is the convergent-evidence case exactly: the trace has
    // the fact, the eyes cannot find it, and the gap is the bug. It was 12px
    // grey text sharing a line with the match seed and the turn number.
    //
    // So the view publishes the sentence and the SHELL draws it as a real
    // widget, big, in the bar. The view keeps owning the fact (it is the thing
    // holding the session) and stops owning how legible it is.
    Glib::ustring turn_summary() const;

    // s14: the rest of the current turn -- the call, or the placement prompt.
    // Second half of turn_summary()'s argument: the view owns the facts, the
    // shell owns whether they are legible, and the corner with the room is the
    // bottom right rather than a band that belongs to the ball return.
    Glib::ustring status_detail() const;

    // ── s14: HOW WELL THE OPPONENT SHOOTS ───────────────────────────────────
    // Loose end 2, open since s11 and reported from play as "once the computer
    // is playing he runs the table". It does, and the header above says why in
    // as many words: the engine is exact and the player HAS the engine, so at
    // `aim_error == 0` it never misses a shot it decided to take.
    //
    // The knob was built in s11 and nothing ever turned it: the app called
    // `game::plan(position, rules)` and took the default options, which is the
    // oracle. That is a fine test instrument and a poor opponent.
    //
    // The tremor is applied AFTER the candidate is chosen, so a shaky player
    // still COMMITS TO ITS CALL and misses called pots -- the branch of the
    // rules that nothing in Slate walked until the knob was turned.
    void   set_aim_error(double rad);
    double aim_error() const { return m_plan_opt.aim_error; }

    // ── s14: THE TRAJECTORY LINES ARE AN ASSIST, SO THEY ARE A SETTING ──────
    // Every ball's predicted path, drawn from the solver's own timeline. It is
    // the diagnostic that proves the renderer and the solver agree, and it is
    // also a machine telling the player exactly what is about to happen --
    // which is not the game. Default OFF: a person opening Slate should get
    // the game, and reach for the assist deliberately.
    // ── s14: WHICH GAME WE ARE PLAYING ──────────────────────────────────────
    // Chosen in the menu, applied at the next New game. A running session
    // holds its own copy, deliberately: changing the rules under a match in
    // progress would make the recorded turns mean something they did not mean
    // when they were played, and the file is supposed to replay.
    const rules::RuleSet& ruleset() const { return m_ruleset; }
    void set_ruleset(const rules::RuleSet& r);

    bool show_paths() const { return m_show_paths; }
    void set_show_paths(bool on);

    // ── s10: THE PLAYED MATCH ───────────────────────────────────────────────
    //
    // Nine sessions of physics, one of a cue, and this is the one where the
    // table keeps score. What changes structurally is small and is the whole
    // point: this view no longer decides ANYTHING about the game. It does not
    // know whose turn it is, whether a pot was legal, or where a cue ball may
    // be placed -- it asks `game::Session`, which is the same code a replayed
    // file runs through (game/Session.hpp). The head owns the pointer and the
    // frame clock; it does not own the rules.
    //
    // That is why the s9 scratch respot is GONE rather than improved. A view
    // that respotted the cue ball was a view holding an opinion about a rule,
    // and the opinion was wrong (it is ball in hand, not a spot). The fix was
    // not a better rule here; it was no rule here.
    void new_game();          // rack, and start recording
    void save_match();        // write the session's own match
    void open_match();        // read one back and stand at the end of it
    void watch_match();       // read one back and PLAY IT, shot by shot
    void undo_turn();         // drop the last turn; the fold, one shorter
    void take_ball_in_hand(); // place at the nearest legal centre -- the
                              // keyboard's half of a gesture that is otherwise
                              // a click, so a harness can drive it by NAME
    void cycle_call_pocket(); // name the pocket for the ball you will hit
    void clear_call();

    // s15: is the shooter on the 8 with no pocket named? The one shot in the
    // game where NOT calling is a loss rather than a passed turn, so it is the
    // one the head has to insist on. Reads the session's own RuleSet and
    // `GameState::cleared()`, never a copy of either.
    bool owes_eight_call() const;

    // s15: WHICH BALL A CALL NAMES, which is not always what the preview will
    // hit. `called_ball()` reads first contact and stays that way because
    // draw_object_line needs the real one; this answers the different question
    // the two call-building sites ask.
    int  call_ball() const;

    // ── s11: THE OPPONENT ───────────────────────────────────────────────────
    //
    // A player has meant one thing since s9: a function that ends in a `Turn`.
    // The mouse is one, a replayed file is another, and `game::plan()` is a
    // third -- it looks for a pot, screens the line with the solver's own
    // first-contact call, and has the adjudicator judge the candidate before it
    // commits. This verb hands the head's session to that function and plays
    // what comes back through `take_turn()`, which is the SAME path a human
    // strike takes.
    //
    // It exists because a player with no screen is a player nobody can watch.
    // The suite can assert that 8 games ended in a win; only this can show you
    // one. Convergent evidence needs both channels to have something to see.
    void opponent_turn();

    // ── s21: AND IT TAKES ITS OWN TURN ──────────────────────────────────────
    // `opponent_turn()` above is the verb; this is whether the machine reaches
    // for it unasked. On by default, because a game in which the opponent
    // waits to be invited is not a game.
    //
    // The harness turns it OFF (`SLATE_AUTO_OPPONENT=0`): smoke.sh and
    // drive_eight.sh both drive BOTH seats with Ctrl+T and grade on the turn
    // counter, so a seat that plays itself lands their presses on a moving
    // table. Ctrl+T survives either way as a manual override.
    void set_auto_opponent(bool on);
    bool auto_opponent() const { return m_auto_opponent; }

    bool in_game()  const { return static_cast<bool>(m_session); }
    bool watching() const { return m_watching; }

private:
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    bool on_tick(const Glib::RefPtr<Gdk::FrameClock>& clock);

    // ── the cue's input, in one place ───────────────────────────────────────
    // Three controllers, because GTK4 gives each gesture its own: motion for
    // the aim, drag for the stroke, key for the cancel. Their bodies do no
    // arithmetic -- every one of them converts widget-px to table-metres
    // through the viewport and then calls into `cue::Aim`, which is where the
    // maths lives and where the suite can reach it.
    // `aiming` is the modifier state at the moment of the motion, read off the
    // controller's own event. The view does not track it -- see the ctor.
    void on_pointer(double px, double py, bool aiming);
    void refresh_preview();

    // The one place a Turn becomes a shot on screen, for whoever made it.
    // False if the session refused the turn.
    bool take_turn(const game::Turn& t, const char* who);

    // ── s10: the game's plumbing ────────────────────────────────────────────
    // The session is the authority; these move state BETWEEN it and the head
    // and hold no opinion of their own.
    void adopt_position();                       // session -> the drawn table

    // s21: arm the machine's turn if the seat at the table is its own. Called
    // from the end-of-shot path ONLY -- see the definition for why not from
    // adopt_position(), which an undo also runs through.
    void arm_auto_turn();
    void cancel_auto_turn();
    void place_cue_at(const core::Vec3& where);  // a placement the player made
    void begin_watching(std::size_t turn);
    void log_shot_summary(const char* tag) const;
    int  called_ball() const;    // the ball the PREVIEW says will be hit first
    void draw_object_line(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void on_click(int n, double px, double py);
    void on_call_click(int n, double px, double py);
    bool table_at_rest() const;
    core::Ball cue_ball() const;

    // ── drawing helpers (all take px; none of them see table-metres) ─────────
    void draw_table(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_pockets(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_potted_tray(const Cairo::RefPtr<Cairo::Context>& cr,
                          int w, int h) const;
    void draw_ball(const Cairo::RefPtr<Cairo::Context>& cr,
                   const core::Vec3& pos, int number) const;
    // The one place a ball is painted. draw_ball() maps a table position and
    // calls this; the potted tray calls it directly at its own size, so a ball
    // in the tray cannot start looking different from a ball on the cloth.
    static void draw_ball_px(const Cairo::RefPtr<Cairo::Context>& cr,
                             double px, double py, double r, int number);
    void draw_balls(const Cairo::RefPtr<Cairo::Context>& cr,
                    const std::vector<core::Ball>& balls) const;
    void draw_prediction(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_hud(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) const;

    // ── the cue, drawn ──────────────────────────────────────────────────────
    // The aim line and the ghost ball come from m_preview, which is a SHOT --
    // the solver's own answer, stopped at the first contact. Nothing in here
    // intersects a ray with a circle; if it did, the picture would be a second
    // model of the table and free to disagree with the one that decides what
    // actually happens (CANON: pumps need to be the only path).
    void draw_aim(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_cue(const Cairo::RefPtr<Cairo::Context>& cr) const;

    // The ball in hand, before it is a ball: drawn from `check_placement()`,
    // which is the same predicate the turn is refused on. The ghost cannot be
    // green where the session would say no -- the s9 aim-line argument, one
    // layer up.
    void draw_ghost(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_call(const Cairo::RefPtr<Cairo::Context>& cr) const;
    void draw_game_hud(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) const;
    void draw_keys(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) const;

    cue::Viewport m_vp;

    // ── the pending strike, and the picture of it ───────────────────────────
    cue::Aim   m_aim;
    core::Shot m_preview;         // stopped at the first contact
    bool       m_has_preview = false;
    bool       m_show_paths  = false;   // s14: the assist, off by default
    bool       m_show_keys   = true;    // the key legend, on by default
    bool       m_show_details = false;  // the developer readout, off by default
    rules::RuleSet m_ruleset = rules::bar_8ball();   // s14: for the next game

    // s14: the tray's last published composition, so the log carries a line
    // per CHANGE rather than one per frame. Mutable because publishing is a
    // property of drawing, and draw_potted_tray is const by right.
    mutable std::string m_tray_last;

    // s14: the opponent's hand. Default is a club player, not an oracle.
    game::PlanOptions m_plan_opt;
    sigc::signal<void()> m_aim_changed;


    // The shot under way. m_start is the immutable initial condition and
    // m_shot is the timeline computed from it once, at the strike. What is on
    // screen is always m_shot.state_at(m_t) and is never stored back.
    std::vector<core::Ball> m_start;
    core::Shot              m_shot;

    bool        m_live      = false;
    // The shot has finished playing back and its resting arrangement has been
    // PROMOTED into m_start -- which is what makes the table persistent and
    // therefore playable. m_shot is kept afterwards so its predicted paths stay
    // on screen as the diagnostic trace they have been since s1; what is drawn
    // as the BALLS once this is set is m_start, because a scratch respots the
    // cue ball and the finished timeline cannot know that.
    bool        m_shot_done = false;
    double      m_t         = 0.0;    // seconds since the strike
    gint64      m_t0_us     = 0;      // frame-clock time at the strike
    guint       m_tick_id   = 0;
    std::string m_shot_name;

    // WHICH RACK IS ON THE TABLE. The core never draws a random number it was
    // not handed (core/Rack), so somebody above it has to choose -- and this
    // view is standing in for the game layer until the rules module lands.
    // The seed is held, LOGGED and shown, because a rack nobody can reproduce
    // would be the one input to a shot that is not in the record. Every break
    // takes the current rack and racks a fresh one behind it, so pressing
    // Break twice is two different racks and the nth break of a session is
    // always the same nth break.
    std::uint64_t m_rack_seed = 0;

    // ── s10: the match being played ─────────────────────────────────────────
    // Null in PRACTICE mode, which is everything s9 shipped and is still what
    // the demo bar drives. Non-null in a GAME, where every strike becomes a
    // recorded turn.
    std::unique_ptr<game::Session> m_session;

    // The call, held here between shots because it is a thing the PLAYER says
    // and not a thing the table knows. It is cleared on every turn: a call is
    // about one shot, and a stale one would be the head asserting something
    // the player did not say.
    rules::Call m_call;

    // Ball in hand. `m_placing` means the session owes it and the player has
    // not put it down yet; `m_placed` means they have, and the placement rides
    // on the next turn (game::Turn holds it, because WHERE is a coordinate and
    // the rules refuse to name one).
    bool       m_placing = false;
    bool       m_placed  = false;
    core::Vec3 m_place_at;
    core::Vec3 m_placement;
    game::Placement m_place_why = game::Placement::Ok;

    std::string m_verdict;      // the rules' own sentence about the last shot
    std::string m_match_path;   // where the file went, published on the HUD

    // Watching a saved match. The shots are the replay's, in order; nothing is
    // re-simulated per frame and nothing is stored back, exactly as in a live
    // shot -- a watched turn and a played one are the same draw call.
    bool           m_watching = false;
    game::Playback m_playback;
    std::size_t    m_pb_turn  = 0;

    // ── s21: the machine's own turn ─────────────────────────────────────────
    // The delay is not politeness, it is legibility: fired at the instant the
    // last ball stops, the opponent's shot reads as though it had already
    // happened, and a player cannot tell their turn ended from the machine's
    // beginning. Three quarters of a second is a beat, not a wait.
    //
    // The connection is held so it can be CANCELLED. A pending turn that
    // survives a new game or an undo would fire into a table that no longer
    // has the position it was armed for -- the picture-versus-record split
    // this project has paid for repeatedly, with a timer as the second copy.
    bool            m_auto_opponent = true;
    sigc::connection m_auto_conn;
};

}  // namespace slate
