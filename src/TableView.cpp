#include "TableView.hpp"
#include "Log.hpp"

#include <memory>
#include "core/Motion.hpp"
#include "core/Pocket.hpp"
#include "core/Rack.hpp"
#include "core/Collision.hpp"
#include "core/Strike.hpp"
#include "rules/Rules.hpp"
#include "core/Table.hpp"

#include <gdkmm/frameclock.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/gesturedrag.h>
#include <gtkmm/gestureclick.h>
#include <glibmm/main.h>       // s21: signal_timeout, for the machine's beat
#include <glibmm/ustring.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iomanip>
#include <string>
#include <vector>

namespace slate {

using core::Vec3;
using cue::Viewport;
namespace phys  = core::phys;
namespace table = core::table;

// s21: the beat between the table coming to rest and the machine shooting.
// A number chosen by feel and named so it can be argued with, rather than a
// literal buried in a connect_once call.
constexpr unsigned kAutoTurnDelayMs = 750;

// ── Ball colours ─────────────────────────────────────────────────────────────
namespace {

struct Rgb { double r, g, b; };

// Standard pool ball colours. 9-15 use the same seven hues as stripes.
Rgb ball_colour(int number) {
    switch (((number - 1) % 8) + 1) {
        case 1: return {0.95, 0.76, 0.05};   // yellow
        case 2: return {0.11, 0.31, 0.66};   // blue
        case 3: return {0.80, 0.13, 0.13};   // red
        case 4: return {0.42, 0.18, 0.55};   // purple
        case 5: return {0.91, 0.45, 0.05};   // orange
        case 6: return {0.08, 0.44, 0.23};   // green
        case 7: return {0.48, 0.12, 0.12};   // maroon
        default: return {0.06, 0.06, 0.07};  // the 8
    }
}

bool is_stripe(int number) { return number >= 9 && number <= 15; }

// ── The cloth's noise tile ───────────────────────────────────────────────────
// A flat fill makes a ball's edge hard to find, because there is nothing for
// the eye to measure it against. Real cloth has tooth. This is a small tile of
// very low-alpha black-and-white speckle, repeated across the bed.
//
// BUILT ONCE, FROM A FIXED SEED. Regenerating it per frame would make the felt
// crawl -- the table would shimmer at the frame rate, which is far worse than a
// flat fill and would also put a random number generator on the draw path of a
// project whose whole claim is determinism.
//
// The speckle is GREY, deliberately. Tinted noise would move the cloth's hue
// per pixel, and tools/verify_render.py finds the cloth by green dominance
// (g > r + 25 and g > b + 25); shifting all three channels together leaves
// those margins intact, so the render check keeps working. A cosmetic change
// that quietly broke the acceptance harness would be a bad trade.
Cairo::RefPtr<Cairo::ImageSurface> noise_tile() {
    constexpr int N = 160;
    auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, N, N);
    surf->flush();
    unsigned char* data = surf->get_data();
    const int stride = surf->get_stride();

    unsigned int seed = 20260723u;          // fixed: the felt must not crawl
    for (int y = 0; y < N; ++y) {
        unsigned char* row = data + y * stride;
        for (int x = 0; x < N; ++x) {
            seed = seed * 1664525u + 1013904223u;
            const unsigned char a = static_cast<unsigned char>((seed >> 16) % 17);
            const bool light = ((seed >> 9) & 1u) != 0u;
            // ARGB32 is PREMULTIPLIED, so a white speck of alpha a has all
            // three colour bytes equal to a, and a black one has them at zero.
            const unsigned char c = light ? a : 0;
            row[4 * x + 0] = c;   // B
            row[4 * x + 1] = c;   // G
            row[4 * x + 2] = c;   // R
            row[4 * x + 3] = a;   // A
        }
    }
    surf->mark_dirty();
    return surf;
}

// ── circle() -- the ONLY way this file draws a disc ──────────────────────────
//
// Cairo's arc() appends a LINE SEGMENT from the current point to the arc's
// starting point when the path already has a current point. show_text() leaves
// a current point. So "draw a label, then draw the next circle" silently emits
// a stray line between them, and "stroke the ball's outline right after its
// number" emits another.
//
// Both were latent in s1 and neither was visible until s3 built the GTK half
// for the first time: the transition-marker labels drew a line to the NEXT
// marker, which is the diagonal Scott's first screenshot caught. The empirical
// channel could not see it -- the trace was correct and the pixel check
// asserted ball POSITIONS, which were also correct. It took eyes on a frame
// (CANON: convergent evidence -- the gap between the channels is where the bug
// lives, and neither channel exonerates the other).
//
// The fix is structural rather than nine begin_new_sub_path() calls that a
// tenth arc() would forget: raw cr->arc() does not appear in this file, so the
// hazard is not expressible (CANON: make the right thing the easy thing and
// the wrong thing impossible).
void circle(const Cairo::RefPtr<Cairo::Context>& cr,
            double x, double y, double r) {
    cr->begin_new_sub_path();
    cr->arc(x, y, r, 0.0, 2.0 * M_PI);
}

// The demo lane. The three single-ball shots run down a strip well off the
// rack's centreline so that they demonstrate the slide/roll physics WITHOUT a
// collision -- they are the visual counterpart of three selftest sections that
// assert single-ball analytic results, and a carom part-way through would be
// demonstrating something else. The rack is nonetheless live and in the same
// simulate() call: the lane is clear because of where it is, not because the
// solver has been told to ignore anything.
constexpr double kLaneY = -table::half_width * 0.55;

// A FIRM break, 7 m/s. Before cushions this had to be 2 m/s: at 7 m/s a ball
// squirting out of the rack rolled ~71 metres into free space and the shot ran
// for 37.9 simulated seconds, because rolling friction was the only thing that
// stopped a ball (docs/physics-notes.md, "hundred-metre rolls"). The rails now
// hold the table, so the break can be struck at a realistic speed and the balls
// stay on the cloth -- which is exactly the argument the soft break existed to
// make visible, now answered (HANDOFF loose end 6).
constexpr double kBreakSpeed = 7.0;   // m/s

}  // namespace

// ── Construction ─────────────────────────────────────────────────────────────
TableView::TableView(std::string_view name)
    : widgets::DrawingArea(name) {
    // Name and registry entry are the base's job now, by construction.
    set_draw_func(sigc::mem_fun(*this, &TableView::draw));
    set_content_width(880);
    set_content_height(520);

    // ── s9: THE CUE'S INPUT ─────────────────────────────────────────────────
    // Two controllers, because the two halves of a stroke are two different
    // gestures and GTK4 models them separately: where the pointer IS (the aim)
    // and how far it has been DRAGGED (the backswing). Nothing below does any
    // arithmetic -- each body converts px to table-metres through the one
    // viewport and hands the result to cue::Aim, which is GTK-free and
    // asserted in the suite. A handler that computed an angle itself would be
    // the head owning maths that nothing can test.
    // ── s13: THE POINTER AIMS ONLY WHEN ASKED ───────────────────────────────
    // The modifier is read from the controller's own event rather than tracked
    // in a member. GTK knows what was held when the motion happened; a `bool
    // m_ctrl_down` maintained from key-press and key-release handlers would be
    // a second copy of that fact, and it would be wrong every time the window
    // lost focus mid-hold (CANON: tracking is an illusion; the model is the
    // truth -- here the model is the event).
    auto motion = Gtk::EventControllerMotion::create();
    motion->signal_motion().connect(
        [this, motion](double px, double py) {
            const bool aiming =
                (motion->get_current_event_state() & Gdk::ModifierType::CONTROL_MASK)
                == Gdk::ModifierType::CONTROL_MASK;
            on_pointer(px, py, aiming);
        });
    motion->signal_leave().connect([this]() { queue_draw(); });
    add_controller(motion);

    // ── s10: TWO GESTURES, ON TWO BUTTONS ───────────────────────────────────
    // Button 1 puts a cue ball down when one is owed; button 3 names a pocket.
    // Separate buttons because a pointer must not mean two things at once --
    // the same argument that made the ball-face widget a SIBLING of this view
    // in s9 rather than an overlay on it.
    //
    // s13 removed the third: a `GestureDrag` shared button 1 with this click
    // and carried the backswing. Power is a slider now, so the drag has no
    // remaining job, and deleting it also removes two button-1 gestures
    // competing for the same sequence on one widget.
    auto click = Gtk::GestureClick::create();
    click->set_button(1);
    click->signal_pressed().connect(sigc::mem_fun(*this, &TableView::on_click));
    add_controller(click);

    auto call_click = Gtk::GestureClick::create();
    call_click->set_button(3);
    call_click->signal_pressed().connect(sigc::mem_fun(*this, &TableView::on_call_click));
    add_controller(call_click);

    reset();

    // PUBLISH THE POCKET GEOMETRY, once, at info. This is the anchor for
    // tools/verify_pockets.py in exactly the way the final-position lines are
    // the anchor for tools/verify_render.py: the harness reads the app's OWN
    // numbers rather than keeping a second copy of core/Table's construction.
    // A checker with its own copy of the geometry is the drift that made the
    // rack scenery until s3 and the pockets scenery until s6, and it would be
    // especially useless here -- a checker that agreed with a stale copy of
    // the boundary would pass while the picture was wrong.
    if (auto lg = log::get(log::Area::View)) {
        for (const core::Pocket& p : core::pockets()) {
            const double half = 0.5 * (p.t_max - p.t_min);
            const Vec3 a = p.centre + p.t * half;
            const Vec3 b = p.centre - p.t * half;
            lg->info("pocket {} chord {:.6f} {:.6f} {:.6f} {:.6f} normal {:.6f} {:.6f}",
                     p.index, a.x, a.y, b.x, b.y, p.n.x, p.n.y);
        }
    }
}

TableView::~TableView() {
    if (m_tick_id) remove_tick_callback(m_tick_id);
    // Deregistration is ~Named<W>'s, which runs next.
}

