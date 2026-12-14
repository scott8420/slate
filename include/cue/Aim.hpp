#pragma once
#include "core/Ball.hpp"
#include "core/Shot.hpp"
#include "core/Strike.hpp"
#include "core/Units.hpp"

namespace slate::core { struct Table; }

// ─────────────────────────────────────────────────────────────────────────────
// cue/Aim -- HOW A HUMAN PRODUCES A STRIKE.
//
// s8 made the strike a value and left the gap it named plainly: nothing
// produces one from a person. This file is the other half. It is the arithmetic
// between a pointer and a `core::Strike`, and it has no toolkit on its link
// line, for the same reason `slate_core` does not:
//
//   * IT IS TESTABLE WITHOUT A SCREEN. Every mapping below is asserted in the
//     selftest -- the signs of the tip offsets, the clamp at the miscue limit,
//     the speed curve's ends and its monotonicity. Before s9 the closest thing
//     to this code was six hand-tuned `Vec3` pairs inside a draw handler, and
//     three of the six turned out not to be shots at all.
//   * IT MAKES THE AI PLAYER THE SAME KIND OF CITIZEN AS THE HUMAN. A player
//     is a function from a table to a `Strike`. The mouse is one such function;
//     an AI is another; a match file is a third, replaying strikes that were
//     produced by either. None of them is privileged, and none of them needs a
//     display.
//
// ── WHAT A GESTURE IS ────────────────────────────────────────────────────────
//
// Three independent controls, and they are independent ON PURPOSE, because
// that is what a cue is:
//
//   AIM     where the pointer is, relative to the cue ball. A DIRECTION and
//           nothing else -- how far away the pointer is says nothing.
//   SPEED   how far the cue is drawn back, along the aim line. A DISTANCE and
//           nothing else -- which way the pointer moved says nothing, because
//           a real backswing is along the stroke.
//   TIP     where on the ball's face the tip lands, set on a separate widget,
//           because it is the one control that is not about the table.
//
// Splitting them this way means each is a pure function of one quantity, which
// is why each is one assertion rather than a scenario.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::cue {

// ── Calibration ──────────────────────────────────────────────────────────────
// Both of these are FEEL, not physics, and are named as such (HANDOFF: open
// decisions carried forward, in the same list as e_cushion and the miscue
// limit). The difference is that these two bound what a PLAYER can ask for,
// and nothing in the physics moves if they change.

// The cue ball's speed at a full backswing, m/s. The break demo is struck at
// 7.0, so a full-blooded stroke has to be able to exceed it; a professional
// break puts the cue ball at roughly 11 m/s and a good amateur one at 8.
inline constexpr double max_speed = 9.0;

// How far back the cue is drawn for that, in TABLE-metres. Measured on the
// cloth rather than in pixels so that the same gesture means the same shot in
// a small window and a large one -- pulling back "a ball's width" is a shot,
// not a number of pixels.
inline constexpr double full_backswing = 0.35;

// Below this a release is a CLICK, not a shot. Without it, every stray press
// on the table fires a strike at some tiny speed and the table creeps.
inline constexpr double min_backswing = 0.02;

// A pointer this close to the cue ball's centre has no meaningful direction
// from it, so it does not move the aim. One ball radius: inside the ball
// itself.
inline constexpr double aim_dead_zone = core::phys::ball_radius;

// ── The speed curve ──────────────────────────────────────────────────────────
// speed = max_speed * f^2, where f is the backswing as a fraction of full,
// clamped to [0, 1].
//
// SQUARED rather than linear, and this is the one number in the file chosen by
// feel rather than derived. Nearly all of pool lives in the bottom third of the
// stroke -- a positional shot, a safety, a delicate cut -- and a linear map
// spends most of the travel on speeds that only a break uses. Under the square
// law half a backswing is a QUARTER of the speed, so the fine control is where
// the shots are. The selftest asserts the ends, the clamp, the monotonicity and
// that specific quarter, because "it feels right" is not a property a suite can
// hold on to but those four are.
double speed_from_backswing(double metres);

// The inverse, because a forward map without its inverse is half a pump
// (CANON: round-trip fidelity). It has a real caller too: to draw the cue
// pulled back for a strike that came from somewhere else -- a replayed match,
// or an AI -- the view needs the backswing that would have produced it.
double backswing_for_speed(double speed);

