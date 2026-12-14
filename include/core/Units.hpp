#pragma once
#include <cmath>

// ─────────────────────────────────────────────────────────────────────────────
// core/Units -- the physics ledger's vocabulary: the vector type, the physical
// constants, and the table geometry. GTK-free by construction.
//
// ONE SPACE, ONE FACTOR (CANON: "Three spaces, one factor, one truth", applied
// to a game instead of a vector editor). Slate has TWO spaces and one factor
// between them:
//
//     table-metres   ←factor→   widget-px
//     (the ledger)             (what Cairo draws)
//
// * table-metres is SI, origin at the centre of the playing surface, +x toward
//   the foot rail, +y toward the left rail (looking from the head), +z up out
//   of the cloth. Every number in core/ is in this space. It is the truth.
// * widget-px lives entirely in the UI layer (see Viewport in TableView.hpp),
//   is recomputed on every resize, and NEVER appears below this seam.
//
// The factor changes every time the window resizes, so the moment a px value
// leaks into core/ the bug is invisible at one window size and wrong at every
// other. There is nowhere in this header for it to hide: no widget type is
// reachable, and the build graph (CMakeLists: slate_core links no gtkmm) makes
// a stray UI include a compile error rather than a code review catch.
//
// 3D BY CONSTRUCTION, PLANAR BY SOLVER. Position, velocity and spin are all
// Vec3 from day one even though s1's solver is strictly planar. Making them
// 2D would bake the plane into every geometric routine and turn the airborne
// state into a rewrite; carrying the third component costs one double per
// quantity. The planarity lives in ONE place (core/Motion.cpp), not a hundred.
// See docs/physics-notes.md.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// ── The vector type ──────────────────────────────────────────────────────────
// Deliberately plain: three doubles and the operators the equations of motion
// actually use. Not a linear-algebra library; widen on demand, not for
// symmetry (CANON).
struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;

    constexpr Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3  operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3  operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3  operator*(double s)      const { return {x * s, y * s, z * s}; }
    constexpr Vec3  operator/(double s)      const { return {x / s, y / s, z / s}; }
    constexpr Vec3  operator-()              const { return {-x, -y, -z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }

    double norm()  const { return std::sqrt(x * x + y * y + z * z); }
    double norm2() const { return x * x + y * y + z * z; }
};

constexpr Vec3 operator*(double s, const Vec3& v) { return v * s; }

constexpr double dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

constexpr Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}

// Unit vector. Returns the zero vector for a zero-length input rather than
// producing NaN -- callers guard on magnitude before it matters, and a NaN
// silently poisoning a trajectory is far worse to diagnose than a zero.
inline Vec3 unit(const Vec3& v) {
    const double n = v.norm();
    return (n > 0.0) ? v / n : Vec3{};
}

// The table normal. Named because it appears in every contact-point formula
// and `Z_HAT` reads better in the equations than a literal {0,0,1}.
inline constexpr Vec3 Z_HAT{0.0, 0.0, 1.0};