// ── The demo shots ───────────────────────────────────────────────────────────
void TableView::shoot(Demo d) {
    // ── s10: THE DEMOS ARE A DIAGNOSTIC SURFACE, NOT THE GAME ───────────────
    // s9 named this as loose end 13: pressing Break re-racked under a player
    // mid-aim, because the demo bar and the cue were one surface. A demo does
    // not go through the session -- it stages an arrangement directly -- so
    // firing one during a match would leave the drawn table and the recorded
    // match describing different games, which is precisely the divergence this
    // milestone is built to make impossible. Refused, and said out loud.
    if (m_session || m_watching) {
        m_shot_name = "demos are disabled during a match -- Reset (Ctrl+R) to leave it";
        if (auto lg = log::get(log::Area::View))
            lg->info("demo refused: a match is in progress");
        queue_draw();
        return;
    }

    const double R = phys::ball_radius;

    // Every shot is a full table: the cue ball plus the live rack, handed to
    // one simulate() call. There is no separate path for "shots that can hit
    // something" -- that distinction was an artefact of s1 having no
    // collisions, and keeping it would be keeping a second way for the drawn
    // arrangement and the solved arrangement to disagree.
    std::vector<core::Ball> balls;

    // WHICH RACK THIS SHOT IS PLAYED ON. Held in a local so that every shot
    // logs the rack it actually used: only Break advances the seed, and
    // reporting "the current seed" after the advance would name the NEXT rack.
    const std::uint64_t rack_seed = m_rack_seed;

    if (d == Demo::Break) {
        // A HUMAN RACK, as of s7. Nobody racks to a tenth of a millimetre, and
        // the difference is not cosmetic: which pairs are actually touching is
        // what decides how the break propagates, so a real rack makes a real
        // break. core/Rack derives the spacing from the placement error, so
        // the arrangement is imperfect and still cannot start overlapping.
        //
        // This ALSO retires the perfectly-mirrored rack as the default thing
        // on screen, and that deserves saying plainly: the symmetric-break
        // defect (one contact resolved per step, ties on pair index, so an
        // exactly mirrored rack does not scatter symmetrically) is HIDDEN by
        // this change, not fixed. The fix is a joint contact solve. What has
        // changed is that the degenerate case is no longer the one Scott looks
        // at every time he presses the button.
        //
        // The seed is taken and then advanced, so each press is a new rack and
        // the nth press of a session is always the same shot.
        ++m_rack_seed;
        balls = core::break_table(kBreakSpeed, 0.0, core::human_rack(rack_seed));
        m_shot_name = "break  (firm, 7 m/s -- human rack #" +
                      std::to_string(rack_seed) + ")";
    } else {
        core::Ball cue = core::Ball::at(0, table::head_spot_x, kLaneY);

        // Most demos are struck down a lane clear of the rack. Bank goes
        // further: it is struck across an OTHERWISE EMPTY table, because its
        // whole point is the ball's interaction with the RAIL, and driving it
        // through fifteen object balls first would bury that. clear_lane says
        // "no rack this shot".
        bool clear_lane = false;

        // ── EVERY DEMO IS A STRIKE NOW ───────────────────────────────────────
        // Until s8 each case below assigned a velocity and a spin directly:
        // six pairs of hand-tuned Vec3s, which is to say six shots that no cue
        // had to be able to make. Recovering the strike behind each one
        // (core::strike_of) found that THREE OF THE SIX WERE NOT SHOTS:
        //
        //   draw     the tip TWO radii below centre -- off the ball entirely
        //   follow   0.6 R of rise, past the 0.5 R miscue limit
        //   english  0.508 R of side, just past it
        //
        // Nothing could have noticed. The selftest asserted what those shots
        // DO (correctly), tools/verify_render.py asserted they are drawn where
        // the solver says (correctly), and both were green while the picture
        // showed a shot a cue cannot make -- because no check owned the
        // question of whether an initial condition was REACHABLE. There was no
        // vocabulary to ask it in.
        //
        // So the stagings below are strikes, and every one of them is inside
        // the miscue limit. The audit is kept in the selftest rather than in
        // this comment, so it stays true.
        core::Strike st{};
        st.aim = 0.0;                       // down the lane, toward the foot rail

        // Speeds are hand-tuned so the ball comes to rest on the cloth. A ball
        // that rolls off the end is honest physics badly staged, so the
        // staging is chosen to keep it on.
        switch (d) {
            case Demo::Stun:
                // Dead centre -- the 5/7 result made visible. The transition
                // marker lands where the speed has dropped to five sevenths of
                // the launch speed. The one demo whose staging s8 did not have
                // to touch, because a centre-ball hit was always a real strike.
                st.speed = 0.68;
                m_shot_name = "stun  (dead centre -- slides, then rolls at 5/7 speed)";
                break;
            case Demo::Draw:
                // THE SHOT THAT WAS NEVER A SHOT, restaged.
                //
                // This demo claimed to reverse the cue ball during the slide,
                // and it did -- because it was handed 5v/R of backspin, which
                // is twice what reversal needs and four times what a tip can
                // deliver. No cue can do it. The post-slide rolling speed is
                // (5J/7m)(1 + vert), so it is non-negative EVERYWHERE ON THE
                // BALL and reaches zero only at the very bottom, where the
                // impulse is tangential. A struck ball cannot come back.
                //
                // Real draw is a POST-COLLISION phenomenon: the object ball
                // takes the velocity, the frictionless impulse leaves the
                // backspin untouched (Collision.hpp), and the surviving spin
                // drives the cue ball back. That is the same mechanism, and
                // the same restaging, that s4 applied to the English demo when
                // the arithmetic said the Spinning state was unreachable from
                // a cue strike. Second instance of one lesson: a state can be
                // implemented, correct, and still unreachable through the path
                // you assumed.
                //
                // Maximum legal draw, into a full hit 25 cm away. The cue ball
                // goes forward, stops on the object ball, and comes back about
                // half a metre.
                st.speed = 1.6;
                st.vert  = -core::Strike::miscue_limit;
                m_shot_name = "draw  (max backspin, full hit -- the cue ball comes back)";
                break;
            case Demo::Follow:
                // Topspin beyond natural roll: friction acts FORWARD, so the
                // ball is faster at the end of the slide than at the strike.
                // Natural roll is exactly 2/5 of a radius; this is the most a
                // tip can give, 0.5, which is 1.25 times natural. It used to
                // be 0.6 -- 1.5 times natural, and past where a tip holds.
                st.speed = 0.50;
                st.vert  = core::Strike::miscue_limit;
                m_shot_name = "follow  (max topspin -- accelerates while sliding)";
                break;
            case Demo::English:
                // A STOP SHOT, and it has to be one. s4 m2a set out to stage
                // this shot down the clear lane like the other three, and the
                // physics said no: on a free table the Spinning state is
                // UNREACHABLE FROM A CUE STRIKE at any speed. Maximum-offset
                // english scales as about 43.7 v rad/s and drains in 1.16 v
                // seconds, while the same ball rolls for 10.2 v seconds -- a
                // ratio of 8.8 that is independent of how hard the ball is
                // hit, because both times are linear in v. English always dies
                // first.
                //
                // What CAN park a spinning ball is a collision, because a
                // frictionless impulse takes velocity and leaves spin
                // untouched (Collision.hpp). So this is a near-full hit from
                // 12 cm, close enough that the cue ball is still SLIDING when
                // it arrives and therefore stops rather than following: it
                // parks almost dead and goes on spinning for another second.
                // Exactly the shot a player calls a stop shot with english.
                cue = core::Ball::at(0, table::foot_spot_x - 0.12, 0.0);
                st.speed = 0.9;
                st.side  = -core::Strike::miscue_limit;   // right english, at the limit
                m_shot_name = "english  (stop shot -- cue parks, keeps spinning)";
                break;
            case Demo::Bank:
                // The m2b shot: a ball driven into the rail WITH english, so
                // the rebound is deflected by the spin rather than mirrored.
                // Struck from the head end across an empty table, it banks off
                // the foot rail and then the left rail -- two ball-cushion
                // events the selftest's cushion section asserts, here to watch.
                // The english is what makes the rebound angle differ from a
                // naive reflection; that difference is the whole reason the
                // model is Han and not a sign flip on the normal component.
                //
                // The one demo besides stun and break whose staging survived
                // the s8 audit unchanged: 0.405 R of side is a strike a cue
                // can make, so the numbers below are the old ones expressed in
                // the new vocabulary rather than re-tuned.
                cue = core::Ball::at(0, -0.6, -0.2);
                st.aim   = std::atan2(0.55, 1.6);
                st.speed = std::sqrt(1.6 * 1.6 + 0.55 * 0.55);
                st.side  = -0.4053;                        // right english
                clear_lane = true;
                m_shot_name = "bank  (english off the rail -- rebound is deflected, not mirrored)";
                break;
            case Demo::Pot:
                break;   // staged below; it needs an object ball, so it does
                         // not fit the single-cue-ball shape of the others
            case Demo::Break:
                break;   // handled above; listed so the switch stays exhaustive
        }

        if (d == Demo::Pot) {
            // THE m3 SHOT: a cut into the foot-left corner. The visual
            // counterpart of the selftest's pot section, and deliberately an
            // OBJECT BALL that drops rather than the cue -- because the event
            // the rules module will read is "ball 1 went in pocket 0 after ball
            // 0 struck it", and that ordering is what the shot is here to show.
            //
            // The aim is computed IN THE PLANE. A pocket's mouth centre is a
            // boundary point at z = 0 while a ball centre sits at z = R, so
            // subtracting them raw tilts the aim into the slate. classify()
            // asserts on that now; flattening it is the fix.
            core::Ball obj = core::Ball::at(1, 0.55, 0.20);
            Vec3 aim = core::pockets()[0].centre - obj.r;
            aim.z = 0.0;
            aim = core::unit(aim);

            // A dead-centre strike along that line. The aim ANGLE is what a
            // Strike carries, so the direction the shot was always computed in
            // survives; only the way it is spelled has changed.
            cue = core::Ball::at(0, 0.0, 0.0);
            cue.r = obj.r - aim * 0.55;
            cue.r.z = R;
            st.aim   = std::atan2(aim.y, aim.x);
            st.speed = 2.6;

            balls.push_back(core::strike_ball(cue, st));
            balls.push_back(obj);
            m_shot_name = "pot  (cut into the corner -- the object ball leaves play)";
        } else {
            // THE STRIKE, APPLIED. One call, for every demo, and the only
            // place in this file that a velocity or a spin is set on a ball.
            // That is the property worth keeping: a shot the view can draw is
            // now necessarily a shot a cue could take, because there is no
            // longer a way to express one that is not.
            balls.push_back(core::strike_ball(cue, st));

            if (d == Demo::Draw) {
                // Draw needs something to draw OFF. See the case above: a
                // struck ball cannot reverse, so the object ball is not
                // scenery here, it is the mechanism.
                balls.push_back(core::Ball::at(1, cue.r.x + 0.25, kLaneY));
            } else if (!clear_lane) {
                // The SAME rack the Break button would break -- the one the
                // idle table is already showing. A second arrangement here
                // would be the drawn table and the simulated table disagreeing
                // again, which is the bug core/Rack was extracted to kill.
                for (const core::Ball& b : core::rack_8ball(core::human_rack(rack_seed)))
                    balls.push_back(b);
            }
        }
    }

    m_start  = balls;
    m_shot   = core::simulate(balls, 0);
    m_live   = true;
    m_t      = 0.0;
    m_t0_us  = 0;

    // THE RULES, on the break only. A break is the one shot in the demo bar
    // that is a real 8-ball shot rather than a physics exhibit, so it is the
    // one the rules module has anything to say about -- and each press is a
    // fresh rack, which is to say a fresh game's break. This is not a game:
    // there is no second player and no turn to pass to. It is the seam being
    // exercised end to end in the app, so that "the rules read the event list"
    // has an eyes channel and not only a suite (RULES: convergent evidence).
    if (d == Demo::Break) {
        rules::GameState g = rules::GameState::fresh();
        const rules::ShotReport rep = rules::read_shot(m_shot.result);
        const rules::Verdict    v   =
            rules::adjudicate(g, rep, rules::Call::none(), rules::wpa_8ball());
        m_shot_name += "  --  " + v.narrative;
        if (auto lg = log::get(log::Area::Physics)) {
            lg->info("  rules: first contact {}, {} ball(s) to a rail, {} down",
                     rep.first_contact, rep.balls_to_rail, rep.pots.size());
            lg->info("  rules: {}", v.narrative);
        }
    }

    if (auto lg = log::get(log::Area::Physics)) {
        lg->info("shot: {}", m_shot_name);
        // The seed IS the record. Everything else in this log can be
        // recomputed from the initial condition; the initial condition cannot
        // be recomputed from anything, so it is published.
        lg->info("  rack seed {}", rack_seed);
        int hits = 0, rails = 0, pots = 0;
        for (const auto& e : m_shot.result.events) {
            if (e.type == core::EventType::BallBall)    ++hits;
            if (e.type == core::EventType::BallCushion) ++rails;
            if (e.type == core::EventType::BallPocket)  ++pots;
        }
        lg->info("  {} event(s), {} collision(s), {} rail hit(s), {} pot(s), {:.4f}s",
                 m_shot.result.events.size(), hits, rails, pots,
                 m_shot.result.duration);
        // FINAL POSITIONS, at info. This is the render check's anchor: the
        // harness recovers the viewport from the drawn cloth and then asserts a
        // ball is drawn at every position named here. Published by the APP, out
        // of the shot it actually simulated, so the check never has to restage
        // a demo -- restaging it in a second place is exactly the drift that
        // made the rack scenery before s3.
        for (const core::Ball& b : m_shot.final_balls)
            lg->info("  final ball {} {} {:.6f} {:.6f}",
                     b.id, b.pocketed ? "POCKETED" : "ON", b.r.x, b.r.y);

        // The full list at TRACE: the empirical channel, on demand rather than
        // by default, because a break is two hundred lines.
        for (const auto& e : m_shot.result.events)
            lg->trace("  t={:8.4f}s  {}  a={} b={}",
                      e.t, core::to_string(e.type), e.ball_a, e.ball_b);
    }

    if (!m_tick_id)
        m_tick_id = add_tick_callback(sigc::mem_fun(*this, &TableView::on_tick));
    queue_draw();
}

void TableView::reset() {
    cancel_auto_turn();   // s21: no pending turn survives leaving the match
    // Reset LEAVES a game rather than resetting one, and says so. The
    // alternative -- re-racking under a match in progress -- is the awkward
    // coexistence s9 named as loose end 13, and the honest fix is that the
    // demo bar and the game are two modes rather than one surface with a
    // shared button.
    if (m_session || m_watching) {
        if (auto lg = log::get(log::Area::Physics))
            lg->info("reset: leaving the match ({} turn(s) played)",
                     m_session ? m_session->turns() : 0);
        m_session.reset();
        m_watching = false;
        m_playback = {};
        m_placing  = false;
        m_placed   = false;
        m_call     = rules::Call::none();
        m_verdict.clear();
    }

    m_live      = false;
    m_shot_done = false;
    m_t         = 0.0;
    m_shot      = {};
    m_shot_name = "";

    // At rest the table is a cue ball on the head spot and a full rack. This
    // is core/Rack's arrangement, which is also what every shot above starts
    // from -- the idle table and the simulated table are the same object. It
    // is racked with the CURRENT seed rather than a fresh one, so what is
    // drawn sitting there is the rack the Break button is about to break.
    m_start = core::break_table(0.0, 0.0, core::human_rack(m_rack_seed));
    // Logged because "the table went back to a known arrangement" is a fact a
    // harness needs to be able to WAIT for. The smoke drives the cue from the
    // fresh rack, where the cue ball is on the head spot and a drag to the left
    // is a backswing; staged from wherever the last shot ended, the same drag
    // is a push forward through the ball and fires nothing. That is a true
    // statement about the gesture, and the harness has to state which table it
    // is standing on rather than assume one.
    if (auto lg = log::get(log::Area::View))
        lg->info("reset: table re-racked with seed {}", m_rack_seed);
    refresh_preview();
    m_aim_changed.emit();
    queue_draw();
}

// ── s9: the cue ──────────────────────────────────────────────────────────────
//
// Everything below is the head's half of a strike. The arithmetic is all in
// cue::Aim; what is here is the plumbing that gets a pointer position into it
// and the shot back out. That division is the point: the suite can assert every
// mapping in this interaction without opening a window, which is the first time
// in nine sessions that the single most important input to the system has been
// reachable by a test.

// WHERE THE BALLS ARE RIGHT NOW, for aiming purposes. Before the first shot
// that is the racked table; afterwards it is what the last shot left, promoted
// by on_tick when the playback finished. Not m_shot.final_balls directly,
// because a scratch respots the cue ball and the finished timeline has no
// opinion about that -- a shot records what happened, and a respot is something
// the GAME does afterwards.
bool TableView::table_at_rest() const { return !m_live; }

core::Ball TableView::cue_ball() const {
    for (const core::Ball& b : m_start)
        if (b.id == 0) return b;
    return core::Ball::at(0, table::head_spot_x, 0.0);
}

void TableView::on_pointer(double px, double py, bool aiming) {
    if (auto lg = log::get(log::Area::View))
        lg->trace("cue: pointer {:.1f} {:.1f} rest={}", px, py, table_at_rest());
    if (!table_at_rest()) return;

    // BALL IN HAND OWNS THE POINTER while one is owed. Aiming a shot with no
    // cue ball on the table would be a picture of a shot that cannot happen,
    // which is the class of thing s9 spent a session making inexpressible.
    if (m_placing) {
        m_place_at  = m_vp.to_table(px, py);
        m_place_why = game::check_placement(m_session->position(), m_place_at);
        queue_draw();
        return;
    }

    // to_table() gets its first caller. It has existed since s3, unreached,
    // with the handoff that added it saying "mouse aiming needs the other
    // half". This is that half.
    // ── s13: THE AIM IS A VERB, NOT A CONSEQUENCE OF WHERE THE MOUSE IS ─────
    // Without the modifier the pointer moves over the table and changes
    // nothing. That is the whole of the report this session opened on: with the
    // aim tracking every motion there was no moment at which a player had
    // CHOSEN a line, so there was never a shot being set up -- only a shot that
    // would happen to be taken if something fired right now.
    //
    // Note that the redraw still happens, because the cursor being over the
    // cloth is worth drawing whether or not it is steering.
    //
    // s14 closed loose end 8: `m_pointer_in` was written here and cleared on
    // leave, and READ NOWHERE -- `draw_cue` stopped gating on it and nothing
    // took the gate over. Verified by grep across every TU, which is what the
    // loose end asked for, and deleted rather than carried a third time.
    if (!aiming) return;

    if (m_aim.point_at(cue_ball().r, m_vp.to_table(px, py))) {
        refresh_preview();
        m_aim_changed.emit();
        queue_draw();
    }
}

// ── s13: THE POWER ──────────────────────────────────────────────────────────
// The slider's only entry point. It does not reach into `m_aim.pending.speed`;
// it hands the fraction to `cue::Aim`, which owns the squared curve and is
// where the suite can reach it. A view that computed a speed itself would be
// the head owning maths that nothing can test -- the same argument that put the
// aim arithmetic in `slate_cue` in s9.
void TableView::set_power(double f) {
    m_aim.set_power(f);
    refresh_preview();
    m_aim_changed.emit();
    queue_draw();
}

void TableView::set_tip(double fx, double fy) {
    cue::tip_from_face(fx, fy, m_aim.pending);

    // ── s14 LOG MODE: the two answers, side by side ─────────────────────────
    // `tip_from_face` now clamps against `Strike::offset()`, the authority that
    // `miscues()` is stated in. This records what `std::hypot` -- the proxy the
    // loop used to trust -- says about the SAME pair, at 17 significant digits
    // so the comparison is exact rather than pretty.
    //
    // It lives here rather than in `cue::Aim` on purpose: `slate_cue` has no
    // spdlog on its link line and `slate_selftest` links it without one, so an
    // instrumented core library would break the seam AND the suite's link. The
    // head has the logger; the arithmetic stays clean. Same argument that put
    // `Viewport` in slate_cue in the first place, run the other way.
    //
    // If these two ever disagree about the limit, this line is the evidence,
    // and it is the thing to grep for. Unload it when the bug is closed.
    if (auto lg = log::get(log::Area::View)) {
        const double h = std::hypot(m_aim.pending.vert, m_aim.pending.side);
        const double o = m_aim.pending.offset();
        const bool split = (h > core::Strike::miscue_limit)
                        != (o > core::Strike::miscue_limit);
        lg->info("tip: vert {:.17g} side {:.17g} offset {:.17g} hypot {:.17g}{}",
                 m_aim.pending.vert, m_aim.pending.side, o, h,
                 split ? "  <-- GUARD AND AUTHORITY DISAGREE" : "");
    }
    refresh_preview();
    m_aim_changed.emit();
    queue_draw();
}

// THE PICTURE OF THE SHOT, from the solver that will play it. cue::play() with
// a truncating Extent is the same call the strike itself makes, told where to
// stop -- so the line the player aims along cannot disagree with the line the
// ball takes. The alternative was a ray and a circle in this file, which is a
// second model of the table and the exact shape this project has spent three
// sessions deleting.
//
// ── s20: THE RAIL NO LONGER ENDS THE PICTURE ────────────────────────────────
// Extent::ToFirstBall, so a bank is drawn as a bank. Reported from play as
// wanting to learn how a real ball comes off a bumper, which the old preview
// could not teach because it stopped at the cushion.
//
// Two things fall out of it that are worth naming, because neither was asked
// for and both are improvements the change makes for free:
//
//   * A BANK SHOT NOW NAMES ITS BALL. `called_ball()` reads the preview's
//     first BallBall event, and a preview that stopped at the rail had none --
//     so aiming a bank left the call empty and drew no object line. It has one
//     now, off the same solver, with no new code.
//   * A SHOT INTO A POCKET OFF A RAIL is drawn as one, because BallPocket
//     still stops the picture.
//
// While the cue is at rest the preview is drawn at max_speed, because the
// question a resting cue answers is WHICH WAY. Mid-stroke it is drawn at the
// pending speed, so it answers HOW FAR as well -- and a shot too soft to reach
// its target says so by stopping short, which is a true statement the straight
// line could never have made.
void TableView::refresh_preview() {
    m_has_preview = false;
    if (!table_at_rest()) return;
    // Nothing to preview from a cue ball that is not on the table yet.
    if (m_placing) return;

    const core::Ball cue = cue_ball();
    if (cue.pocketed) return;

    core::Strike s = m_aim.pending;
    // At zero power there is no shot to preview, but there is still a LINE the
    // player is choosing, and drawing nothing would make the aim invisible
    // exactly while it is being set. So the picture falls back to a full-speed
    // shot for its geometry -- the ghost ball and the first contact do not move
    // with speed, only how far things travel afterwards does.
    if (s.speed <= 0.0) s.speed = cue::max_speed;

    m_preview = cue::play(m_start, cue.id, s, core::wpa_table(),
                          cue::Extent::ToFirstBall);
    m_has_preview = true;
}