// ── The aim ──────────────────────────────────────────────────────────────────
// The angle from the cue ball to the pointer, in the same convention
// `Strike::aim` uses: atan2, 0 is +x, +pi/2 is +y.
//
// Returns false and leaves `out` ALONE if the pointer is inside the dead zone.
// Not an error and not a zero: a pointer resting on the cue ball is a player
// who has not said which way yet, and the honest answer is to keep the aim
// they last set. Returning 0.0 would silently re-aim the shot down the table
// every time the pointer crossed the ball.
bool aim_at(const core::Vec3& cue_ball, const core::Vec3& pointer, double& out);

// ── The tip ──────────────────────────────────────────────────────────────────
// Face coordinates are the CONTROL's own surface as the player sees it, in
// fractions of its drawn radius, screen-style: `fx` right, `fy` DOWN. That is
// the widget's frame, unrotated and unflipped, so the widget hands over what
// it measured and every convention is resolved here, once, where the suite can
// reach them.
//
//     vert = -fy_hat * offset    up on screen is above centre, which is follow
//     side = -fx_hat * offset    left on screen is left english
//
// ── s20: THE RIM IS THE MISCUE LIMIT, AND THE CURVE IS SQUARED ───────────────
//
// Until s20 the face radius mapped to offset 1.0 -- the ball's EQUATOR -- and
// everything past 0.5 was clamped. Two consequences, both reported from play:
// the outer HALF of the control was dead travel, and the entire legal range of
// english lived inside a 28-pixel disk at a published radius of 56.
//
// The rim is now the miscue limit itself, so the whole control is live:
//
//     offset = miscue_limit * f^2,   f = |(fx, fy)| clamped to [0, 1]
//
// SQUARED, for exactly the reason `speed_from_backswing` is squared, and it is
// the same sentence with a different noun: nearly every shot in pool uses a
// LITTLE english and a few use all of it, so a linear map spends most of the
// travel on amounts nobody plays. Under the square law half the face is a
// QUARTER of the english, which puts the fine control where the shots are.
//
// WHAT THIS DOES NOT DO, stated because it is what a reader will assume it
// does: it does not make more english available. The clamp already let a
// player reach the limit by dragging past it. What was missing was the ability
// to ASK for a specific small amount and land on it.
//
// Still clamped, keeping the direction, for the same reason as before: the
// player can ask for a tip anywhere and gets the nearest place a cue could
// actually hold. `Strike::miscues()` stays expressible in the core because a
// miscue is a real thing a later session may model; what is inexpressible is a
// HEAD that quietly produces one and draws the result as though it were clean.
void tip_from_face(double fx, double fy, core::Strike& s);

// The inverse, because a forward map without its inverse is half a pump
// (CANON: round-trip fidelity) -- the same argument `backswing_for_speed`
// makes, and it has the same kind of caller: the widget draws the tip where
// the player put it, and after s20 that position is no longer the offset
// itself. A strike arriving from anywhere else -- a replay, the AI, a demo
// button -- is drawn through this and lands where a hand would have had to
// press to produce it.
void face_from_tip(const core::Strike& s, double& fx, double& fy);

// ── The stroke ───────────────────────────────────────────────────────────────
//
// ── s13: THE STROKE IS NO LONGER A GESTURE ───────────────────────────────────
//
// Until s13 the backswing was a DRAG: press on the table, pull back, release to
// fire. Every piece of it worked and the suite asserted it, and Scott could not
// feel a shot being set up. That disagreement is the signal, not a tie to break
// (RULES: convergent evidence), and what it was pointing at is that a drag is
// the wrong input model for this — the pointer was carrying the aim AND the
// power AND the trigger, so none of the three had a moment of its own.
//
// So the three controls keep the independence Aim has always claimed for them,
// and each gets its own surface:
//
//   AIM     Ctrl + pointer. A DIRECTION, and only while the player asks for it.
//   POWER   a slider. A persistent SETTING, not a gesture — it survives the
//           shot, the way a player's idea of "firm" survives one stroke.
//   TIP     the ball-face widget, unchanged.
//   FIRE    an ACTION, on a button and on Space.
//
// What that deletes is the whole `Stroke` state machine — `Idle`/`DrawingBack`,
// `begin_stroke`, `draw_back`, `release`. Power now has ONE writer
// (`set_power`) rather than a drag that could set it and a slider that could
// set it, because two writers of one number are two answers waiting to diverge
// (CANON: pumps need to be the only path).
//
// The squared curve survives the move: `set_power` goes through
// `speed_from_backswing`, so the calibration s9 chose by feel is still the
// calibration, and `backswing_for_speed` still has its caller — the view draws
// the cue pulled back by exactly the distance the pending speed implies.

