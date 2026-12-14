#pragma once
#include "core/Ball.hpp"

#include <limits>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Cushion -- the table boundary, WHERE a ball meets it, and the geometry
// the Han resolution needs. Detection lives here; resolution lives in
// Collision.cpp beside the ball-ball impulse (CANON: "Pumps at conceptual
// seams" -- detection and its resolution are two halves of one concept, but
// the ball-ball and ball-cushion resolutions share the file that owns "what a
// contact does to a ball", while the two GEOMETRIES are different enough that
// each detector sits with the thing it detects).
//
// ── A LIST OF SEGMENTS FROM THE FIRST LINE ───────────────────────────────────
//
// There are four rails in m2b. They are NOT four hard-coded boundary tests --
// they are four entries in a `cushions()` list, because m3 adds the six pocket
// jaws as more entries in the SAME list with no change to the detection code
// (HANDOFF: "m3 adds the six pocket jaws as data, with no change to the
// detection code"). Baking "four rails" into the geometry would be paid for
// twice: once to write it, once to tear it out. A ball-vs-cushion query walks
// the list exactly as a ball-vs-ball query walks the pairs.
//
// ── THE COLLISION PLANE, NOT THE COLLISION LINE ──────────────────────────────
//
// Kiefl gives two detections. The exact one is the collision LINE, and it is a
// QUARTIC (the ball centre reaching distance R from a rail *segment*, which
// near the segment's end is distance-to-a-point and curves). The collision
// PLANE treats the rail as an infinite line and asks when the ball centre
// reaches the offset plane a distance R inside it -- and because acceleration
// is constant, n_hat . r(t) is a QUADRATIC in t. core/Poly eats a quadratic as
// a degenerate quartic with no new machinery.
//
// The plane's only inaccuracy is for a ball that would round a rail's END --
// which on a real table is a pocket jaw, and pockets are m3. For the four
// straight rails of a full-width playing surface the plane IS the line: a ball
// on the cloth that reaches the offset plane is in contact, full stop. So for
// Slate m2b the plane is EXACT, not an approximation (HANDOFF, physics-notes).
// The one case the plane gets wrong -- an airborne ball clearing a rail -- is
// unreachable, because MotionState::Airborne asserts if reached.
//
// ── THE HAN FRAME ────────────────────────────────────────────────────────────
//
// Han works in a frame where the rail is perpendicular to the x-axis and +x
// points AWAY from the playing surface -- i.e. +x is the outward normal of the
// rail. Each Cushion below carries that outward normal `n` (a unit vector in
// the table plane) and a tangent `t` so that {n, t, z_hat} is right-handed.
// resolve_ball_cushion (Collision.cpp) rotates the ball's state into that
// frame, applies Han's equations, and rotates back. The per-rail normal is the
// only thing that differs between the four rails; the physics is written once.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// One straight cushion segment. `n` is the OUTWARD normal (points away from
// the playing surface, into the rail), a unit vector in the xy-plane. `offset`
// is the signed distance along n from the origin to the CONTACT PLANE -- the
// plane the ball CENTRE sits on at the instant of contact, which is a distance
// R inside the physical rail nose. So the contact condition is
//
//     dot(n, ball.r) == offset
//
// and the ball is approaching the rail while dot(n, ball.v) > 0.
//
// Storing the offset already pushed in by R means the detector never has to
// know the ball radius -- the geometry is pre-baked, the same way Rack bakes
// in the gap. `index` is the id the BallCushion event carries in ball_b, so a
// rules module (and the renderer) can say which rail was struck.
// A cushion comes in two FORMS, because the boundary of a pocketed table has
// two kinds of place a ball can touch it.
//
//   Plane -- a straight stretch of nose. The contact is the offset plane, and
//            the segment now has a tangential EXTENT, because a rail with a
//            pocket cut in it stops somewhere.
//
//   Tip   -- a jaw tip: the vertex where a rail runs out and a mouth begins.
//            A ball rounding it clips a POINT, so the contact is at distance R
//            from that point rather than on any plane. Kiefl's zero-radius
//            circular segment, and Slate needs it -- see core/Table.hpp for
//            the measurement that settled the question.
//
// One list, two forms, one detector, and one event: a jaw tip publishes
// BallCushion exactly as a rail does, because a jaw IS a cushion and what the
// rules module reads is "struck a cushion before an object ball" -- an
// ordering fact that does not care which part of the rail did it.
enum class CushionForm {
    Plane,
    Tip,
};

struct Cushion {
    CushionForm form = CushionForm::Plane;

    // ── Plane form ───────────────────────────────────────────────────────────
    Vec3 n;             // outward unit normal, in the xy-plane
    Vec3 t;             // tangent, z_hat x n, so {n, t, z_hat} is right-handed
    double offset = 0.0;   // dot(n, r) at contact: the rail nose pushed in by R