// THE STRIKE, from a human. Nine sessions of physics, and this is the line
// where a person finally reaches it.
// ── s11: the one place a Turn becomes a shot on screen ──────────────────────
//
// Extracted from fire() unchanged, because the alternative was a second copy of
// it for the opponent -- and a head with two ways to play a turn is a head that
// can draw one game while recording another. `who` is a LABEL, not a branch:
// nothing below reads it except the HUD line and the log.
// ── s11: the opponent ───────────────────────────────────────────────────────
//
// The head asks a function for a Turn and plays it. That is the whole of it,
// and the smallness is the point: nothing here knows how the opponent thinks,
// and `game::plan()` has never heard of a widget. If this needed a special
// path through the view -- a second way to record a turn, a second way to
// animate one -- it would mean the head had opinions about who was playing.
void TableView::opponent_turn() {
    // Why it declined, when it declines. A verb that does nothing and says
    // nothing is the hardest kind of dead action to find -- s11 spent a cycle
    // on one, and the cycle ended when the app was asked to publish what it
    // knew rather than guessed at a second time.
    if (auto lg = log::get(log::Area::Physics))
        lg->trace("opponent: asked -- session={} watching={} rest={}",
                  static_cast<bool>(m_session), m_watching, table_at_rest());
    if (!m_session || m_watching) return;
    if (!table_at_rest()) return;      // it waits its turn, like anybody else

    // s21: NO SEAT CHECK HERE, DELIBERATELY. This verb plays whoever is at the
    // table, which is what `Ctrl+T` has meant since s11 and what both harness
    // channels depend on -- they drive BOTH seats through this one address. The
    // seat check lives in `arm_auto_turn()`, on the automatic path only, so
    // naming the machine's seat does not retire a manual override or a script.
    if (m_session->position().state.over) {
        m_shot_name = "the game is over";
        queue_draw();
        return;
    }

    const game::Plan p =
        game::plan(m_session->position(), m_session->rules(), m_plan_opt);

    // Published BEFORE the turn is played, and that ordering is deliberate:
    // the plan is what the opponent MEANT, and the turn is what happened. A
    // harness that reads one line for both cannot tell a called pot that
    // dropped from one that did not -- s10's stale-value lesson, which cost
    // three attempts at a smoke step.
    if (auto lg = log::get(log::Area::Physics)) {
        if (p.potting)
            lg->info("plan: calling ball {} into pocket {} -- cut {:.1f} deg,"
                     " {} proposals, {} screened, {} confirmed;"
                     " leaves {} shot(s), best cut {:.1f} deg"
                     " (score {:.2f} over {:.2f}, {} scored, took {})",
                     p.ball, p.pocket, p.cut * 180.0 / M_PI,
                     p.proposals, p.screened, p.confirmed,
                     p.left_shots, p.left_cut * 180.0 / M_PI,
                     p.score, p.runner_up, p.scored,
                     p.took_first ? "first" : "later");
        else if (p.broke)
            // s16: A BREAK IS NOT A FAILED POT SEARCH, and until this line it
            // logged as one -- "no pot found -- playing a legal shot", which
            // is what the safety fallback says and is exactly the sentence
            // that let a four-session bug look ordinary. The break branch
            // publishes `broke`, so the trace says which shot the player
            // thought it was playing. A trace that cannot distinguish the
            // opening turn from a recovery is a trace that cannot be used to
            // find the next break bug.
            lg->info("plan: the break -- {} down ({} screened, {} confirmed)",
                     p.break_pots, p.screened, p.confirmed);
        else
            lg->info("plan: no pot found -- {} a legal shot ({} proposals,"
                     " {} screened, {} confirmed)",
                     p.safe ? "playing" : "could not find",
                     p.proposals, p.screened, p.confirmed);
    }

    // The ghost ball the player placed is the head's business to forget about:
    // the placement rides on the Turn, so clearing the head's own copy keeps
    // one truth rather than two.
    if (p.turn.placed) { m_placing = false; m_placed = false; }

    take_turn(p.turn, "opponent");
}

// ── s21: THE MACHINE REACHES FOR ITS OWN VERB ────────────────────────────────
//
// Hooked into the end-of-shot path in `on_tick` and nowhere else, which is the
// one place that already knows the shot is over. Every other candidate has to
// re-derive that fact, and a second answer to a question that already has one
// is how this codebase has produced most of its bugs.
//
// NOT hooked into `adopt_position()`, which is the obvious-looking site and is
// wrong: an undo runs through it too, so the machine would immediately re-play
// the turn just taken back, and a player could never undo into the machine's
// seat. `adopt_position` answers "where is the table"; this answers "did a shot
// just finish", and they are different questions that happen to be adjacent.
void TableView::arm_auto_turn() {
    cancel_auto_turn();
    if (!m_auto_opponent || !m_session || m_watching) return;

    const game::Position& p = m_session->position();
    if (p.state.over) return;
    if (p.state.player != rules::machine_seat) return;

    if (auto lg = log::get(log::Area::Physics))
        lg->trace("opponent: armed -- seat {} is the machine's", p.state.player + 1);

    // `connect` and not `connect_once`, for one reason: connect_once returns
    // void, and a timer nobody holds is a timer nobody can cancel. Returning
    // false makes it one-shot anyway.
    m_auto_conn = Glib::signal_timeout().connect(
        [this]() {
            // Re-checked at FIRE time, not merely at arm time. Between the two
            // the player may have started a new game, undone, or opened a
            // saved match -- and `opponent_turn()` would then plan against a
            // position nobody armed it for.
            if (m_auto_opponent && m_session && !m_watching &&
                m_session->position().state.player == rules::machine_seat)
                opponent_turn();
            return false;
        },
        kAutoTurnDelayMs);
}

void TableView::cancel_auto_turn() {
    if (m_auto_conn.connected()) m_auto_conn.disconnect();
}

void TableView::set_auto_opponent(bool on) {
    m_auto_opponent = on;
    if (!on) { cancel_auto_turn(); return; }
    // Turning it ON mid-game arms immediately if the machine is already sitting
    // at the table -- otherwise the toggle would appear dead until the player
    // took another shot, which is the same "control says one thing, model says
    // another" shape s13 paid for twice.
    if (table_at_rest()) arm_auto_turn();
}

bool TableView::take_turn(const game::Turn& t, const char* who) {
    const game::TurnResult r = m_session->play(t);
    if (!r.ok) {
        m_shot_name = std::string(who) + " refused: " + r.error;
        if (auto lg = log::get(log::Area::Physics))
            lg->warn("turn refused: {}", r.error);
        refresh_preview();
        m_aim_changed.emit();
        queue_draw();
        return false;
    }

    m_shot     = r.shot;
    m_verdict  = r.verdict.narrative;
    m_placed   = false;
    m_call     = rules::Call::none();

    m_shot_name = Glib::ustring::compose(
        "%1 %2: aim %3 deg, %4 m/s  --  %5",
        who,
        static_cast<int>(m_session->turns()),
        Glib::ustring::format(std::fixed, std::setprecision(1),
                              t.strike.aim * 180.0 / M_PI),
        Glib::ustring::format(std::fixed, std::setprecision(2), t.strike.speed),
        r.verdict.narrative);

    if (auto lg = log::get(log::Area::Physics)) {
        lg->info("strike: aim {:.17g} speed {:.17g} vert {:.17g} side {:.17g}",
                 t.strike.aim, t.strike.speed, t.strike.vert, t.strike.side);
        lg->info("turn {} recorded -- {}", m_session->turns(), r.verdict.narrative);
    }
    log_shot_summary(who);

    m_live        = true;
    m_shot_done   = false;
    m_t           = 0.0;
    m_t0_us       = 0;
    m_has_preview = false;
    if (!m_tick_id)
        m_tick_id = add_tick_callback(sigc::mem_fun(*this, &TableView::on_tick));
    m_aim_changed.emit();
    queue_draw();
    return true;
}

void TableView::fire() {
    core::Strike s{};

    // ── s13: A FIRE THAT CANNOT HAPPEN SAYS SO, AT INFO ─────────────────────
    // The verb is on a button and on Space now, so it can be pressed at any
    // moment -- with the balls still rolling, with no cue ball down, with the
    // power at zero. Each of those is a different refusal and each says which,
    // because s11's lesson is that a verb which dispatches and does nothing is
    // indistinguishable from a verb that is not there. INFO rather than TRACE
    // for the same reason: a person pressing Shoot and getting nothing needs
    // the answer without turning an area up first.
    const char* why = nullptr;
    if (!table_at_rest())            why = "the table is still moving";
    else if (m_placing)              why = "there is a cue ball to place first";
    else if (m_watching)             why = "a match is being watched back";
    else if (cue_ball().pocketed)    why = "there is no cue ball on the table";
    else if (!m_aim.would_fire())    why = "the power is below the floor";
    // s15: LAST, so that a placement or a moving table is still reported first
    // -- those are why nothing happened, and this is why nothing SHOULD.
    else if (owes_eight_call())      why = "the 8 needs a called pocket "
                                           "(right-click one, or Ctrl+K)";

    if (why) {
        if (auto lg = log::get(log::Area::View))
            lg->info("fire: refused -- {} (power {:.0f}%)", why, m_aim.power() * 100.0);
        m_aim_changed.emit();
        queue_draw();
        return;
    }

    if (auto lg = log::get(log::Area::View))
        lg->info("fire: power {:.0f}% -> {:.3f} m/s, aim {:.4f} rad",
                 m_aim.power() * 100.0, m_aim.pending.speed, m_aim.pending.aim);

    if (!m_aim.take(s)) {              // unreachable given the guard above
        m_aim_changed.emit();
        queue_draw();
        return;
    }

    // ── s10: IN A GAME, A STRIKE IS A TURN ──────────────────────────────────
    // The head does not simulate it. `Session::play()` does -- the same
    // step() a replayed file runs through -- and hands back the shot to draw
    // and the rules' own sentence about it. That is the difference between a
    // practice table and a game, and it is one branch rather than a second
    // pipeline: a turn the session REFUSES never becomes a shot on screen,
    // which is what stops the picture and the record diverging.
    if (m_session && !m_watching) {
        // ── s11: ONE PATH, TWO PLAYERS ──────────────────────────────────────
        // The strike a person just made becomes a Turn, and a Turn is played by
        // `take_turn()` -- the same function the opponent's turn goes through.
        // There is no second pipeline for the machine, in the same way there is
        // no second implementation of a replayed turn (game/Session.hpp): a
        // player is a function that ends in a Turn, and by the time the head
        // has one it no longer matters who wrote it.
        game::Turn t;
        t.strike = s;
        t.call   = m_call;
        if (m_placed) { t.placed = true; t.placement = m_placement; }
        take_turn(t, "turn");
        return;
    }

    const core::Ball cue = cue_ball();
    m_shot = cue::play(m_start, cue.id, s, core::wpa_table(), cue::Extent::ToRest);

    m_shot_name = Glib::ustring::compose(
        "struck: aim %1 deg, %2 m/s, tip (%3, %4)",
        Glib::ustring::format(std::fixed, std::setprecision(1),
                              s.aim * 180.0 / M_PI),
        Glib::ustring::format(std::fixed, std::setprecision(2), s.speed),
        Glib::ustring::format(std::fixed, std::setprecision(2), s.vert),
        Glib::ustring::format(std::fixed, std::setprecision(2), s.side));

    if (auto lg = log::get(log::Area::Physics)) {
        // THE STRIKE, IN THE MATCH FILE'S OWN VOCABULARY. Four numbers and the
        // rack seed are the whole of what a match stores (game/Match.hpp), so
        // logging exactly these means a played shot can be read out of the log
        // and replayed -- the connection to slate_game is one session away and
        // this is the record it will want.
        lg->info("strike: aim {:.17g} speed {:.17g} vert {:.17g} side {:.17g}",
                 s.aim, s.speed, s.vert, s.side);
    }

    m_live      = true;
    m_shot_done = false;
    m_t         = 0.0;
    m_t0_us     = 0;
    m_has_preview = false;

    if (!m_tick_id)
        m_tick_id = add_tick_callback(sigc::mem_fun(*this, &TableView::on_tick));
    m_aim_changed.emit();
    queue_draw();
}

// ── The frame clock ──────────────────────────────────────────────────────────
bool TableView::on_tick(const Glib::RefPtr<Gdk::FrameClock>& clock) {
    if (!m_live) return true;

    const gint64 now = clock->get_frame_time();
    if (m_t0_us == 0) m_t0_us = now;

    // The ONLY line that advances anything. m_t is read off the frame clock,
    // never accumulated frame by frame, so a dropped or long frame changes the
    // smoothness of the animation and nothing else. The model is untouched.
    m_t = static_cast<double>(now - m_t0_us) / 1.0e6;

    if (m_t >= m_shot.result.duration) {
        m_t    = m_shot.result.duration;
        m_live = false;

        // ── s9: THE TABLE PERSISTS ──────────────────────────────────────────
        // Where the balls stopped becomes where the next shot starts. Until now
        // every shot in Slate was played from a fresh rack, because every shot
        // was a demo -- press a button, watch a physics result, press it again
        // and watch the same one. This one line is the difference between a
        // demonstration and a game, and everything it needs was already built:
        // the shot is deterministic, the final positions are a value, and the
        // renderer never stored anything back that could disagree with them.
        m_start     = m_shot.final_balls;
        m_shot_done = true;

        // ── s10: WATCHING, AND THE END OF THE RESPOT STUB ───────────────────
        //
        // A watched match steps to its next turn; a played one asks the
        // session where the table is.
        //
        // What used to be here was four lines that put a scratched cue ball
        // back on the head spot -- "ball in hand reduced to the one placement
        // a view can make without a rules module telling it who owns the
        // table". There is a rules module telling it now, and the answer is
        // that a scratch is not a respot at all: the incoming player takes the
        // ball in hand and puts it where they like. The stub is gone rather
        // than improved, because the bug in it was not the SPOT, it was a head
        // holding an opinion about a rule (HANDOFF loose end 11).
        if (m_watching) {
            begin_watching(m_pb_turn + 1);
            return true;
        }

        if (m_session) {
            adopt_position();
            // s21: a shot has just ENDED, which is the fact this site owns and
            // the only one the machine's turn needs. If the seat that inherits
            // the table is the machine's, it plays after a beat.
            arm_auto_turn();
        } else {
            // Practice mode is unchanged from s9 EXCEPT that nothing respots.
            // A scratched cue ball stays off the table until Reset, and the
            // HUD says so -- an honest practice table rather than one that
            // quietly plays a rule it does not have.
            refresh_preview();
        }
        m_aim_changed.emit();
    }
    queue_draw();
    return true;
}

// ── Drawing ──────────────────────────────────────────────────────────────────
void TableView::draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    m_vp.fit(w, h);

    // The forward/inverse pair must agree. Cheap, and it fires the moment
    // someone edits one half of the mapping without the other.
    assert(m_vp.round_trips(Vec3{table::foot_spot_x, 0.1, phys::ball_radius}));

    draw_table(cr);
    draw_pockets(cr);
    // s14: the predicted paths are an assist and a diagnostic, not the game.
    if (m_show_paths) draw_prediction(cr);

    // The aim line goes UNDER the balls and the cue goes OVER them: a line that
    // covered an object ball would hide the thing being aimed at, and a cue
    // that slid under the cue ball would look like it was in the slate.
    draw_aim(cr);

    // ── s17: THE OBJECT LINE MOVED DOWN HERE, WITH THE AIM LINE ─────────────
    // It sat above `draw_balls` for six sessions and the comment that used to
    // be there gave the reason: it was "a short aid that has to survive a shot
    // into the pack", while the aim line stays underneath because "it is long
    // and dashed and balls sitting on it read correctly."
    //
    // s17 made it long and dashed. So it changes side -- not because the old
    // placement was wrong, but because the rule the old placement was derived
    // from now points the other way. The line moved; the rule did not.
    draw_object_line(cr);

    // Every ball, as a pure sample of the timeline. Never stored back. Before
    // the first shot there is no timeline, so the initial condition is drawn
    // directly -- the same vector, sampled at t = 0 by another name. Once a
    // shot has FINISHED, m_start is what it left (plus any respot), which is
    // the arrangement the next strike is aimed at.
    draw_balls(cr, (m_shot_done || m_shot.keyframes.empty())
                       ? m_start : m_shot.state_at(m_t));

    draw_cue(cr);
    draw_ghost(cr);
    draw_call(cr);
    draw_potted_tray(cr, w, h);
    draw_hud(cr, w, h);
    draw_game_hud(cr, w, h);
    draw_keys(cr, w, h);
}

