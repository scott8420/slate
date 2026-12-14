#pragma once
#include "core/Ball.hpp"
#include "core/Units.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Strike -- WHAT A PLAYER DOES. The one moment where a person meets the
// table, as a value.
//
// Until s8 every shot in Slate was a hand-staged `Vec3` pair sitting in
// `TableView::shoot()`: a velocity and a spin, typed in and tuned until the
// picture looked right. That made the single most important input to the whole
// system the one input that was neither a value, nor checkable, nor
// reproducible, nor expressible by anything but a recompile. Three things were
// blocked behind it and all three fall out the moment it becomes a value:
//
//   * A HUMAN AIMING, which is the game.
//   * AN AI PLAYER, calling the headless core with no screen attached -- the
//     design goal the README has claimed since s1 with nothing exercising it.
//   * THE GAME FILE. A whole match is a rack seed plus an ordered list of
//     (Strike, Call). ShotResults are not stored, they are RECOMPUTED, because
//     the solver is deterministic and reads no clock.
//
// ── THE MODEL ────────────────────────────────────────────────────────────────
//
// An impulse `J` along the cue's direction `d`, applied at the point `c` where
// the tip meets the ball:
//
//     v = (J/m) d                w = (c x J) / I
//
// Write `c` in the strike's own frame -- `d` forward, `s = z x d` to the
// LEFT, `z` up:
//
//     c = side*R*s + vert*R*z - sqrt(R^2 - (side*R)^2 - (vert*R)^2) * d
//
// The inward term is along `d`, so it contributes nothing to `c x J` and drops
// out of the spin entirely. What survives is
//
//     w = (5 * speed / 2R) * (vert * s  -  side * z)
//
// because I = (2/5) m R^2 and J = m * speed. Two consequences worth naming:
//
//   * `w . d == 0` ALWAYS. A cue held level cannot impart spin about the
//     direction of travel; that is what an elevated cue does, and elevation is
//     the same hole as MotionState::Airborne (see Ball.hpp). Asserted, not
//     assumed.
//   * The offsets are the ONLY thing that sets spin, and they set it in
//     proportion to speed. Hitting the same spot harder gives proportionally
//     more of the same spin, which is why `vert` and `side` are the player's
//     controls and `w` is not.
//
// ── WHY `speed` IS THE BALL'S, NOT THE CUE'S ─────────────────────────────────
//
// `speed` is the cue ball's resulting speed. It is NOT the speed of the cue,
// and this is a deliberate parameterisation rather than a simplification
// nobody noticed. Going from cue speed to ball speed needs the cue's mass, the
// tip's mass and the efficiency of the hit, none of which are in this project
// and none of which a rules module or an AI would want to reason about. An AI
// says "send the ball down there at two metres a second"; a player pulls back
// until the ball goes about that fast. Both speak the ball's speed.
//
// The cue's own properties are a SEPARATE model, and SQUIRT lives in it: a real
// cue with side offset deflects the ball off the aim line by a degree or three,
// because the cue's end mass has to be pushed aside. Squirt is a property of
// the CUE, not of the ball, so a `Strike` cannot express it and this model does
// not contain it. Named here as a decision rather than left as a silence
// (docs/physics-notes.md, "Scope -- stated as decisions, not omissions").
//
// ── OFFSETS ARE IN FRACTIONS OF R, AND THAT IS THE POINT ─────────────────────
//
// `vert` and `side` are dimensionless, in units of the ball radius. Every
// interesting bound is then a pure number that no constant in the project can
// move:
//
//     vert =  0.4    natural roll, exactly 2/5 -- see below
//     |c|  =  0.5    the miscue limit (CALIBRATION)
//     |c|  =  1.0    the equator; beyond it the tip is not on the ball at all
//
// This is the same reasoning that keeps `cushion_eps` in units of R.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// ── The strike ───────────────────────────────────────────────────────────────
// Four numbers. A whole match is a rack seed and a list of these.
struct Strike {
    // Direction of travel in the table plane, radians, measured the way atan2
    // measures: 0 is +x (toward the foot rail), +pi/2 is +y.
    //
    // An ANGLE and not a direction vector, for two reasons. A vector can be
    // zero or unnormalised and an angle cannot, so the invalid strike is
    // inexpressible rather than merely rejected. And "perturb the aim by a
    // degree" -- the counterfactual replay the handoff wants -- is addition.
    double aim = 0.0;