struct Aim {
    // The strike the player currently has set up, INCLUDING its speed. There is
    // no longer a mid-gesture state in which `speed` means something different
    // from what a fire would use: what is in here is what gets played.
    core::Strike pending;

    // The backswing the current power implies, in table-metres. Kept as the
    // stored quantity rather than the fraction because it is what the cue is
    // DRAWN pulled back by, and because `min_backswing` is expressed in metres
    // — one unit, one floor, no second conversion for the picture.
    double backswing = 0.0;

    // Aiming. Returns true if the aim actually moved. The caller decides WHEN a
    // pointer is allowed to aim (the view gates it on Ctrl); this decides
    // whether the pointer said anything meaningful when it was.
    bool point_at(const core::Vec3& cue_ball, const core::Vec3& pointer);

    // ── Power ───────────────────────────────────────────────────────────────
    // `f` is the slider's fraction of a full backswing, clamped to [0,1]. The
    // ONE way a speed enters `pending`.
    void set_power(double f);

    // The inverse, so a slider built fresh — or rebuilt after a replay — can
    // show the power that is actually set rather than its own default.
    double power() const { return backswing / full_backswing; }

    // ── THERE IS NO cancel() ────────────────────────────────────────────────
    // There was, and it zeroed the backswing and the speed. That was right when
    // the backswing was a GESTURE: a stroke abandoned mid-pull should leave no
    // half-cocked shot behind. It is wrong now, and the smoke is what said so.
    //
    // Power is a SETTING owned by a slider that stays on screen. A view that
    // zeroed it on reset left the widget reading 50% and this struct reading
    // 0%, so the next Shoot refused with "the power is below the floor" while
    // the control in front of the player said half — the same disagreement as
    // the startup one, from the opposite direction, and the same class of bug
    // as a drawn pocket that is not the pocket that captures.
    //
    // Each of the three controls has exactly ONE writer, and none of them is
    // this view: aim is the pointer's under Ctrl, power is the slider's, tip is
    // the ball-face widget's. Nothing else may quietly move them.

    // ── Fire ────────────────────────────────────────────────────────────────
    // Returns true and fills `out` if there is a shot to take; false if the
    // power is below the floor, in which case NOTHING is changed — the power
    // survives a refused fire, because a slider the app silently zeroes is a
    // control that lies about its own position.
    bool take(core::Strike& out) const;

    // Is there a shot in the current power? The readout asks this too.
    bool would_fire() const { return backswing >= min_backswing; }
};

// ── The shot, and the picture of it, from ONE call ───────────────────────────
// `Extent` is the ONLY difference between what the player is shown while aiming
// and what happens when they let go. Not a similar calculation, not a cheaper
// approximation of it: the same function, told where to stop.
//
// This is the structural answer to the thing that makes aim assists lie. A
// preview drawn by a straightedge is a second model of the table; when it
// disagrees with the solver the player is aiming at a fiction, and every
// disagreement looks like a physics bug. Here a disagreement is not possible
// to write.
enum class Extent {
    ToRest,           // the shot
    ToFirstContact,   // the picture of it, up to and including the first rail
    ToFirstBall,      // s20: the same picture, with the rails drawn through
};

// How many COMPLETED REBOUNDS the aim preview draws before it gives up. FEEL,
// in the same class as max_speed and full_backswing: it bounds what a PLAYER
// is shown and nothing in the physics moves if it changes. Two is enough to
// teach a rebound -- which is what it was asked for -- and few enough that the
// line still reads as one shot rather than a scribble across the cloth.
//
// REBOUNDS, not rail contacts, and the distinction is the same one
// `simulate_to_first_contact` already makes. That preview stops AT the first
// rail, so it draws ONE contact and ZERO rebounds -- the ball never comes off.
// This one stops AT the (n+1)-th rail, having drawn n complete ones. The
// terminal contact is where the picture ends, not something it shows.
inline constexpr int preview_rebounds = 2;

core::Shot play(std::vector<core::Ball> balls, int cue_id,
                const core::Strike& s, const core::Table& table, Extent e);

}  // namespace slate::cue