void TableView::draw_table(const Cairo::RefPtr<Cairo::Context>& cr) const {
    const double R = phys::ball_radius;
    double x0, y0, x1, y1;
    m_vp.to_px(Vec3{-table::half_length, table::half_width, 0}, x0, y0);
    m_vp.to_px(Vec3{ table::half_length, -table::half_width, 0}, x1, y1);

    // Rail surround.
    const double rail = 2.0 * R * m_vp.scale;
    cr->set_source_rgb(0.30, 0.19, 0.11);
    cr->rectangle(x0 - rail, y0 - rail, (x1 - x0) + 2 * rail, (y1 - y0) + 2 * rail);
    cr->fill();

    // Cloth -- a gentle centre-bright gradient rather than a flat fill, so the
    // bed reads as a lit surface and a ball has something to sit ON. The
    // darkening toward the rails is what a real table looks like under a
    // centred light, and it also stops the corners competing with the balls.
    {
        const double mx = 0.5 * (x0 + x1);
        const double my = 0.5 * (y0 + y1);
        auto g = Cairo::RadialGradient::create(mx, my, 0.0, mx, my, (x1 - x0) * 0.62);
        g->add_color_stop_rgb(0.00, 0.135, 0.505, 0.335);
        g->add_color_stop_rgb(0.62, 0.105, 0.425, 0.283);
        g->add_color_stop_rgb(1.00, 0.072, 0.335, 0.205);
        cr->set_source(g);
        cr->rectangle(x0, y0, x1 - x0, y1 - y0);
        cr->fill();
    }

    // ...and the tooth of the cloth on top of it, tiled. Clipped to the bed so
    // it never touches the rails or the pockets.
    {
        static const Cairo::RefPtr<Cairo::ImageSurface> tile = noise_tile();
        auto pat = Cairo::SurfacePattern::create(tile);
        pat->set_extend(Cairo::Pattern::Extend::REPEAT);
        cr->save();
        cr->rectangle(x0, y0, x1 - x0, y1 - y0);
        cr->clip();
        cr->set_source(pat);
        cr->paint();
        cr->restore();
    }

    // The cushion nose line -- and as of m3 it is NOT a rectangle, because the
    // boundary is not one. It is six segments with six gaps, and the gaps are
    // the pockets. Drawn edge by edge straight out of core/Table's loop, so
    // what is on screen is the same geometry the solver detects against: if a
    // rail is drawn where the solver has none, the two disagree visibly rather
    // than silently, which is the whole reason the loop is the one authority.
    cr->set_source_rgba(0.45, 0.72, 0.55, 0.75);
    cr->set_line_width(2.0);
    for (const core::BoundaryEdge& e : core::boundary()) {
        if (!e.rail) continue;
        double ax, ay, bx, by;
        m_vp.to_px(e.a, ax, ay);
        m_vp.to_px(e.b, bx, by);
        cr->move_to(ax, ay);
        cr->line_to(bx, by);
    }
    cr->stroke();

    // Head string and the two spots -- the geometry the rack and the break are
    // defined against, drawn so the layout can be checked by eye.
    double hx, hy0, hy1;
    double dummy;
    m_vp.to_px(Vec3{table::head_string_x,  table::half_width, 0}, hx, hy0);
    m_vp.to_px(Vec3{table::head_string_x, -table::half_width, 0}, dummy, hy1);
    cr->set_source_rgba(1, 1, 1, 0.22);
    cr->set_line_width(1.0);
    cr->move_to(hx, hy0);
    cr->line_to(hx, hy1);
    cr->stroke();

    for (double sx : {table::head_spot_x, table::foot_spot_x}) {
        double px, py;
        m_vp.to_px(Vec3{sx, 0.0, 0.0}, px, py);
        cr->set_source_rgba(1, 1, 1, 0.35);
        circle(cr, px, py, 2.5);
        cr->fill();
    }
}

void TableView::draw_pockets(const Cairo::RefPtr<Cairo::Context>& cr) const {
    // THE POCKETS ARE NOW THE SOLVER'S POCKETS. Until m3 this function carried
    // its own list of six hand-written positions -- scenery that could not be
    // hit, and free to drift from whatever the core actually simulated. That is
    // precisely the shape s3 removed when it made core/Rack the one authority
    // for the arrangement, and the pocket copy survived two more sessions
    // because nothing yet detected against it. Now something does, so it goes.
    //
    // Everything below is read from core/Pocket and core/Table.
    for (const core::Pocket& p : core::pockets()) {
        // The mouth's own half-width, in metres, so the drawn opening is the
        // real opening rather than a radius someone liked the look of.
        const double half = 0.5 * (p.t_max - p.t_min);

        // The throat. CLIPPED TO THE OUTWARD SIDE OF THE MOUTH CHORD, which is
        // the whole point of this block and was the bug it replaced.
        //
        // It used to be a disc of radius (half * 1.15) pushed out by only
        // (half * 0.55), so its inner edge reached 34 mm INSIDE the chord at a
        // corner and 38 mm at a side -- further than a ball radius (28.6 mm).
        // A ball resting legitimately on the cloth was therefore drawn sitting
        // in a black hole that does not exist in the model, and it looked
        // exactly like a pot the solver had failed to take. Measured against
        // the solver: of 3164 balls left at rest across 200 breaks, ZERO
        // finished with their centre past a mouth line, and the worst case was
        // 0.27 mm inside it. Nothing was being missed; the picture was wrong.
        //
        // Clipping to the chord makes the drawn edge of the void the SAME LINE
        // the capture test uses, so "its centre is over the hole" is now a
        // statement a viewer and the solver agree on. The remaining overhang a
        // viewer sees -- a ball at the lip with part of it over nothing -- is
        // real: a rigid ball on a flat slate is supported by the point directly
        // beneath its centre, so it stands. That is a hanger, and pool has
        // them.
        cr->save();
        {
            const double reach = half * 3.0;         // well past the drawn disc
            double p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y;
            m_vp.to_px(p.centre + p.t * half,                    p0x, p0y);
            m_vp.to_px(p.centre - p.t * half,                    p1x, p1y);
            m_vp.to_px(p.centre - p.t * half + p.n * reach,      p2x, p2y);
            m_vp.to_px(p.centre + p.t * half + p.n * reach,      p3x, p3y);
            cr->move_to(p0x, p0y);
            cr->line_to(p1x, p1y);
            cr->line_to(p2x, p2y);
            cr->line_to(p3x, p3y);
            cr->close_path();
            cr->clip();

            double cx, cy;
            m_vp.to_px(p.centre + p.n * (half * 0.55), cx, cy);
            cr->set_source_rgb(0.05, 0.05, 0.06);
            circle(cr, cx, cy, half * 1.15 * m_vp.scale);
            cr->fill();
        }
        cr->restore();

        // The mouth chord itself -- the line a ball centre crosses to be
        // captured. This is the event boundary, drawn.
        double ax, ay, bx, by;
        m_vp.to_px(p.centre + p.t * half, ax, ay);
        m_vp.to_px(p.centre - p.t * half, bx, by);
        cr->set_source_rgba(0.95, 0.72, 0.35, 0.30);
        cr->set_line_width(1.0);
        cr->move_to(ax, ay);
        cr->line_to(bx, by);
        cr->stroke();
    }

    // The jaw tips. Small, but they are real contacts -- the twelve points a
    // ball can clip on its way past a pocket -- and drawing them is what makes
    // "it rattled off the jaw" checkable by eye against the cyan rail marker
    // that appears in the same place.
    for (const core::Cushion& c : core::cushions()) {
        if (c.form != core::CushionForm::Tip) continue;
        double px, py;
        m_vp.to_px(c.tip, px, py);
        cr->set_source_rgba(0.85, 0.90, 0.80, 0.75);
        circle(cr, px, py, 2.0);
        cr->fill();
    }
}

void TableView::draw_balls(const Cairo::RefPtr<Cairo::Context>& cr,
                           const std::vector<core::Ball>& balls) const {
    for (const core::Ball& b : balls)
        if (!b.pocketed) draw_ball(cr, b.r, b.id);
}

void TableView::draw_ball(const Cairo::RefPtr<Cairo::Context>& cr,
                          const Vec3& pos, int number) const {
    double px, py;
    m_vp.to_px(pos, px, py);
    draw_ball_px(cr, px, py, phys::ball_radius * m_vp.scale, number);
}

void TableView::draw_ball_px(const Cairo::RefPtr<Cairo::Context>& cr,
                             double px, double py, double r, int number) {

    // DROP SHADOW, first, so everything else lands on top of it. Offset down
    // and slightly right, and faded out with a radial gradient rather than a
    // hard disc -- Cairo has no blur, and a gradient is the cheap honest way to
    // get a soft edge. This is what actually lifts a ball off the cloth; the
    // gradient and noise underneath give it something to be lifted from.
    {
        const double sx = px + r * 0.16;
        const double sy = py + r * 0.28;
        auto sh = Cairo::RadialGradient::create(sx, sy, r * 0.20, sx, sy, r * 1.45);
        sh->add_color_stop_rgba(0.00, 0.0, 0.0, 0.0, 0.40);
        sh->add_color_stop_rgba(0.55, 0.0, 0.0, 0.0, 0.20);
        sh->add_color_stop_rgba(1.00, 0.0, 0.0, 0.0, 0.00);
        cr->set_source(sh);
        circle(cr, sx, sy, r * 1.45);
        cr->fill();
    }

    // Body. Ball 0 is the cue ball.
    if (number == 0) {
        cr->set_source_rgb(0.96, 0.95, 0.92);
    } else if (is_stripe(number)) {
        cr->set_source_rgb(0.96, 0.95, 0.92);
    } else {
        const Rgb c = ball_colour(number);
        cr->set_source_rgb(c.r, c.g, c.b);
    }
    circle(cr, px, py, r);
    cr->fill();

    // The stripe: a band clipped to the ball.
    if (is_stripe(number)) {
        cr->save();
        circle(cr, px, py, r);
        cr->clip();
        const Rgb c = ball_colour(number);
        cr->set_source_rgb(c.r, c.g, c.b);
        cr->rectangle(px - r, py - r * 0.55, 2 * r, r * 1.1);
        cr->fill();
        cr->restore();
    }

    // A specular highlight so the balls read as spheres rather than discs.
    // Brighter than s5's flat 28% disc, and a GRADIENT rather than a disc: a
    // hot core falling off to nothing is what a gloss highlight looks like,
    // and a hard-edged pale circle just looks like a second, smaller ball.
    // Purely cosmetic; the 3D head will do this properly with real shading.
    {
        const double hx = px - r * 0.32;
        const double hy = py - r * 0.34;
        auto hl = Cairo::RadialGradient::create(hx, hy, 0.0, hx, hy, r * 0.66);
        hl->add_color_stop_rgba(0.00, 1.0, 1.0, 1.0, 0.72);
        hl->add_color_stop_rgba(0.40, 1.0, 1.0, 1.0, 0.26);
        hl->add_color_stop_rgba(1.00, 1.0, 1.0, 1.0, 0.00);
        cr->set_source(hl);
        circle(cr, hx, hy, r * 0.66);
        cr->fill();
    }

    // Number patch.
    if (number > 0) {
        cr->set_source_rgb(0.98, 0.98, 0.96);
        circle(cr, px, py, r * 0.42);
        cr->fill();
        cr->set_source_rgb(0.1, 0.1, 0.1);
        cr->set_font_size(r * 0.62);
        const std::string s = std::to_string(number);
        Cairo::TextExtents te;
        cr->get_text_extents(s, te);
        cr->move_to(px - te.width / 2 - te.x_bearing, py + te.height / 2);
        cr->show_text(s);
    }

    cr->set_source_rgba(0, 0, 0, 0.35);
    cr->set_line_width(1.0);
    circle(cr, px, py, r);
    cr->stroke();
}

void TableView::draw_prediction(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (m_shot.result.duration <= 0.0 || m_start.empty()) return;

    // Every ball's predicted path, sampled from the same timeline the
    // animation samples. This is the diagnostic payload: if a drawn ball ever
    // leaves its line, the renderer and the solver have diverged and the bug
    // is visible rather than inferred.
    const int         kSamples = 320;
    const std::size_t n        = m_start.size();

    std::vector<std::vector<double>> px(n), py(n);
    for (std::size_t b = 0; b < n; ++b) { px[b].reserve(kSamples + 1);
                                          py[b].reserve(kSamples + 1); }

    for (int i = 0; i <= kSamples; ++i) {
        const double t = m_shot.result.duration * i / kSamples;
        const std::vector<core::Ball> s = m_shot.state_at(t);
        for (std::size_t b = 0; b < s.size() && b < n; ++b) {
            double x, y;
            m_vp.to_px(s[b].r, x, y);
            px[b].push_back(x);
            py[b].push_back(y);
        }
    }

    // Object balls faint, cue ball bright. On a break the faint tracks are the
    // spread; on a single-ball shot they are all zero-length and invisible.
    for (std::size_t b = 0; b < n; ++b) {
        if (px[b].size() < 2) continue;
        const bool cue = (m_start[b].id == 0);
        if (cue) { cr->set_source_rgba(1.0, 1.0, 1.0, 0.55); cr->set_line_width(1.8); }
        else     { cr->set_source_rgba(1.0, 1.0, 1.0, 0.16); cr->set_line_width(1.0); }
        cr->move_to(px[b][0], py[b][0]);
        for (std::size_t k = 1; k < px[b].size(); ++k) cr->line_to(px[b][k], py[b][k]);
        cr->stroke();
    }

    // Contact points: one dot per ball-ball collision. New in s2 and the whole
    // reason the quartic exists, so it is worth being able to see where they
    // landed. Unlabelled -- a break has scores of them.
    for (const core::Event& e : m_shot.result.events) {
        if (e.type != core::EventType::BallBall) continue;
        const std::vector<core::Ball> s = m_shot.state_at(e.t);
        for (const core::Ball& b : s) {
            if (b.id != e.ball_a && b.id != e.ball_b) continue;
            double x, y;
            m_vp.to_px(b.r, x, y);
            cr->set_source_rgba(1.0, 0.55, 0.55, 0.55);
            circle(cr, x, y, 2.0);
            cr->fill();
        }
    }

    // Rail contacts: one dot per ball-cushion event, in a distinct cyan so it
    // reads apart from the ball-ball dots. New in s5 m2b -- the visible mark of
    // the collision plane firing, and the counterpart of the cushion section's
    // event-count assertions. On a break there are a handful; on a bank shot
    // they are the point of the shot.
    for (const core::Event& e : m_shot.result.events) {
        if (e.type != core::EventType::BallCushion) continue;
        const std::vector<core::Ball> s = m_shot.state_at(e.t);
        for (const core::Ball& b : s) {
            if (b.id != e.ball_a) continue;
            double x, y;
            m_vp.to_px(b.r, x, y);
            cr->set_source_rgba(0.45, 0.85, 1.0, 0.85);
            circle(cr, x, y, 2.6);
            cr->fill();
        }
    }

    // Pocket drops: an amber ring at the point a ball's centre crossed a
    // mouth. Distinct from the red ball-ball dots and the cyan rail dots, and
    // RINGED rather than filled because a drop is the end of that ball's
    // track -- the path simply stops there, and an open ring reads as a way
    // out rather than as another bounce. Where a ring sits next to a cyan dot,
    // that is a ball that clipped a jaw and dropped anyway: a rattle in.
    for (const core::Event& e : m_shot.result.events) {
        if (e.type != core::EventType::BallPocket) continue;
        const std::vector<core::Ball> s = m_shot.state_at(e.t);
        for (const core::Ball& b : s) {
            if (b.id != e.ball_a) continue;
            double x, y;
            m_vp.to_px(b.r, x, y);
            cr->set_source_rgba(0.98, 0.75, 0.30, 0.95);
            cr->set_line_width(2.0);
            circle(cr, x, y, 4.5);
            cr->stroke();
        }
    }

    // The cue ball's motion-state transitions, ringed and labelled with their
    // exact times.
    //
    // s3 suppressed these whenever the shot had more than 24 events of ANY
    // kind, which measured the wrong quantity: what makes the view unreadable
    // is the number of LABELS, and only the cue ball's transitions are
    // labelled. A break has hundreds of events and about three labels. s4
    // narrowed the guard to the drawn set, which is what let the english demo
    // -- a stop shot, so a shot with a hundred and sixty collisions in it --
    // show its roll->spin and spin->stop markers at all. Over the limit the
    // rings still draw; only the text drops.
    std::vector<const core::Event*> marks;
    for (const core::Event& e : m_shot.result.events) {
        if (e.ball_a != 0) continue;
        if (e.type != core::EventType::SlideToRoll &&
            e.type != core::EventType::RollToStop  &&
            e.type != core::EventType::RollToSpin  &&
            e.type != core::EventType::SpinToStop) continue;
        marks.push_back(&e);
    }
    const bool label = marks.size() <= 6;

    for (const core::Event* ep : marks) {
        const core::Event& e = *ep;

        const std::vector<core::Ball> s = m_shot.state_at(e.t);
        if (s.empty()) continue;
        double x, y;
        m_vp.to_px(s.front().r, x, y);

        // One colour per transition, and a radius that grows with each, so a
        // shot ending roll->spin->stop draws two concentric rings at the same
        // spot rather than one ring hiding another. Both events genuinely do
        // happen there; the view must not make them look like one.
        double ring = 1.35;
        switch (e.type) {
            case core::EventType::SlideToRoll:
                cr->set_source_rgba(1.00, 0.85, 0.20, 0.95); break;
            case core::EventType::RollToStop:
                cr->set_source_rgba(0.55, 0.80, 1.00, 0.95); break;
            case core::EventType::RollToSpin:
                cr->set_source_rgba(0.55, 0.80, 1.00, 0.95); break;
            case core::EventType::SpinToStop:
                cr->set_source_rgba(0.85, 0.55, 1.00, 0.95); ring = 1.75; break;
            default: break;
        }
        cr->set_line_width(2.0);
        circle(cr, x, y, phys::ball_radius * m_vp.scale * ring);
        cr->stroke();

        if (!label) continue;
        cr->set_font_size(11.0);
        // Stagger the two end-of-shot labels so they do not overprint.
        const double dy = (e.type == core::EventType::SpinToStop) ? 4.0 : -12.0;
        cr->move_to(x + 14.0, y + dy);
        cr->show_text(Glib::ustring::compose(
            "%1  t=%2s", core::to_string(e.type),
            Glib::ustring::format(std::fixed, std::setprecision(3), e.t)));
    }
}