    // The cue ball's resulting speed, m/s. See the note above: the BALL's.
    double speed = 0.0;

    // Where the tip meets the ball, in fractions of the ball radius, in the
    // plane facing the player:
    //
    //   vert  + is ABOVE centre (follow), - is BELOW (draw)
    //   side  + is LEFT of centre (left english), - is RIGHT
    //
    // Dead centre is {0, 0}. Natural roll is vert = 0.4. A tip is roughly
    // 0.25 R across, so "a tip of left" is side = -0.25 in a player's mouth.
    double vert = 0.0;
    double side = 0.0;

    // How far off centre the tip lands, in radii. The one derived quantity,
    // and the one every bound below is stated in.
    double offset() const;

    // Is the tip actually ON the ball? |offset| > 1 is not a hard shot, it is
    // a geometric impossibility -- the tip is past the equator, contacting
    // nothing. strike_ball() asserts this rather than returning a plausible
    // wrong answer.
    bool on_ball() const { return offset() <= 1.0; }

    // Would this hit slip? Beyond about half a radius the tip cannot hold the
    // ball and the shot goes wild -- the MISCUE. Unlike on_ball() this is a
    // CALIBRATION number and not a truth about geometry, so it is a predicate
    // a caller checks rather than an assert: a miscue is a real outcome on a
    // real table and a model that made it inexpressible could never grow one.
    bool miscues() const { return offset() > miscue_limit; }

    // Half a ball radius. The classic result, and the number every reference
    // states: past it the friction the chalk provides cannot supply the
    // tangential force the offset demands. CALIBRATION TARGET, in the same
    // sense as e_cushion -- sources put it between 0.5 R and 0.6 R.
    static constexpr double miscue_limit = 0.5;

    // The tip offset that leaves the ball rolling at the instant of the strike
    // -- no slide phase at all. EXACTLY 2/5, independent of mass, radius,
    // friction, speed and every other constant in the project, for the same
    // reason the stun ratio is exactly 5/7 and the tangent rule is exactly 90
    // degrees. Rolling needs w_y = speed/R; the model gives
    // w_y = (5 speed / 2R) * vert; so vert = 2/5. The selftest asserts the
    // number rather than computing it.
    static constexpr double natural_roll = 0.4;
};

// ── The strike, applied ──────────────────────────────────────────────────────
// Takes the cue ball AT REST and returns it in motion. Position and id are the
// ball's; the Strike carries no coordinate, because where the cue ball sits is
// the game layer's business (ball in hand, behind the head string) and not the
// striker's.
//
// Asserts if the tip is not on the ball. Does NOT assert on a miscue -- see
// Strike::miscues().
Ball strike_ball(Ball cue, const Strike& s);

// ── The strike, recovered ────────────────────────────────────────────────────
// The inverse: which strike leaves a ball in this state? Round-trip fidelity is
// non-negotiable (CANON), and a forward map without its inverse is half a pump
// -- the same argument Viewport makes for shipping to_table() alongside
// to_px() before anything needed it.
//
// It is also how the hand-staged demos were AUDITED. Three of the six shots
// this project had been drawing since s1 turn out to be strikes no cue can
// make; that was not visible until there was a vocabulary to say it in, and
// nothing could have caught it, because no check owned the question.
//
// Returns false if the state is not reachable from a level cue strike at all:
// a ball at rest, or one carrying spin about its own direction of travel.
bool strike_of(const Ball& b, Strike& out);

}  // namespace slate::core
