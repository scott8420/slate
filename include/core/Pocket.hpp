#pragma once
#include "core/Ball.hpp"

#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Pocket -- WHERE a ball leaves the playing surface, and WHEN.
//
// ── A MOUTH IS A CUSHION THAT DOES NOT PUSH BACK ─────────────────────────────
//
// The whole geometric content of a pocket, for a planar event-based solver, is
// that a stretch of the table's boundary swallows a ball instead of rebounding
// it. So a Pocket is shaped exactly like a plane Cushion -- an outward normal,
// a contact offset, a tangential extent -- and detection is the same quadratic
// the rail detector solves, through the same core/Poly. The only difference is
// what Shot.cpp does on arrival.
//
// That is the honest version of the m2b handoff's claim that "pockets are more
// entries with no change to the detection code". The claim was right about the
// SHAPE of the problem and wrong about the code: a rail with no extent cannot
// have a gap cut in it, so m3 had to give segments an extent (core/Cushion)
// before a mouth could be expressed at all. Once it had one, the mouth cost a
// struct and forty lines.
//
// ── THE OFFSET IS THE NOSE LINE, NOT THE NOSE LINE LESS R ────────────────────
//
// A Cushion's offset is pushed R inside the nose, because a ball CONTACTS a
// rail when its surface arrives. A Pocket's offset is the nose line itself,
// because a ball FALLS when its centre crosses the mouth. The two offsets
// differ by exactly one ball radius and the difference is the whole physical
// distinction between hitting a rail and going in.
//
// ── WHAT IS DELIBERATELY NOT MODELLED ────────────────────────────────────────
//
// THE SHELF. A real corner pocket has 1 to 2.25 in of shelf between the mouth
// and the drop, and a real side pocket has almost none (WPA: 0 to 0.375 in) --
// which is why a corner pocket can spit a firmly-struck ball back out and a
// side pocket rarely does. Slate captures at the mouth line for both. That
// makes corner pockets slightly generous at pace, and it is a named
// CALIBRATION item in the class of e_cushion and the nose height, not an
// oversight: the shelf is a rattle model, and rattling needs the jaw WALLS
// (142 degrees at a corner, 104 at a side) which are a third contact geometry
// this milestone does not add.
//
// THE DROP. A pocketed ball's position is left exactly where its centre
// crossed the mouth, not moved to some notional pocket interior. That instant
// is the truth the event records, and inventing a resting place inside a
// pocket the model does not contain would be the renderer showing something
// the solver does not know -- the failure this project exists to catch.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// One pocket mouth. `n` is the outward normal of the mouth line, `t` its
// tangent, and a ball is captured when its CENTRE crosses
//
//     dot(n, ball.r) == offset
//
// outward, with dot(t, ball.r) inside [t_min, t_max].
//
// The extent is the full nose-to-nose mouth and is NOT narrowed by the ball
// radius, because it does not have to be: the jaw tips at either end are real
// contacts (core/Cushion, CushionForm::Tip), so a ball can only reach the
// mouth line through the stretch they leave open -- the mouth less one ball
// diameter. Narrowing the extent as well would apply the radius twice.
struct Pocket {
    Vec3   n;                // outward unit normal of the mouth, in the xy-plane
    Vec3   t;                // tangent, z_hat x n
    double offset  = 0.0;    // dot(n, r) at the mouth line (the NOSE line)
    double t_min   = 0.0;    // mouth extent along t, nose tip to nose tip
    double t_max   = 0.0;
    Vec3   centre;           // mouth midpoint -- for the renderer and diagnostics
    int    index   = 0;      // pocket id, carried in the BallPocket event

    // The window a ball CENTRE can actually cross through, once the jaw tips
    // are accounted for. The classic "effective pocket size": the mouth less
    // one ball diameter. Derived here so nothing can quote a different one.
    double effective_width() const {
        return (t_max - t_min) - 2.0 * phys::ball_radius;
    }
};

// The six mouths of the WPA surface, derived from core/Table's boundary loop.
// Ordered by pocket index; see Table.hpp for the numbering.
const std::vector<Pocket>& pockets();

// Earliest instant in [0, horizon] at which `b`'s centre crosses `p`'s mouth
// line outward, within the mouth's extent. Returns +infinity if it does not
// within the window.
//
// The window is clamped to the ball's own transition time for the same reason
// time_to_cushion and time_to_contact clamp theirs: past it the acceleration
// changes and the quadratic path is fiction.
double time_to_pocket(const Ball& b, const Pocket& p, double horizon);

// ── The same question, asked of a ball that is not moving ────────────────────
//
// Is a centre placed HERE already through a mouth? `time_to_pocket` answers it
// over an interval; this answers it at an instant, and it is the same
// condition -- outward past the nose line, within the mouth's extent -- read
// off the same `Pocket` struct. Two evaluations of one inequality, not two
// models of a pocket.
//
// s10 needs it because ball in hand is the first time anything places a ball
// by hand rather than by solving for where it went, and "you may not put the
// cue ball in a pocket" has to be answered by the authority that decides what
// a pocket IS. The alternative -- a radius around each mouth centre in the
// game layer -- is the shape that made the drawn throat 34 mm too wide in s7.
bool in_pocket(const Vec3& centre);

}  // namespace slate::core