// ── s14: WHERE THE OBJECT BALL GOES ──────────────────────────────────────────
// Asked for as "the angle the struck ball would go based on strength of
// strike". The strength half is wrong, and it is worth being precise about why
// rather than drawing something that quietly ignores it:
//
//   THE OBJECT BALL'S DIRECTION DOES NOT DEPEND ON STRENGTH, OR ON THE TIP.
//
// The ball-ball impulse is frictionless and along the line of centres, and the
// cue ball's path before contact is exactly straight for a level strike, so
// the contact geometry -- and therefore the departure direction -- is fixed by
// the AIM alone. Measured over six speeds and nine tip offsets: 6.04e-13
// degrees of spread. It is the same family as the 90-degree tangent rule and
// the 5/7 stun ratio, and the suite asserts it rather than this comment.
//
// That makes the indicator BETTER, not smaller: it holds still while the power
// slider moves, which is the truth. What strength actually changes is how FAR
// the ball travels and whether the cue ball gets there at all -- and distance
// is the thing this deliberately does not draw.
//
// The direction comes from `core::resolve_ball_ball`, the SAME impulse
// `simulate()` applies at every collision, run on the preview's own final
// state. Not a line of centres computed in the renderer: that is a second
// model of the collision, and this project has paid for a second model of the
// rack (s3), the pockets (s6), the pocket throat (s7) and nearly the aim line
// (s9). The picture cannot disagree with the physics because it IS the physics.
void TableView::draw_object_line(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (!m_has_preview || !table_at_rest()) return;

    const int target = called_ball();
    if (target < 0) return;

    // The preview stops AT the contact, so its final state is the cue ball on
    // the ghost and the object ball still at rest -- exactly the two bodies the
    // impulse takes.
    const core::Ball cue = cue_ball();
    core::Ball a{}, b{};
    bool have_a = false, have_b = false;
    for (const core::Ball& x : m_preview.final_balls) {
        if (x.id == cue.id)  { a = x; have_a = true; }
        if (x.id == target)  { b = x; have_b = true; }
    }
    if (!have_a || !have_b) return;

    core::resolve_ball_ball(a, b);

    const double mag = std::hypot(b.v.x, b.v.y);
    if (mag < 1e-12) return;

    // Direction in PIXELS is recovered by mapping two table points through the
    // viewport, never by assuming the y axis points the same way on both sides
    // of it (verify_render.py's discipline: recover the mapping, don't guess).
    double cx = 0.0, cy = 0.0, tx = 0.0, ty = 0.0;
    m_vp.to_px(b.r, cx, cy);
    m_vp.to_px(Vec3{b.r.x + (b.v.x / mag) * 0.1,
                    b.r.y + (b.v.y / mag) * 0.1, b.r.z}, tx, ty);
    double dx = tx - cx, dy = ty - cy;
    const double dl = std::hypot(dx, dy);
    if (dl < 1e-9) return;
    dx /= dl; dy /= dl;

    // ── s17: A LENGTH IN TABLE METRES, NOT IN PIXELS ────────────────────────
    // What stood here was a fixed 52.0px, and the comment defended it: a fixed
    // length "reads as an arrow and cannot be mistaken for a distance the ball
    // will travel." Scott asked for the opposite -- thinner, and more of the
    // direction -- so the refusal is overridden. The reason it existed does
    // not go away, and it is written down in PREDICTIONS_s17 rather than
    // deleted with the number.
    //
    // The length is now 0.50 m of TABLE, mapped through the viewport like
    // every other quantity this function draws. A pixel constant would mean
    // three different fractions of the table at three window sizes, and would
    // have to be re-picked the first time anyone resized -- the same reason
    // the ball's own radius below is recovered through `to_px` rather than
    // assumed. What the line says is "this far, that way", and "this far" has
    // to be a distance on the cloth for the sentence to be true.
    //
    // It is still NOT the distance the ball travels. That would be the solver
    // run one contact further from the post-impulse state, which is the honest
    // build and is the fix if this comes back (see prediction 2).
    double ex = 0.0, ey = 0.0;
    m_vp.to_px(Vec3{b.r.x + core::phys::ball_radius, b.r.y, b.r.z}, ex, ey);
    const double rpx = std::hypot(ex - cx, ey - cy);

    constexpr double kLineMetres = 0.50;
    double lx = 0.0, ly = 0.0;
    m_vp.to_px(Vec3{b.r.x + kLineMetres, b.r.y, b.r.z}, lx, ly);
    const double len = std::hypot(lx - cx, ly - cy);

    const double x0 = cx + dx * rpx,        y0 = cy + dy * rpx;
    const double x1 = cx + dx * (rpx + len), y1 = cy + dy * (rpx + len);

    // PUBLISH THE GEOMETRY, the way TableView publishes the pockets for
    // tools/verify_pockets.py and TipView publishes its face. A harness that
    // has to recover this arrow by matching amber pixels is competing with the
    // rails and the 1-ball for the same corner of the colour space -- which is
    // exactly what happened the first time it was checked. The app states what
    // it drew; the checker asserts against the statement.
    if (auto lg = log::get(log::Area::View))
        lg->info("aim: object {} dir {:.6f} {:.6f} from {:.1f} {:.1f} "
                 "to {:.1f} {:.1f} len {:.1f}px",
                 target, b.v.x / mag, b.v.y / mag,
                 x0, y0, x1, y1, std::hypot(x1 - x0, y1 - y0));

    // ── s17: THINNER, AND DASHED ────────────────────────────────────────────
    // 1.3px against the aim line's 1.6, and dashed on a shorter period so the
    // two are the same grammar without being the same line: white dashed is
    // the CUE ball's path out of the solver's keyframes, amber dashed is where
    // the OBJECT ball leaves. Colour carries the distinction, which is the one
    // channel that survives both of them being dashed.
    cr->save();
    cr->set_line_width(1.3);
    cr->set_line_cap(Cairo::Context::LineCap::ROUND);
    cr->set_dash(std::vector<double>{4.0, 4.0}, 0.0);
    cr->set_source_rgba(1.00, 0.78, 0.25, 0.92);   // amber: not the white aim line
    cr->move_to(x0, y0);
    cr->line_to(x1, y1);
    cr->stroke();
    cr->unset_dash();

    // The head, so the line has a direction and not just an orientation. It
    // keeps its weight while the shaft loses two thirds of its: a dashed line
    // ending in nothing is an orientation, and which END the ball goes towards
    // is the whole point of drawing it.
    const double hx = -dx, hy = -dy;
    const double px_ = -dy, py_ = dx;
    const double hl = 9.0, hw = 4.5;
    cr->move_to(x1, y1);
    cr->line_to(x1 + hx * hl + px_ * hw, y1 + hy * hl + py_ * hw);
    cr->line_to(x1 + hx * hl - px_ * hw, y1 + hy * hl - py_ * hw);
    cr->close_path();
    cr->fill();
    cr->restore();
}

void TableView::draw_potted_tray(const Cairo::RefPtr<Cairo::Context>& cr,
                                 int w, int h) const {
    (void)h;

    // ── s14: WHOSE BALLS THESE ARE IS NOW KNOWN, SO IT IS SHOWN ─────────────
    //
    // The comment that used to sit here said the owner was not knowable and
    // must not be guessed, and that laying the tray out BY GROUP would mean the
    // rules module later "adds a label and a colour, not a rewrite". That was
    // written before s7. The rules module exists, `GameState::group_for(player)`
    // is the assignment, and the promise is being collected: the groups do not
    // move, the SIDES are named.
    //
    // Player 1 left, player 2 right. A ball goes to the side of whoever OWNS
    // its group, not whoever sank it -- pot your opponent's ball and it lands
    // on their side, which is what a real ball return does and what was asked
    // for. Ownership is still the rules layer's answer; this function reads it
    // and never derives it.
    //
    // While the table is open nobody owns anything, so it stays solids-left /
    // stripes-right under neutral labels. Inventing an owner before the break
    // assigns one is exactly what the old comment was guarding against, and
    // that guard is still right.

    std::vector<int> solids, stripes;
    bool eight = false, scratch = false;

    // ── The potted set survives the shot that made it ───────────────────────
    // This used to read the CURRENT shot's events alone, so the tray emptied
    // itself the moment the next turn began -- it was showing "potted on this
    // shot", not "potted". `m_start` is the table as it stood before the shot,
    // and slate_game DROPS potted balls rather than flagging them, so absence
    // from it IS the record. The live shot is then layered on top, up to the
    // current sample time, so the tray still fills as the shot plays instead
    // of spoiling it.
    // A SET, not two lists, because a ball can be reported gone by more than
    // one channel and a tray that lists it twice is drawing a ball that does
    // not exist. The published composition caught exactly that on the first
    // run -- "solids[2 3 4 5 6 7 1]" -- which pixels never would have.
    bool potted[16] = {};

    // Two paths, two ways a ball is "gone", and they are NOT interchangeable:
    //
    //   A MATCH  -- slate_game DROPS a potted ball from the position, so
    //               absence from `m_start` is the record.
    //   PRACTICE -- the demos STAGE an arrangement of two or three balls, so
    //               absence means "never racked" and reading it as "sunk"
    //               fills the tray with thirteen balls nobody potted. That is
    //               what the first version of this did.
    //
    // So absence counts only when a session owns the table. `pocketed` and the
    // live shot's events count on both paths.
    if (m_session) {
        bool up[16] = {};
        for (const core::Ball& b : m_start)
            if (b.id >= 0 && b.id < 16) up[b.id] = true;
        for (int id = 1; id < 16; ++id) potted[id] = !up[id];
    }

    for (const core::Ball& b : m_start)
        if (b.pocketed && b.id > 0 && b.id < 16) potted[b.id] = true;

    // Up to the CURRENT sample time, so the tray fills as the shot plays
    // rather than spoiling it. Events are ordered in t.
    for (const core::Event& e : m_shot.result.events) {
        if (e.type != core::EventType::BallPocket) continue;
        if (e.t > m_t + 1e-12) break;
        if (e.ball_a == 0) scratch = true;
        else if (e.ball_a > 0 && e.ball_a < 16) potted[e.ball_a] = true;
    }

    // By id, which is also what keeps a ball in a fixed slot once it lands.
    for (int id = 1; id < 16; ++id) {
        if (!potted[id]) continue;
        if      (id == 8) eight = true;
        else if (id <  8) solids.push_back(id);
        else              stripes.push_back(id);
    }

    const double r    = 11.0;
    const double step = 2.4 * r;
    const double y    = cue::tray_band * 0.5;

    // The tray needs a bed of its own. It sits on the widget background, not on
    // the cloth, so the white labels and separators below were being drawn at
    // 10-40% alpha onto near-white and were invisible -- and the balls floated
    // on grey with nothing to read them against, which is the same complaint
    // the felt gradient exists to answer. Same timber as the rail surround, so
    // it reads as the table's ball return rather than as a stray panel.
    cr->set_source_rgb(0.24, 0.15, 0.09);
    cr->rectangle(8.0, 5.0, static_cast<double>(w) - 16.0, cue::tray_band - 11.0);
    cr->fill();
    cr->set_source_rgba(1, 1, 1, 0.07);          // a lit top edge
    cr->set_line_width(1.0);
    cr->move_to(8.0, 5.5);
    cr->line_to(static_cast<double>(w) - 8.0, 5.5);
    cr->stroke();


    // Which side each group sits on. The rules layer owns the assignment; this
    // reads it, and falls back to solids-left only while the table is open.
    bool  assigned  = false;
    bool  solids_left = true;
    if (m_session) {
        const rules::GameState& st = m_session->position().state;
        if (!st.table_open) {
            assigned    = true;
            solids_left = st.group_for(0) == rules::Group::Solids;
        }
    }

    const std::vector<int>& left  = solids_left ? solids  : stripes;
    const std::vector<int>& right = solids_left ? stripes : solids;

    // PUBLISH THE TRAY. The pockets, the tip's face and the object-ball arrow
    // all state what they drew so a harness can assert against the app's own
    // numbers instead of matching pixels -- and matching pixels for this one
    // failed twice, once on the arrow and once here, both times by measuring
    // the desktop. One line per change, not per frame.
    {
        std::string comp = assigned ? "p1[" : "solids[";
        for (int id : left)  comp += std::to_string(id) + " ";
        comp += assigned ? "] p2[" : "] stripes[";
        for (int id : right) comp += std::to_string(id) + " ";
        comp += "]";
        if (eight)   comp += " 8";
        if (scratch) comp += " scratch";
        if (assigned) {
            const rules::GameState& st = m_session->position().state;
            comp += " on:" + std::string(rules::to_string(st.group_for(0)))
                  + "/" + std::string(rules::to_string(st.group_for(1)));
            if (st.cleared(0)) comp += " p1-on-8";
            if (st.cleared(1)) comp += " p2-on-8";
        }
        if (comp != m_tray_last) {
            m_tray_last = comp;
            if (auto lg = log::get(log::Area::View))
                lg->info("tray: {}", comp);
        }
    }

    const double mid = w * 0.5;

    // ── s14: WHAT EACH PLAYER IS SHOOTING FOR, AS A BALL ────────────────────
    // A representative ball at the head of each side: a solid for the solids
    // player, a stripe for the stripes player, and THE 8 once that player has
    // cleared their group -- which is the moment the answer changes and the
    // moment it matters most. `cleared()` is the rules layer's own predicate,
    // so the emblem cannot disagree with the game about what is legal.
    //
    // Ringed and drawn a size down, because an unringed ball sitting in a tray
    // of potted balls reads as a potted ball. Same argument the scratch label
    // has carried since s6: the tray means one thing, so anything in it that
    // means something else has to say so.
    //
    // Text labels were tried first and abandoned: the bed is 32px tall and a
    // baseline above the row lands ON the balls. The emblem IS the label.
    auto emblem = [&](double ex, int player) {
        if (!assigned) return;
        const rules::GameState& st = m_session->position().state;
        const int id = st.cleared(player)
                         ? 8
                         : (st.group_for(player) == rules::Group::Solids ? 1 : 9);
        draw_ball_px(cr, ex, y, r * 0.8, id);
        cr->set_source_rgba(1, 1, 1, 0.5);
        cr->set_line_width(1.4);
        cr->arc(ex, y, r * 0.8 + 2.5, 0.0, 2.0 * M_PI);
        cr->stroke();
    };

    cr->set_source_rgba(1, 1, 1, 0.55);
    cr->set_font_size(10.0);
    cr->move_to(14.0, y + 4.0);
    cr->show_text("P1");
    emblem(46.0, 0);

    cr->set_source_rgba(1, 1, 1, 0.55);
    cr->move_to(mid + 42.0, y + 4.0);
    cr->show_text("P2");
    emblem(mid + 74.0, 1);

    // FIXED anchors, so a ball stays put once it lands instead of the whole
    // row reflowing every time another drops.
    double x = 76.0;
    for (int id : left) { draw_ball_px(cr, x, y, r, id); x += step; }
    cr->set_source_rgba(1, 1, 1, 0.22);
    cr->set_line_width(1.0);
    cr->move_to(mid - 34.0, 11.0);  cr->line_to(mid - 34.0, cue::tray_band - 11.0);
    cr->move_to(mid + 34.0, 11.0);  cr->line_to(mid + 34.0, cue::tray_band - 11.0);
    cr->stroke();
    if (eight) draw_ball_px(cr, mid, y, r, 8);

    x = mid + 104.0;
    for (int id : right) { draw_ball_px(cr, x, y, r, id); x += step; }

    // A scratch is not a pot -- the cue ball leaving play is a foul in every
    // rule set and belongs nowhere near either group. Far right, and named,
    // because an unlabelled white ball in a tray of potted balls reads as a
    // ball that was legally pocketed, which it never is.
    if (scratch) {
        const double sx = static_cast<double>(w) - 34.0;
        draw_ball_px(cr, sx, y, r, 0);
        cr->set_source_rgba(1.0, 0.55, 0.55, 0.85);
        cr->set_font_size(10.0);
        cr->move_to(sx - 52.0, y + 4.0);
        cr->show_text("scratch");
    }
}