// ── Physical constants ───────────────────────────────────────────────────────
// SI throughout. The friction coefficients are LITERATURE VALUES, NOT MEASURED
// ONES -- they are the single biggest source of "feels wrong" once the solver
// is correct, and they are the thing to calibrate against video of a real
// table before trusting the game's shot-making. Flagged here rather than
// buried so a future session knows which numbers are load-bearing guesses.
namespace phys {

inline constexpr double g = 9.8;              // m/s^2

// Ball: WPA spec is 2.25 in diameter, 5.5-6 oz.
inline constexpr double ball_radius = 0.028575;   // m  (2.25 in / 2)
inline constexpr double ball_mass   = 0.170;      // kg (6 oz)

// Solid sphere: I = (2/5) m R^2. Appears only via the 5/(2R) factor in the
// angular acceleration, but named so the derivation in docs is followable.
inline constexpr double ball_inertia =
    0.4 * ball_mass * ball_radius * ball_radius;

// Friction coefficients (ball on cloth). CALIBRATION TARGETS -- see above.
inline constexpr double mu_slide = 0.2;    // sliding, ball-cloth
inline constexpr double mu_roll  = 0.01;   // rolling resistance
inline constexpr double mu_spin  = 0.044;  // spin about the vertical axis
                                           // (UNUSED in s1 -- see Motion.hpp)

// Ball-on-ball restitution. Phenolic resin on phenolic resin is very nearly
// elastic; the literature range is roughly 0.92-0.96 and it is mildly speed-
// dependent, which this constant does not model. CALIBRATION TARGET like the
// friction coefficients above, and load-bearing in a way they are not: it sets
// how much speed survives a carom, so it is the number a player feels on every
// positional shot.
//
// Note that NOTHING analytic depends on it. The 90-degree tangent rule is an
// e == 1 result, and the selftest asserts it by passing e explicitly rather
// than by trusting this value -- the same discipline as the 5/7 stun result,
// which holds independent of every constant in the project.
inline constexpr double e_ball_ball = 0.95;

// ── Ball-on-ball FRICTION: the coefficient that produces THROW (s18) ─────────
//
// Friction at the contact patch drags the object ball off the line of centres.
// One to three degrees on a real table -- enough that good players compensate,
// and much less than most video games draw. Every session from s2 to s17 left
// this at zero and SAID SO, in Collision.hpp and in physics-notes, as a
// decision rather than an omission; this is that decision reversed, and the
// reason it stood for fifteen sessions was that a guessed throw model shipped
// early is unexercised code that looks authoritative.
//
// CALIBRATION TARGET, in the same class as e_cushion and the cloth
// coefficients. Marlow measures roughly 0.06 for clean phenolic balls, and it
// is the value here. The bound it sets is the one number a player would
// recognise: the maximum throw a contact can produce is
//
//     atan(mu_ball_ball) = 3.43 degrees
//
// reached whenever the slip at the contact is large enough for Coulomb to bind
// rather than for the friction impulse to arrest the slip outright.
//
// WHAT IS KNOWN AND NOT MODELLED. Real ball-ball friction falls steeply with
// contact slip speed -- Alciatore fits
//
//     mu = 0.01 + 0.108 exp(-1.088 |u_t|)
//
// so a slow shot throws two or three times as much as a hard one. A constant
// is the same simplification e_ball_ball already makes one paragraph above
// ("mildly speed-dependent in reality, which this constant does not model"),
// and it is named here rather than left as a silence. Note that throw in Slate
// is still SPEED-DEPENDENT without it, and strongly: which motion state the
// cue ball is in when it arrives changes the slip, and a rolling cue ball
// throws visibly less than a stunned one. That is the dominant real effect,
// and it falls out of the geometry rather than out of a fitted curve.
inline constexpr double mu_ball_ball = 0.06;

// ── Ball-cushion (Han 2005) ──────────────────────────────────────────────────
// The cushion NOSE HEIGHT, expressed as epsilon: the height of the contact
// point above the ball CENTRE, so the ball touches the rail at R + epsilon
// above the bed. It is the single most consequential cushion parameter,
// because it sets theta -- the angle of the impulse the rail imparts -- via
// theta = arcsin(epsilon / R). The higher the nose, the more the rail
// redirects the ball INTO the slate (and the more y-torque it applies).
//
// A CONFLICT resolved before this milestone was spent (HANDOFF loose end 4,
// s3's "check the elevation before fixing" applied to a literal elevation):
//
//   * the WPA table spec puts the nose at 62.5-64.5% of ball DIAMETER, i.e.
//     epsilon ~ 0.25R to 0.29R, giving theta ~ 14.5 to 16.9 degrees;
//   * Kiefl reports epsilon is "typically 0.1R to 0.2R" IN PRACTICE, giving
//     theta ~ 5.7 to 11.5 degrees.
//
// A factor of ~2.5 in epsilon, and theta is NOT a small-angle quantity here,
// so the choice changes the rebound materially rather than negligibly. The
// value below is mid-Kiefl: it is what produces good rebounds in play (the
// WPA-geometric number over-redirects into the slate) and it matches the
// regime pooltool runs in, which keeps the shot-for-shot oracle idea usable.
// A CALIBRATION TARGET like the friction coefficients: the number to check
// against video of a real rail before trusting cushion feel.
inline constexpr double cushion_eps  = 0.15;   // * R (mid-Kiefl); theta ~ 8.6 deg

// theta is DERIVED from epsilon, never stored alongside it. epsilon is the one
// number a calibration would change; theta = arcsin(epsilon) follows, and
// making it a function rather than a second constant means the two cannot drift
// apart (CANON: "one factor, one truth"). Not constexpr only because <cmath>'s
// asin is not; it is a compile-unit-local pure function of one constant, so the
// optimiser folds it to the same literal everywhere regardless.
inline double cushion_theta() { return std::asin(cushion_eps); }   // radians

// Ball-cushion restitution and friction. Han's eqn 26 gives a speed-dependent
// e; Kiefl found it unrealistic in practice and uses a constant e = 0.86, as
// does the tailuge implementation. CALIBRATION TARGETS, and load-bearing:
// together they set how much pace and angle survive a rail, which a player
// feels on every bank and every position shot off the cushion.
inline constexpr double e_cushion   = 0.86;    // rail restitution (Kiefl)

// ── s22: 0.14 -> 0.45, AND IT IS A FEEL CALIBRATION, NOT A CORRECTION ────────
//
// Reported from play: "english affects the shot about a tenth of what it
// should." Measured at a 45-degree approach with the cue ball rolling and the
// tip at the miscue limit, the rebound deflection against no english:
//
//     mu      left      right
//     0.14   -8.64      1.63     <- as shipped from s5 to s21
//     0.20  -12.65      2.67
//     0.25  -15.56      3.73
//     0.30  -15.72      7.88     <- the left side saturates here
//     0.35  -15.72     12.54
//     0.45  -15.72     22.78     <- HERE
//     0.55  -15.72     26.52     <- the right side saturates here
//     0.70  -15.72     26.52     <- nothing left to buy
//
// THE COMPLAINT IS THE ASYMMETRY and the mechanism is exact rather than tuned.
// The friction impulse is `min(mu*Jn, s/kt)` and while it is COULOMB-CAPPED
// only the DIRECTION of the contact slip reaches the answer, never its
// magnitude -- so english pushing the slip the way it already points changes
// nothing at all, which is why one side of the ball felt dead. The cure is to
// push the contact into the SLIP-ARRESTED regime on BOTH sides, where the
// impulse scales with the slip again. That is what the table above is a map
// of, and 0.45 is where both sides are strong and neither has stopped
// responding.
//
// s20 MEASURED THIS AND RECORDED THE SIDES TRANSPOSED. Its table reads -1.63
// and +8.64 -- the same two magnitudes with left and right swapped -- which
// put the weak side at 1.63 degrees and made the defect look ten times worse
// than it is. The saturation points it published survive; the attribution did
// not. Re-measured in s22 with `tools/english_sweep`, which ships beside this
// so the next session re-runs it rather than trusting the table.
//
// WHAT THIS DOES NOT FIX, stated because it is the next thing anyone will
// feel: the deflection is EXACTLY SPEED-INVARIANT -- identical to three
// decimals at 1, 3 and 6 m/s -- because the spin scales with the speed and the
// two cancel. Real english bites differently on a soft roll than on a firm
// one. Alciatore's speed-dependent friction fit is named for the ball-ball
// case above and is not taken here either. That is a separate milestone and it
// is the one that makes english feel like a cue rather than a multiplier.
//
// WHAT 0.30 COSTS, measured across the full suite and not glossed. The
// deflection the player feels is what the table above buys -- the weak side
// goes from 1.63 to 7.88 degrees, nearly five times, which is the answer to
// "about a tenth of what it should be". Against that:
//
//     mu     suite            the break (40 games)      worst depth
//     0.14   577 / 0          40 planned, 0 fouls, 7 down   3.251 mm
//     0.20   575 / 2          40 planned, 0 fouls, 4 down
//     0.25   574 / 3          39 planned, 1 foul,  3 down   4.984 mm
//     0.30   574 / 3          39 planned, 1 foul,  1 down   1.798 mm
//     0.45   573 / 4          escapes return                1.798 mm
//
// THE BREAK IS THE REAL COST and it is a genuine degradation, not a brittle
// check: the planner was tuned against a 0.14 rail and on one seed in forty it
// now fails to find a break at all and falls through to a safety. Retuning it
// is its own milestone. The suite ships RED on that, deliberately and named,
// rather than the check being softened to fit -- a check that goes red for a
// real reason has done its job (RULES: what was the assertion measuring).
//
// Two things that are NOT costs, both checked rather than assumed. The rail
// NEVER ADDS ENERGY at any mu up to 0.55 -- 450 approach angles and speeds,
// zero gains -- so the grippier rail is not pumping the table. And the "no
// ball leaves the table" failures at 0.20 and 0.45 are two balls resting in a
// SIDE POCKET MOUTH at v = 0, 17 mm past the nose line and not pocketed; the
// check conflates "off the table" with "parked in the jaws". Non-monotone
// across mu, which is s16's rule again: a 144-shot sweep passing is not proof.
//
// Han and Kiefl both publish 0.14 and this is knowingly three times above
// them. It is a CALIBRATION TARGET, and physics-notes.md has always said these
// are "the numbers to check against video of a real rail before trusting
// cushion feel" -- Scott's report from play IS that check, and it is the
// channel this project weights most. The number is defended by the table, not
// by the source.
//
// It was blocked until s22. A grippier rail leaves more slow balls resting
// against each other, which is exactly the traffic that reaches deep contact
// resolutions, and the abort on kInheritedContactDepth fired at 0.18 and 0.22
// while passing at 0.20 -- a non-monotone column, which is s16's rule arriving
// at a constant: a high-water mark over a whole suite is the noisiest number
// available and the least entitled to carry a decision. s22 retired that abort
// (the bound and its printed gauge remain) after establishing that the depth
// is a sustained-contact artefact no detector change reaches. See
// kInheritedContactDepth in core/Collision.hpp.
inline constexpr double mu_cushion  = 0.30;    // ball-cushion friction (s22 feel)

}  // namespace phys