    // The segment's extent along t, in BALL-CENTRE coordinates -- and they are
    // the same coordinates as the nose's own, because the contact normal is
    // along n, so the centre shares the contact point's tangential position.
    //
    // Defaulted to the whole line so an unbounded rail is still expressible.
    // That is not a convenience: the four-rail free-space table the m2b
    // assertions were written against IS four unbounded planes, and a default
    // that could not express it would have quietly changed what those
    // assertions mean.
    double t_min = -std::numeric_limits<double>::infinity();
    double t_max =  std::numeric_limits<double>::infinity();

    // ── Tip form ─────────────────────────────────────────────────────────────
    Vec3 tip;           // the jaw tip itself, in nose coordinates. Contact is
                        // at |ball.r - tip| == R.

    int index = 0;      // rail id, carried in the event. Both segments of a
                        // long rail and both tips flanking a mouth share the
                        // id of the rail they belong to.
};

// Every cushion of the WPA playing surface: SIX plane segments -- the two
// short rails whole, the two long rails cut in two by their side pockets --
// followed by the TWELVE jaw tips, in a fixed order derived from core/Table's
// boundary loop. The order is part of the contract for the same reason Rack's
// is: simulate() breaks exact ties on list position, so a ball arriving at two
// pieces of boundary in the same instant resolves deterministically.
//
// The RAIL INDICES are unchanged from m2b and are what the event carries:
//
//   0: foot rail   (+x), 1: head rail   (-x),
//   2: left rail   (+y), 3: right rail  (-y).
//
// Both halves of a long rail share its index, and each jaw tip takes the index
// of the rail it terminates. A ball that clips a jaw and a ball that hits the
// middle of the same rail both report that rail, which is the resolution the
// rules module actually wants.
//
// There is exactly one table, so this is a free function rather than state on
// some object -- the geometry is a constant of the playing surface, not a
// thing that varies per shot (contrast Rack, which is parameterised by break
// speed). Callers wanting a DIFFERENT world -- free space, for the analytic
// assertions -- pass one; see core/Table.hpp's Table.
const std::vector<Cushion>& cushions();

// Earliest instant in [0, horizon] at which `b` reaches cushion `c` while
// approaching it. Returns +infinity if it does not within the window.
//
// For a Plane the contact is the offset plane, WITHIN the segment's extent --
// and the extent test is why this is not the m2b detector with a filter bolted
// on. A root that lands past the end of a segment is not a miss, it is a root
// to SKIP: the ball may well reach the same plane again further along, and the
// loop has to keep looking. Returning on the first approaching root, which is
// what m2b did, would report a rail hit out in the pocket gap.
//
// For a Tip the contact is |b.r - c.tip| == R -- a quartic, which core/Poly
// eats with the same bracketing that finds the ball-ball roots, so the two
// forms share a root finder as well as an event.
//
// Like time_to_contact for the quartic, the window is CLAMPED to the ball's
// own transition time inside: the ball's quadratic path is only its path until
// its motion state ends, and a sliding ball's parabola extrapolated past its
// apex would manufacture a rail contact the ball is receding from. The caller
// owns the window but is not allowed to own it wrongly (CANON: discipline
// through construction).
//
// A ball already on the contact plane and separating returns +infinity, so
// calling this immediately after resolving that same rail is safe -- the same
// property the ball-ball detector has, and for the same reason.
double time_to_cushion(const Ball& b, const Cushion& c, double horizon);

// a - b, IN THE TABLE PLANE. Used for every jaw-tip measurement.
//
// Dropping z is not a planar shortcut, it is the actual geometry: a jaw tip is
// the vertical lip where a cushion turns into a pocket, so it is a vertical
// EDGE and a ball's contact with it is a distance from that line. A point down
// at the cloth would sit a full ball radius below the contact and could never
// be reached at all.
Vec3 planar_delta(const Vec3& a, const Vec3& b);

// The OUTWARD CONTACT NORMAL for either form. "Outward" means FROM THE PLAYING
// SURFACE INTO THE OBSTACLE -- away from the table for a plane, and from the
// ball centre TOWARD the tip for a jaw. That direction is the one the Han
// impulse is written in: it is what makes an approaching ball's normal
// velocity positive, which is the test resolve_ball_cushion guards on.
//
// Getting it backwards does not crash and does not look wrong. It makes every
// jaw contact read as "already separating", so the impulse is skipped, the
// ball sails through the jaw, and the solver then re-detects the same contact
// forever. That is how it was found, and the convergence guard is what found
// it.
Vec3 cushion_normal(const Cushion& c, const Ball& b);
Vec3 cushion_normal(const Cushion& c, const Ball& b);

}  // namespace slate::core