void TableView::draw_aim(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (!m_has_preview || !table_at_rest()) return;
    if (m_preview.keyframes.empty()) return;

    // THE CUE BALL'S OWN PATH, out of the preview shot. Every point below is a
    // keyframe the solver produced; this function computes no geometry at all.
    // Between two keyframes the cue ball's path is a straight line -- which is
    // not an approximation but a theorem for a level cue strike, because the
    // contact-point velocity u = v + R(z x w) is parallel to the aim for any
    // legal tip offset, so friction never has a lateral component. The suite
    // asserts it as a lateral deviation in metres.
    const core::Ball cue = cue_ball();

    std::vector<Vec3> path;
    for (const core::Keyframe& k : m_preview.keyframes)
        for (const core::Ball& b : k.balls)
            if (b.id == cue.id) { path.push_back(b.r); break; }
    if (path.size() < 2) return;

    cr->save();
    cr->set_line_width(1.6);
    cr->set_dash(std::vector<double>{6.0, 5.0}, 0.0);
    cr->set_source_rgba(1.0, 1.0, 1.0, 0.55);
    double px = 0.0, py = 0.0;
    m_vp.to_px(path.front(), px, py);
    cr->move_to(px, py);
    for (std::size_t i = 1; i < path.size(); ++i) {
        m_vp.to_px(path[i], px, py);
        cr->line_to(px, py);
    }
    cr->stroke();
    cr->unset_dash();

    // ── s20: WHERE IT MET THE RAIL ──────────────────────────────────────────
    // A small mark at each cushion contact. The line already bends there, so
    // this adds no information a careful eye could not get -- but the request
    // was to LEARN the rebound, and a rebound you can point at is easier to
    // learn than one you have to infer from a kink. The positions come from
    // the keyframe at the event's own instant, so a mark cannot sit anywhere
    // the solver did not put the ball.
    const double r = phys::ball_radius * m_vp.scale;
    for (const core::Event& e : m_preview.result.events) {
        if (e.type != core::EventType::BallCushion || e.ball_a != cue.id) continue;
        const std::vector<core::Ball> at = m_preview.state_at(e.t);
        for (const core::Ball& b : at) {
            if (b.id != cue.id) continue;
            m_vp.to_px(b.r, px, py);
            cr->set_source_rgba(1.0, 0.95, 0.75, 0.7);
            cr->arc(px, py, r * 0.28, 0.0, 2.0 * M_PI);
            cr->fill();
            break;
        }
    }

    // THE GHOST BALL: the cue ball where it stops being a function of the
    // strike alone -- at its first BALL contact, or where it runs out of speed
    // if it never reaches one.
    //
    // ── s20: AND NOT WHEN THE CAP CUT THE LINE OFF ──────────────────────────
    // The preview now runs past rails and gives up after `preview_cushions` of
    // them. A ghost ball drawn at THAT point would be the picture claiming the
    // cue ball stops there, which is the one thing this preview has never done
    // -- the ghost has always meant "here is where the strike stops deciding".
    // A line that was truncated for legibility ends in nothing, because
    // nothing is what the solver has to say about it.
    bool capped = false;
    for (auto it = m_preview.result.events.rbegin();
         it != m_preview.result.events.rend(); ++it) {
        if (!core::is_contact(it->type)) continue;
        capped = (it->type == core::EventType::BallCushion);
        break;
    }
    if (!capped) {
        m_vp.to_px(path.back(), px, py);
        cr->set_line_width(1.4);
        cr->set_source_rgba(1.0, 1.0, 1.0, 0.75);
        cr->arc(px, py, r, 0.0, 2.0 * M_PI);
        cr->stroke();
    }
    cr->restore();
}

void TableView::draw_cue(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (!table_at_rest()) return;

    // ── s13: THE CUE IS ALWAYS THERE, BECAUSE THE AIM ALWAYS IS ─────────────
    // The old gate hid the stick unless the pointer was over the cloth or a
    // stroke was live, which made sense when the aim was a consequence of where
    // the mouse happened to be: with nothing committed there was nothing
    // truthful to draw. Now the aim is a SETTING the player chose and the power
    // is another, so the cue is the picture of a shot that exists whether or not
    // a hand is currently on the table -- and a player who aims, moves the
    // mouse away, and reaches for Space must still be able to see what they are
    // about to hit.
    //
    // Only two things can make it untruthful, and both still gate it: a table
    // still moving, and no cue ball to sit behind.
    if (m_placing) return;

    const core::Ball cue = cue_ball();
    if (cue.pocketed) return;

    double bx = 0.0, by = 0.0;
    m_vp.to_px(cue.r, bx, by);

    // Along the aim, in PX. The y flip means the screen angle is the negative
    // of the table angle; taken from the viewport's own mapping rather than
    // written out again, so a change to the flip cannot leave the cue pointing
    // one way and the ball going the other.
    double ax = 0.0, ay = 0.0;
    m_vp.to_px(cue.r + Vec3{std::cos(m_aim.pending.aim),
                            std::sin(m_aim.pending.aim), 0.0}, ax, ay);
    const double ux = ax - bx, uy = ay - by;     // unit aim, in px
    const double un = std::hypot(ux, uy);
    if (un < 1e-9) return;
    const double dx = ux / un, dy = uy / un;

    // The tip sits one ball radius off the centre, plus the backswing. A real
    // cue is 1.45 m, drawn at the table's own scale so it looks like a cue on
    // this table rather than a line of some pixel length.
    const double R    = phys::ball_radius * m_vp.scale;
    const double back = (R + m_aim.backswing * m_vp.scale);
    const double len  = 1.45 * m_vp.scale;

    const double tipx = bx - dx * back,      tipy = by - dy * back;
    const double butx = tipx - dx * len,     buty = tipy - dy * len;

    // Tapered: a cue is about 13 mm at the tip and 30 mm at the butt. Drawn as
    // a quad rather than a stroked line so the taper is visible at all.
    const double half_tip = std::max(1.2, 0.0065 * m_vp.scale);
    const double half_but = std::max(2.0, 0.0150 * m_vp.scale);
    const double nx = -dy, ny = dx;

    cr->save();
    cr->move_to(tipx + nx * half_tip, tipy + ny * half_tip);
    cr->line_to(butx + nx * half_but, buty + ny * half_but);
    cr->line_to(butx - nx * half_but, buty - ny * half_but);
    cr->line_to(tipx - nx * half_tip, tipy - ny * half_tip);
    cr->close_path();
    auto grad = Cairo::LinearGradient::create(tipx, tipy, butx, buty);
    grad->add_color_stop_rgb(0.00, 0.86, 0.74, 0.52);
    grad->add_color_stop_rgb(0.55, 0.66, 0.46, 0.26);
    grad->add_color_stop_rgb(1.00, 0.30, 0.19, 0.12);
    cr->set_source(grad);
    cr->fill_preserve();
    cr->set_source_rgba(0.0, 0.0, 0.0, 0.45);
    cr->set_line_width(1.0);
    cr->stroke();

    // The ferrule and the chalked tip, so the business end reads at a glance.
    cr->set_source_rgb(0.93, 0.92, 0.88);
    cr->move_to(tipx + nx * half_tip, tipy + ny * half_tip);
    cr->line_to(tipx - dx * 0.030 * m_vp.scale + nx * half_tip,
                tipy - dy * 0.030 * m_vp.scale + ny * half_tip);
    cr->line_to(tipx - dx * 0.030 * m_vp.scale - nx * half_tip,
                tipy - dy * 0.030 * m_vp.scale - ny * half_tip);
    cr->line_to(tipx - nx * half_tip, tipy - ny * half_tip);
    cr->close_path();
    cr->fill();
    cr->restore();
}

// ── s10: THE PLAYED MATCH ────────────────────────────────────────────────────
//
// Everything below moves state between the session and the head. Not one line
// of it decides anything about the game: whose turn it is, whether a placement
// is legal and what a shot MEANT are all asked of `game::Session`, which is
// the same code a replayed file runs through. The head owns the pointer and
// the frame clock, and that is the whole of what it owns.

void TableView::new_game() {
    cancel_auto_turn();   // s21: and none survives a re-rack
    ++m_rack_seed;
    // s14: `bar_8ball()` rather than `wpa_8ball()` -- see rules/Rules.hpp. One
    // flag apart, and the flag is the one that decides whether potting a ball
    // you did not call ends your turn.
    m_session = std::make_unique<game::Session>(m_rack_seed, m_ruleset);
    m_watching = false;
    m_playback = {};
    m_call     = rules::Call::none();
    m_verdict.clear();
    m_shot      = {};
    m_shot_done = false;
    m_live      = false;
    m_t         = 0.0;
    m_shot_name = "a new match -- player 1 to break";

    adopt_position();

    if (auto lg = log::get(log::Area::Physics)) {
        // THE SEED IS THE RECORD, and in a game it is half the file. Published
        // for the same reason every shot's seed has been since s7: it is the
        // one input that cannot be recomputed from anything else.
        lg->info("game: new match, seed {}, player 0 to break", m_rack_seed);
    }
    m_aim_changed.emit();
    queue_draw();
}

// WHERE THE SESSION SAYS THE TABLE IS. Called after every turn and after every
// undo, and it is the only path by which a game's arrangement reaches the
// screen. Note what is NOT here: no respot, no scratch handling, no opinion
// about the cue ball at all. s9 had four lines that put a scratched cue ball
// back on the head spot; the rules call that ball in hand, and the head's job
// is to notice it is owed rather than to invent where it goes.
void TableView::adopt_position() {
    if (!m_session) return;

    const game::Position& p = m_session->position();
    m_start   = p.balls;
    m_placing = p.ball_in_hand;
    m_placed  = false;
    m_verdict = m_session->narrative();

    if (m_placing) {
        // Start the ghost somewhere legal so the first frame is not red for a
        // reason the player did not cause. `nearest_placement` is the same
        // search the naive player uses -- one answer to "where would a ball
        // fit", not two.
        m_place_at = game::nearest_placement(
            p, core::Vec3{table::head_spot_x, 0.0, phys::ball_radius});
        m_place_why = game::check_placement(p, m_place_at);
        if (auto lg = log::get(log::Area::Physics))
            lg->info("game: ball in hand for player {}{}", p.state.player + 1,
                     p.behind_head_string ? " (behind the head string)" : "");
    }

    refresh_preview();
}

void TableView::place_cue_at(const core::Vec3& where) {
    // ── s14: BALL IN HAND LASTS UNTIL THE SHOT, NOT UNTIL THE FIRST CLICK ───
    // The gate was `m_placing` alone, and the handler clears `m_placing` as
    // soon as a ball lands -- so a player got exactly ONE placement and then
    // the table stopped listening. That is not ball in hand; a player may keep
    // moving the ball until they strike.
    //
    // `m_placing` cannot simply stay true, because `refresh_preview()` returns
    // early while it is set and the player would lose the aim line they are
    // placing FOR. So the two facts get separated: `m_placing` means "no ball
    // down yet, draw the ghost and hold the preview", and `m_placed` means "a
    // placement is on the table and still editable". A click is accepted for
    // either, and the turn clears both (see adopt_position and take_turn).
    if (!m_session) return;
    if (!m_placing && !m_placed) return;
    if (!m_session->position().ball_in_hand) return;

    // ── s13: A CLICK LANDS THE BALL, ALWAYS ─────────────────────────────────
    // Until s13 an illegal click was REFUSED and said so, on the argument that
    // a silent snap answers a different question from the one the player
    // asked. The argument was sound and the behaviour was still wrong in use:
    // a player clicking near a rail got nothing at all, twice, and had to
    // discover the legal band by trial.
    //
    // So it snaps AND says so. `nearest_placement` is the rules layer's own
    // function -- the same one the AI player places with (game/Player.cpp) --
    // so the head gains no second opinion about where a ball may sit, which is
    // the shape that made the drawn pocket throat 34 mm too wide until s7. The
    // reason the ball moved is logged rather than swallowed, which keeps what
    // the old refusal was protecting.
    core::Vec3 at = where;
    const game::Placement asked = game::check_placement(m_session->position(), at);
    if (asked != game::Placement::Ok) {
        at = game::nearest_placement(m_session->position(), where);
        if (auto lg = log::get(log::Area::View))
            lg->info("place: {} -- moved to the nearest legal centre {:.4f} {:.4f}",
                     game::to_string(asked), at.x, at.y);
    }

    const game::Placement why = game::check_placement(m_session->position(), at);
    m_place_why = why;
    if (why != game::Placement::Ok) {
        // `nearest_placement` could not find one. That is a table with nowhere
        // legal to put a ball, which is a rules-layer answer and not something
        // the head may paper over.
        if (auto lg = log::get(log::Area::View))
            lg->info("place: refused -- {} (no legal centre near it)",
                     game::to_string(why));
        queue_draw();
        return;
    }

    // EVERYTHING BELOW USES `at`, THE SNAPPED CENTRE, NOT `where`, THE CLICK.
    // The drawn ball, the recorded placement and the previewed shot are the
    // same coordinate or they are three descriptions of a game nobody is
    // playing.
    m_placement = at;
    m_place_at  = at;
    m_placed    = true;
    m_placing   = false;

    // The cue ball joins the drawn table immediately, so aiming works before
    // the turn exists. The RECORD of the placement rides on the turn, because
    // that is where a match file keeps it (game/Match.hpp).
    bool found = false;
    for (core::Ball& b : m_start)
        if (b.id == 0) { b = core::Ball::at(0, at.x, at.y); found = true; break; }
    if (!found) m_start.insert(m_start.begin(), core::Ball::at(0, at.x, at.y));

    if (auto lg = log::get(log::Area::Physics))
        lg->info("place: cue ball at {:.17g} {:.17g}", at.x, at.y);

    refresh_preview();
    m_aim_changed.emit();
    queue_draw();
}