// ── Table geometry ───────────────────────────────────────────────────────────
// A 9-foot WPA table: 100 in x 50 in of playing surface, measured cushion
// nose to cushion nose. Origin at the centre of that rectangle.
namespace table {

inline constexpr double length = 2.54;   // m (100 in), along x
inline constexpr double width  = 1.27;   // m ( 50 in), along y

inline constexpr double half_length = length * 0.5;
inline constexpr double half_width  = width  * 0.5;

// The foot spot: where the apex ball of the rack sits. One quarter of the
// table's length in from the foot rail, on the long centreline.
inline constexpr double foot_spot_x =  half_length - length * 0.25;
inline constexpr double head_spot_x = -half_length + length * 0.25;

// The head string: the cue ball is placed behind this line for a break.
inline constexpr double head_string_x = head_spot_x;

// ── Pocket mouths ────────────────────────────────────────────────────────────
// The WPA measures a pocket opening BETWEEN OPPOSING CUSHION NOSES, at the
// point where the nose changes direction into the pocket -- "from pointed lip
// to pointed lip". That is the MOUTH, and it is the only pocket dimension the
// m3 geometry needs, because the boundary Slate models is the nose line and
// the mouth is the gap in it (see core/Table.hpp).
//
//   Corner: 4.5 to 4.625 in    Side: 5 to 5.125 in
//
// Both taken at the WPA MINIMUM -- the tight, tournament end of the spec.
// Stated as a choice, not a default: a tighter pocket is the harder table, and
// a physics core that flatters the player is the wrong kind of wrong. These
// are CALIBRATION TARGETS in the same class as e_cushion and mu_cushion, and
// the first thing to widen if Slate ever wants a bar-box table.
//
// The corner mouth works out at exactly TWO BALL DIAMETERS, which is not a
// coincidence -- 4.5 in is 2 x 2.25 in -- and it is worth knowing by heart,
// because the effective opening a ball can pass is the mouth less one ball
// diameter, so a corner pocket accepts a ball centre through a window exactly
// one ball diameter wide. The selftest asserts that number.
inline constexpr double corner_mouth = 0.1143;   // m (4.5   in), nose to nose
inline constexpr double side_mouth   = 0.127;    // m (5.0   in), nose to nose

// How far short of the corner each rail's nose stops. The two noses meeting at
// a corner are perpendicular, so a mouth of `corner_mouth` measured between
// their tips puts each tip that mouth over root two back from the corner.
//
// DERIVED, never stored beside the mouth, for the same reason cushion_theta()
// is derived from cushion_eps: it is the mouth that a calibration changes, and
// a second constant is a second thing to forget to update (CANON: one factor,
// one truth). Not constexpr only because <cmath>'s sqrt is not.
inline double corner_setback() { return corner_mouth / std::sqrt(2.0); }

// Half the side mouth: how far each side-pocket jaw tip sits from the short
// centreline. Trivial, but named so the boundary table below reads as geometry
// rather than as arithmetic.
inline constexpr double side_half_mouth = side_mouth * 0.5;

}  // namespace table

}  // namespace slate::core