// The keyboard's half of a gesture that is otherwise a click. It exists
// because of s9's lesson: a key is an ADDRESS and a pixel is a guess about
// where an address is drawn, and a harness that has to click a ghost ball into
// place is a harness holding a second copy of the layout. It is also what a
// person wants when they do not care where the ball goes.
void TableView::take_ball_in_hand() {
    if (!m_session || !m_placing) return;
    place_cue_at(m_place_at);
}

// THE CALLED BALL IS THE SOLVER'S OWN ANSWER. Not a guess and not a menu: the
// preview already knows what the cue ball meets first, because it is a real
// shot stopped at the first contact (cue::Extent::ToFirstContact). Reading the
// call's ball off it means the head cannot show you aiming at the 3 and record
// a call on the 5.
//
// It is a DEFAULT rather than a law -- a combination is a legal shot and names
// a ball the cue never touches -- but s10 ships the default only, and the
// place a future session adds "call a different ball" is here.
int TableView::called_ball() const {
    if (!m_has_preview) return -1;
    const rules::ShotReport rep = rules::read_shot(m_preview.result);
    return rep.first_contact;
}

void TableView::cycle_call_pocket() {
    if (!m_session) return;
    const int n = static_cast<int>(core::pockets().size());
    m_call.ball   = call_ball();
    m_call.pocket = (m_call.pocket < 0) ? 0 : (m_call.pocket + 1) % n;
    if (auto lg = log::get(log::Area::View))
        lg->info("call: {} into pocket {}", m_call.ball, m_call.pocket);
    m_aim_changed.emit();
    queue_draw();
}

void TableView::clear_call() {
    m_call = rules::Call::none();
    if (auto lg = log::get(log::Area::View)) lg->info("call: cleared");
    m_aim_changed.emit();
    queue_draw();
}

// ── s15: THE ONE SHOT WHERE NOT CALLING IS A LOSS ────────────────────────────
// Reported from play, twice: a player clears their group, shoots at the 8, and
// nothing tells them a pocket is owed. `adjudicate()` is right and has been:
//
//     const bool called_it = !rules.call_shot ||
//                            (call.ball == kEightId && call.pocket == report.eight_pocket);
//     v.winner = legal_eight ? shooter : (1 - shooter);
//
// An uncalled 8 is not a foul and not a passed turn -- it hands the game to the
// other player. And s14 m8 made that edge sharper than anyone intended: with
// `uncalled_pot_ends_turn` false, calling costs NOTHING on all fifteen object
// balls, so the whole game teaches the player to ignore it and then the one
// shot that cannot forgive it looks exactly like the others.
//
// This is the s14 pattern a fourth time -- a rule the code gets right that the
// window never explains -- except the penalty here is terminal rather than a
// passed turn, which is why it earns a refusal and not just a sentence.
//
// EVERY PREDICATE HERE IS THE RULES LAYER'S OWN. `call_shot` is read off the
// session's live RuleSet rather than a copy, so a game started under a slop
// ruleset is not gated; `cleared()` decides when the 8 is the object ball, the
// same function the tray emblem turns into an 8 with. A head that answered
// either question for itself would be a second opinion about the rules, which
// is the shape that made the drawn pocket throat 34 mm too wide until s7.
bool TableView::owes_eight_call() const {
    if (!m_session) return false;
    if (!m_session->rules().call_shot) return false;

    const rules::GameState& st = m_session->position().state;
    if (st.over || st.table_open) return false;
    if (!st.cleared(st.player)) return false;      // not on the 8 yet

    return m_call.pocket < 0 || m_call.ball != rules::kEightId;
}

// ── s15: THE GATE HAD A DOOR WITH NO HANDLE ──────────────────────────────────
// Found by driving a real game to the 8 rather than by reading the predicate.
// The refusal fired correctly and told the player to press Ctrl+K, and Ctrl+K
// then built `call: -1 into pocket 0` -- because `cycle_call_pocket` names its
// ball with `called_ball()`, which is the PREVIEW's first contact, and a player
// who has not aimed at anything has no first contact. The gate demanded a call
// naming the 8 and the only control that offered to make one could not name it.
//
// An instruction that points at a control which cannot satisfy it is worse than
// no instruction: the player does as they are told, nothing happens, and now
// they distrust the message as well as the game.
//
// The fix is the rules being honest about themselves. `called_ball()`'s own
// comment says it is "a DEFAULT rather than a law" -- true while any of fifteen
// balls might be the target. Once a player has cleared their group there is no
// choice left to default: the 8 is the only ball they may legally call, so the
// call names it whether or not the cue is pointed at it yet.
//
// `called_ball()` is left alone. draw_object_line asks it what will ACTUALLY be
// struck, which is a different question and still wants the preview's answer --
// folding the two would put the departure arrow on a ball the cue ball never
// reaches.
int TableView::call_ball() const {
    if (!m_session) return called_ball();
    const rules::GameState& st = m_session->position().state;
    if (!st.over && !st.table_open && st.cleared(st.player))
        return rules::kEightId;
    return called_ball();
}

void TableView::undo_turn() {
    // s21: THE UNDO CANCELS THE MACHINE'S PENDING TURN, and this is the whole
    // reason the arming site is on_tick rather than adopt_position(). A player
    // undoing into the machine's seat means to take that seat back, not to
    // watch the same shot replayed at them.
    cancel_auto_turn();
    if (!m_session) return;
    if (!m_session->undo()) {
        if (auto lg = log::get(log::Area::Physics))
            lg->info("undo: nothing to undo");
        return;
    }
    // The shot that WAS on screen is gone with the turn that made it. Keeping
    // its predicted paths drawn would be the trace of a shot the match no
    // longer contains -- the renderer showing something the model does not
    // know, which is the failure this project exists to catch.
    m_shot      = {};
    m_shot_done = false;
    m_live      = false;
    m_t         = 0.0;
    m_shot_name = "undone -- back one turn";
    m_call      = rules::Call::none();
    adopt_position();

    if (auto lg = log::get(log::Area::Physics))
        lg->info("undo: {} turn(s) remain", m_session->turns());
    m_aim_changed.emit();
    queue_draw();
}

void TableView::save_match() {
    if (!m_session) {
        if (auto lg = log::get(log::Area::Physics))
            lg->info("save: no match in progress");
        return;
    }
    m_match_path = game::match_path();
    std::string err;
    if (!game::save(m_session->match(), m_match_path, err)) {
        if (auto lg = log::get(log::Area::Physics)) lg->warn("save: {}", err);
        m_shot_name = "save failed: " + err;
    } else {
        if (auto lg = log::get(log::Area::Physics))
            lg->info("save: {} turn(s) written to {}",
                     m_session->turns(), m_match_path);
        m_shot_name = "saved " + std::to_string(m_session->turns()) +
                      " turn(s) to " + m_match_path;
    }
    queue_draw();
}

void TableView::open_match() {
    cancel_auto_turn();
    m_match_path = game::match_path();
    game::Match m;
    std::string err;
    if (!game::load(m, m_match_path, err)) {
        if (auto lg = log::get(log::Area::Physics)) lg->warn("open: {}", err);
        m_shot_name = "open failed: " + err;
        queue_draw();
        return;
    }

    // RESUMED, not reconstructed. `Session::resume` is the fold over the same
    // step() a live game runs, so opening a match and having played it are the
    // same position by construction rather than by agreement.
    std::string resume_err;
    game::Session s = game::Session::resume(m, resume_err);
    if (!resume_err.empty()) {
        if (auto lg = log::get(log::Area::Physics))
            lg->warn("open: the match is malformed -- {}", resume_err);
        m_shot_name = "malformed match: " + resume_err;
        queue_draw();
        return;
    }

    m_session   = std::make_unique<game::Session>(std::move(s));
    m_rack_seed = m.rack_seed;
    m_watching  = false;
    m_call      = rules::Call::none();
    m_shot      = {};
    m_shot_done = false;
    m_live      = false;
    m_t         = 0.0;
    m_shot_name = "opened " + std::to_string(m_session->turns()) +
                  " turn(s) from " + m_match_path;
    adopt_position();

    if (auto lg = log::get(log::Area::Physics))
        lg->info("open: {} turn(s) from {}, seed {}",
                 m_session->turns(), m_match_path, m.rack_seed);
    m_aim_changed.emit();
    queue_draw();
}

// WATCH IT BACK. The shots are the replay's, played in order at the frame
// clock. Nothing here re-simulates and nothing is stored back: a watched turn
// and a played one are the same draw call over the same kind of value, which
// is why this is a dozen lines and not a feature.
void TableView::watch_match() {
    cancel_auto_turn();
    m_match_path = game::match_path();
    game::Match m;
    std::string err;
    if (!game::load(m, m_match_path, err)) {
        if (auto lg = log::get(log::Area::Physics)) lg->warn("watch: {}", err);
        m_shot_name = "open failed: " + err;
        queue_draw();
        return;
    }

    m_playback = game::replay(m);
    if (!m_playback.ok || m_playback.shots.empty()) {
        if (auto lg = log::get(log::Area::Physics))
            lg->warn("watch: {}", m_playback.ok ? "the match has no turns"
                                                : m_playback.error);
        m_shot_name = m_playback.ok ? "nothing to watch" : m_playback.error;
        queue_draw();
        return;
    }

    m_rack_seed = m.rack_seed;
    m_watching  = true;
    m_placing   = false;
    m_placed    = false;

    if (auto lg = log::get(log::Area::Physics))
        lg->info("playback: {} turn(s), seed {}", m_playback.turns_played, m.rack_seed);

    begin_watching(0);
    m_aim_changed.emit();
}

void TableView::begin_watching(std::size_t turn) {
    if (turn >= m_playback.shots.size()) {
        m_watching  = false;
        m_shot_done = true;
        m_live      = false;
        m_start     = m_shot.final_balls;
        if (auto lg = log::get(log::Area::Physics))
            lg->info("playback: finished");
        queue_draw();
        return;
    }

    m_pb_turn = turn;
    m_shot    = m_playback.shots[turn];
    // The arrangement the turn was played FROM is the shot's own first
    // keyframe. There is no second record of it to disagree with -- the
    // placement and any respot are already baked into the initial condition
    // the solver was handed.
    m_start     = m_shot.state_at(0.0);
    m_live      = true;
    m_shot_done = false;
    m_t         = 0.0;
    m_t0_us     = 0;
    m_has_preview = false;

    const std::string& n = m_playback.verdicts[turn].narrative;
    m_shot_name = "watching turn " + std::to_string(turn + 1) + " of " +
                  std::to_string(m_playback.turns_played) + "  --  " + n;
    m_verdict   = n;

    if (auto lg = log::get(log::Area::Physics))
        lg->info("playback: turn {}", turn + 1);
    log_shot_summary("watched");

    if (!m_tick_id)
        m_tick_id = add_tick_callback(sigc::mem_fun(*this, &TableView::on_tick));
    queue_draw();
}

// The empirical channel for a shot that nobody staged. Same lines the demo bar
// publishes, from the same place, so `tools/verify_render.py` and the smoke's
// game steps read one format and not two -- and so a PLAYED turn and a WATCHED
// one can be compared line for line, which is the whole claim of the milestone.
void TableView::log_shot_summary(const char* tag) const {
    auto lg = log::get(log::Area::Physics);
    if (!lg) return;

    int hits = 0, rails = 0, pots = 0;
    for (const auto& e : m_shot.result.events) {
        if (e.type == core::EventType::BallBall)    ++hits;
        if (e.type == core::EventType::BallCushion) ++rails;
        if (e.type == core::EventType::BallPocket)  ++pots;
    }
    lg->info("  {}: {} event(s), {} collision(s), {} rail hit(s), {} pot(s), {:.4f}s",
             tag, m_shot.result.events.size(), hits, rails, pots,
             m_shot.result.duration);
    for (const core::Ball& b : m_shot.final_balls)
        lg->info("  final ball {} {} {:.6f} {:.6f}",
                 b.id, b.pocketed ? "POCKETED" : "ON", b.r.x, b.r.y);
}

// ── The click: placing a ball, and naming a pocket ───────────────────────────
//
// Two gestures on two buttons, because a pointer must not mean two things at
// once. Button 1 puts the cue ball down when one is owed and does nothing
// otherwise -- the drag gesture already owns button 1 for the stroke, and a
// press-release with no meaningful pull is a click rather than a shot at some
// tiny speed (cue::min_backswing), which is the property that makes them
// coexist.
void TableView::on_click(int n, double px, double py) {
    (void)n;
    // s14: `m_placed` as well as `m_placing`, so the ball stays movable until
    // the shot. The gate was in two places and only one of them was found on
    // the first pass -- place_cue_at's own guard let the second click through
    // and this one still swallowed it, which is why the fix took two goes and
    // is worth a line saying so. place_cue_at holds the real predicate
    // (the session still owing a placement); this is just the gesture.
    if (!m_session) return;
    if (!m_placing && !m_placed) return;
    place_cue_at(m_vp.to_table(px, py));
}

// Button 3 names the pocket under the pointer. The pocket list is the core's
// (core::pockets()), so the region the player clicks and the pocket the call
// records are the same object -- a second table of pocket positions in this
// file is the exact drift that made the drawn throat 34 mm too wide in s7.
void TableView::on_call_click(int n, double px, double py) {
    (void)n;
    if (!m_session) return;

    const core::Vec3 at = m_vp.to_table(px, py);
    int    best = -1;
    double best_d2 = 0.25 * 0.25;      // within 25 cm of a mouth's midpoint
    for (const core::Pocket& p : core::pockets()) {
        const double dx = p.centre.x - at.x, dy = p.centre.y - at.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 < best_d2) { best_d2 = d2; best = p.index; }
    }

    if (best < 0) { clear_call(); return; }
    m_call.ball   = call_ball();
    m_call.pocket = best;
    if (auto lg = log::get(log::Area::View))
        lg->info("call: {} into pocket {}", m_call.ball, m_call.pocket);
    m_aim_changed.emit();
    queue_draw();
}

// ── Drawing the game ─────────────────────────────────────────────────────────

void TableView::draw_ghost(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (!m_placing) return;

    double px, py;
    m_vp.to_px(m_place_at, px, py);
    const double r  = phys::ball_radius * m_vp.scale;
    const bool   ok = m_place_why == game::Placement::Ok;

    cr->save();
    cr->set_line_width(2.0);
    if (ok) cr->set_source_rgba(0.85, 1.0, 0.85, 0.55);
    else    cr->set_source_rgba(1.0, 0.45, 0.40, 0.55);
    circle(cr, px, py, r);
    cr->fill_preserve();
    cr->set_source_rgba(1, 1, 1, ok ? 0.9 : 0.5);
    cr->stroke();

    // The head string, drawn only while a restricted placement is owed --
    // which is the only time it means anything. A line that is always there is
    // decoration; a line that appears when it constrains you is an answer.
    if (m_session && m_session->position().behind_head_string) {
        double x0, y0, x1, y1;
        m_vp.to_px(Vec3{table::head_string_x,  table::half_width, 0}, x0, y0);
        m_vp.to_px(Vec3{table::head_string_x, -table::half_width, 0}, x1, y1);
        cr->set_source_rgba(1, 1, 1, 0.35);
        cr->set_line_width(1.0);
        cr->move_to(x0, y0);
        cr->line_to(x1, y1);
        cr->stroke();
    }
    cr->restore();
}

void TableView::draw_call(const Cairo::RefPtr<Cairo::Context>& cr) const {
    if (!m_session) return;

    // ── s15: SHOW THE CHOICE, DON'T ONLY DESCRIBE IT ─────────────────────────
    // While the 8 owes a pocket, every mouth is ringed -- the picture of "pick
    // one of these", which a status line can only talk about. Dashed and at
    // half the chosen ring's alpha, because "these are your options" and "this
    // is the one you named" must not read as the same mark.
    //
    // The positions are `core::pockets()`, the SAME list `on_call_click`
    // matches a right-click against. A second table of pocket centres in this
    // file is exactly the drift that drew the throat 34 mm too wide until s7:
    // the player would be aiming at one set of marks and calling against
    // another.
    if (owes_eight_call()) {
        for (const core::Pocket& p : core::pockets()) {
            double px, py;
            m_vp.to_px(p.centre, px, py);
            cr->save();
            cr->set_source_rgba(1.0, 0.85, 0.35, 0.40);
            cr->set_line_width(2.0);
            cr->set_dash(std::vector<double>{5.0, 5.0}, 0.0);
            circle(cr, px, py, phys::ball_radius * m_vp.scale * 1.9);
            cr->stroke();
            cr->restore();
        }
    }

    if (m_call.pocket < 0) return;
    for (const core::Pocket& p : core::pockets()) {
        if (p.index != m_call.pocket) continue;
        double px, py;
        m_vp.to_px(p.centre, px, py);
        cr->save();
        cr->set_source_rgba(1.0, 0.85, 0.35, 0.85);
        cr->set_line_width(3.0);
        circle(cr, px, py, phys::ball_radius * m_vp.scale * 1.9);
        cr->stroke();
        cr->restore();
    }
}

// ── s14: the turn, as a sentence ─────────────────────────────────────────────
// The SAME facts draw_game_hud has printed since s10, composed for a reader
// instead of for a diagnostician. The view still owns them, because the view
// is what holds the session; what it stops owning is whether they are legible,
// which is the shell's job and a widget's job (CANON: "in your face" design --
// a control the user can point at beats a string in a corner).
//
// Deliberately says nothing about the match seed or the turn NUMBER. Those are
// diagnostics and they stay in the HUD; putting them here is what made the one
// fact a player needs impossible to find among four they do not.
Glib::ustring TableView::turn_summary() const {
    if (m_watching)
        return Glib::ustring::compose(
            "Watching  --  turn %1 of %2",
            static_cast<int>(m_pb_turn + 1),
            static_cast<int>(m_playback.turns_played));

    if (!m_session)
        return "Practice table  --  New game to keep score";

    const game::Position& p = m_session->position();

    if (p.state.over)
        return p.state.winner >= 0
            ? Glib::ustring::compose("GAME OVER  --  Player %1 wins",
                                     p.state.winner + 1)
            : Glib::ustring("GAME OVER");

    const Glib::ustring who =
        Glib::ustring::compose("Player %1 to shoot", p.state.player + 1);

    const Glib::ustring what =
        p.state.table_open
            ? Glib::ustring("table open")
            : Glib::ustring(rules::to_string(p.state.group_for(p.state.player)));

    // Ball in hand is the one thing that changes what the player must DO next,
    // so it displaces the group rather than sitting beside it.
    if (m_placing)
        return Glib::ustring::compose("%1  --  BALL IN HAND, click to place", who);

    // s15: the same shape as BALL IN HAND above, and for the same reason -- the
    // game is WAITING ON THE PLAYER, and the corner is where it says so. This
    // line is the one that was missing when the 8 was reported twice: the
    // status read the ordinary sentence on the one shot that is not ordinary.
    if (owes_eight_call())
        return Glib::ustring::compose("%1  --  ON THE 8: CALL A POCKET", who);

    return Glib::ustring::compose("%1  --  %2", who, what);
}

Glib::ustring TableView::status_detail() const {
    if (m_watching || !m_session) return {};
    const game::Position& p = m_session->position();

    if (m_placing)
        return Glib::ustring::compose(
            "ball in hand%1 -- click to place%2",
            p.behind_head_string ? " behind the head string" : "",
            m_place_why == game::Placement::Ok
                ? Glib::ustring()
                : Glib::ustring("   [") + game::to_string(m_place_why) + "]");

    const int cb = m_call.ball >= 0 ? m_call.ball : call_ball();

    // s15: INSTRUCT, DON'T REPORT. Below this the line says "call: none" in the
    // same words on the 8 as on the 3 -- true, and useless, because on the 3 it
    // costs nothing and on the 8 it is the game. Naming the consequence is the
    // point: a player who reads "call: none" has been told the state and not
    // the stake, and the stake is the only reason the state matters.
    if (owes_eight_call())
        return Glib::ustring(
            "ON THE 8 -- name a pocket before you shoot: right-click a pocket, "
            "or Ctrl+K to cycle.  Potting the 8 uncalled LOSES THE GAME.");

    if (m_call.pocket >= 0)
        return Glib::ustring::compose(
            "call: %1 into pocket %2   (right-click a pocket to change, "
            "Ctrl+K to cycle)", cb, m_call.pocket);
    return Glib::ustring::compose(
        "call: none   (you will hit %1 first; right-click a pocket to call it)",
        cb >= 0 ? std::to_string(cb) : "nothing");
}

void TableView::set_aim_error(double rad) {
    m_plan_opt.aim_error = rad;
    if (auto lg = log::get(log::Area::Physics))
        lg->info("opponent: aim error {:.4f} rad ({})", rad,
                 rad <= 0.0 ? "perfect -- the oracle, it will not miss"
                            : "it can miss the pot it called");
}

void TableView::set_ruleset(const rules::RuleSet& r) {
    m_ruleset = r;
    if (auto lg = log::get(log::Area::Physics))
        lg->info("rules: {} selected (applies at the next New game)", r.name);
}

// ── s14: the assist ──────────────────────────────────────────────────────────
void TableView::set_show_paths(bool on) {
    if (on == m_show_paths) return;
    m_show_paths = on;
    if (auto lg = log::get(log::Area::View))
        lg->info("view: ball paths {}", on ? "ON" : "OFF");
    queue_draw();
}

void TableView::draw_game_hud(const Cairo::RefPtr<Cairo::Context>& cr,
                              int w, int h) const {
    (void)w;
    (void)h;
    if (!m_session && !m_watching) return;

    cr->save();
    cr->set_font_size(12.0);

    if (m_watching) {
        cr->set_source_rgba(0.80, 0.90, 1.00, 0.95);
        cr->move_to(14.0, 22.0);
        cr->show_text(Glib::ustring::compose(
            "WATCHING turn %1 of %2   --   %3",
            static_cast<int>(m_pb_turn + 1),
            static_cast<int>(m_playback.turns_played), m_verdict));
        cr->restore();
        return;
    }

    if (!m_show_details) return;   // seed and turn: developer readout

    const game::Position& p = m_session->position();
    const rules::Group    g = p.state.group_for(p.state.player);

    (void)g;

    // ── s14: THE HUD GETS OFF THE BALL RETURN ───────────────────────────────
    // These three lines were baselined at y = 22, 38 and 54. The tray's bed is
    // y 5..37, so the first two were drawn straight across P1's potted balls
    // and had been since the tray gained a bed -- reported from play as "the
    // upper left text is over the balls", which is what a screenshot shows in
    // one glance and what a pixel check told me twice in a form I misread.
    //
    // Everything below now starts BELOW `cue::tray_band`, and the line that
    // named the player is gone entirely: whose shot it is and what they are on
    // is the bottom-right label's job, and saying it twice in two sizes is two
    // writers of one fact. What stays here is the DIAGNOSTIC half -- the seed
    // and the turn number -- which is what the corner is good for.
    const double hud_y = cue::tray_band + 16.0;

    cr->set_source_rgba(1.0, 1.0, 0.85, 0.70);
    cr->move_to(14.0, hud_y);
    cr->show_text(Glib::ustring::compose(
        "match seed %1   turn %2",
        static_cast<int>(m_rack_seed),
        static_cast<int>(m_session->turns() + 1)));

    if (!m_verdict.empty()) {
        cr->set_source_rgba(0.85, 0.95, 0.85, 0.9);
        cr->move_to(14.0, hud_y + 16.0);
        cr->show_text(m_verdict);
    }
    cr->restore();
}

void TableView::draw_hud(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) const {
    (void)w;
    if (!m_show_details) return;   // developer readout, off unless asked for
    const std::vector<core::Ball> now =
        (m_shot_done || m_shot.keyframes.empty()) ? m_start : m_shot.state_at(m_t);

    cr->set_source_rgba(1, 1, 1, 0.85);
    cr->set_font_size(12.0);
    cr->move_to(14.0, h - 34.0);
    cr->show_text(!m_shot_name.empty()
                      ? m_shot_name
                      : "Ctrl + move to aim  --  slider sets the power  --  "
                        "Space or Shoot to strike");

    // THE PENDING STRIKE, always. The four numbers a match file stores, on
    // screen while they are still changeable -- so what the player is about to
    // do is legible before they do it, and the recorded strike afterwards is
    // the same four numbers in the same order.
    const cue::Aim& a = m_aim;
    cr->move_to(14.0, h - 50.0);
    cr->set_source_rgba(0.85, 0.95, 0.85, 0.9);
    cr->show_text(Glib::ustring::compose(
        "aim %1 deg    power %7%%  ->  speed %2 m/s%3    tip (vert %4, side %5)%6",
        Glib::ustring::format(std::fixed, std::setprecision(1),
                              a.pending.aim * 180.0 / M_PI),
        Glib::ustring::format(std::fixed, std::setprecision(2),
                              cue::speed_from_backswing(a.backswing)),
        a.would_fire() ? "" : "  [too soft to fire]",
        Glib::ustring::format(std::fixed, std::setprecision(2), a.pending.vert),
        Glib::ustring::format(std::fixed, std::setprecision(2), a.pending.side),
        a.pending.vert == core::Strike::natural_roll ? "  natural roll" : "",
        Glib::ustring::format(std::fixed, std::setprecision(0), a.power() * 100.0)));
    cr->set_source_rgba(1, 1, 1, 0.85);

    // The cue ball drives the readout; the count says how much of the table is
    // still in motion, which is the thing a single-ball HUD could not report.
    int moving = 0;
    for (const core::Ball& b : now)
        if (core::classify(b) != core::MotionState::Stationary) ++moving;

    const core::Ball& cue = now.empty() ? m_start.front() : now.front();

    cr->move_to(14.0, h - 16.0);
    cr->show_text(Glib::ustring::compose(
        "t = %1 s     cue = %2     |v| = %3 m/s     moving = %4/%5",
        Glib::ustring::format(std::fixed, std::setprecision(3), m_t),
        core::to_string(core::classify(cue)),
        Glib::ustring::format(std::fixed, std::setprecision(3), cue.v.norm()),
        moving, static_cast<int>(now.size())));
}

// ── The keyboard: aim and ball in hand ──────────────────────────────────────
void TableView::turn_aim(double degrees) {
    if (!table_at_rest() || m_placing || m_watching) return;
    // Screen y runs opposite to table y when the viewport flips it, so "turn
    // left on screen" is worked out in screen space: take a point one metre
    // down the line, turn it there, and let the aim read the angle back.
    const core::Ball cb = cue_ball();
    double cx, cy;
    m_vp.to_px(cb.r, cx, cy);
    const double a = m_aim.pending.aim;
    double ex, ey;
    m_vp.to_px(core::Vec3{cb.r.x + std::cos(a), cb.r.y + std::sin(a), cb.r.z}, ex, ey);
    const double screen_a = std::atan2(ey - cy, ex - cx) - degrees * M_PI / 180.0;
    const double len = std::hypot(ex - cx, ey - cy);
    const core::Vec3 target = m_vp.to_table(cx + len * std::cos(screen_a),
                                            cy + len * std::sin(screen_a));
    if (m_aim.point_at(cb.r, target)) {
        refresh_preview();
        m_aim_changed.emit();
        queue_draw();
    }
}

void TableView::nudge_cue(int dx, int dy, double step_m) {
    if (!m_session || m_watching) return;
    if (!m_placing && !m_placed) return;
    if (!m_session->position().ball_in_hand) return;
    const core::Vec3 from = m_placing ? m_place_at : m_placement;
    double px, py;
    m_vp.to_px(from, px, py);
    const double step_px = step_m * m_vp.scale;
    const core::Vec3 to = m_vp.to_table(px + dx * step_px, py + dy * step_px);
    if (m_placing) {
        // Still a ghost: move it and show whether it may land there.
        m_place_at  = to;
        m_place_why = game::check_placement(m_session->position(), m_place_at);
        queue_draw();
    } else {
        place_cue_at(to);
    }
}

// The key legend: bold, on a dark plate under the table at the right, two
// short lines so it fits the gap below the rail. The ball-in-hand line only
// appears while a ball is owed, in amber, because that is when it matters.
void TableView::draw_keys(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) const {
    if (!m_show_keys || m_watching) return;

    struct Pair { const char* keys; const char* what; };
    struct Line { std::vector<Pair> pairs; bool hot; };
    std::vector<Line> lines;
    const bool in_hand = m_session && (m_placing || m_placed)
                         && m_session->position().ball_in_hand;
    if (in_hand) {
        Line l{{{"CLICK or W A S D", "move the cue ball"}}, true};
        if (m_placing) l.pairs.push_back({"ENTER", "put it down"});
        lines.push_back(l);
    }
    lines.push_back({{{"CTRL + MOUSE", "aim"}, {"LEFT / RIGHT", "turn the aim"},
                      {"SHIFT", "fine"}, {"SPACE", "shoot"}}, false});

    cr->save();
    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL,
                         Cairo::ToyFontFace::Weight::BOLD);
    cr->set_font_size(13.0);

    const double pad = 8.0, inner = 6.0, sep = 18.0, lh = 19.0;
    Cairo::TextExtents te;
    auto width_of = [&](const Line& l) {
        double tw = 0.0;
        for (std::size_t i = 0; i < l.pairs.size(); ++i) {
            cr->get_text_extents(l.pairs[i].keys, te); tw += te.x_advance + inner;
            cr->get_text_extents(l.pairs[i].what, te); tw += te.x_advance;
            if (i + 1 < l.pairs.size()) tw += sep;
        }
        return tw;
    };
    double text_w = 0.0;
    for (const Line& l : lines) text_w = std::max(text_w, width_of(l));

    const double bw = pad + text_w + pad;
    const double bh = pad + lh * lines.size() - 5.0 + pad;
    const double x0 = w - bw - 12.0;

    // Below the rail when there is room, so it never sits on a pocket.
    double ta, tb, tc, td;
    m_vp.to_px(Vec3{0,  table::half_width, 0}, ta, tb);
    m_vp.to_px(Vec3{0, -table::half_width, 0}, tc, td);
    const double rail_bottom = std::max(tb, td) + 2.0 * phys::ball_radius * m_vp.scale;
    const double y0 = std::min(rail_bottom + 18.0, h - bh - 4.0);  // clear of the side pockets

    const double r = 7.0;
    cr->begin_new_sub_path();
    cr->arc(x0 + bw - r, y0 + r,      r, -M_PI / 2, 0);
    cr->arc(x0 + bw - r, y0 + bh - r, r, 0, M_PI / 2);
    cr->arc(x0 + r,      y0 + bh - r, r, M_PI / 2, M_PI);
    cr->arc(x0 + r,      y0 + r,      r, M_PI, 3 * M_PI / 2);
    cr->close_path();
    cr->set_source_rgba(0.08, 0.10, 0.09, 0.88);
    cr->fill();

    double y = y0 + pad + 12.0;
    for (const Line& l : lines) {
        double x = x0 + bw - pad - width_of(l);   // right-aligned
        for (std::size_t i = 0; i < l.pairs.size(); ++i) {
            if (l.hot) cr->set_source_rgb(1.0, 0.80, 0.25);
            else       cr->set_source_rgb(1.0, 1.0, 1.0);
            cr->move_to(x, y);
            cr->show_text(l.pairs[i].keys);
            cr->get_text_extents(l.pairs[i].keys, te); x += te.x_advance + inner;
            if (l.hot) cr->set_source_rgba(1.0, 0.88, 0.60, 0.90);
            else       cr->set_source_rgba(0.80, 0.86, 0.83, 0.90);
            cr->move_to(x, y);
            cr->show_text(l.pairs[i].what);
            cr->get_text_extents(l.pairs[i].what, te); x += te.x_advance + sep;
        }
        y += lh;
    }
    cr->restore();
}

}  // namespace slate
