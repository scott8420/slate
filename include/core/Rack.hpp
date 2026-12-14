#pragma once
#include "core/Ball.hpp"

#include <cstdint>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Rack -- the standard 8-ball starting arrangement, in one place.
//
// EXTRACTED IN s3 m1b, at the SECOND occurrence rather than the fourth. The
// s2 handoff flagged the duplication (the selftest's break section and
// TableView::m_rack each built a rack) and named the moment to fix it: "when
// the view goes live is the natural moment", because that is when the two
// copies stop being merely redundant and start being able to DISAGREE -- the
// view would draw one arrangement while the solver ran another, which is
// precisely the trace-versus-eyes divergence this project exists to catch
// (CANON: "Pumps at conceptual seams", "extract before the fourth occurrence"
// -- migrating prior sites later risks behaviour drift).
//
// The two copies had already drifted, which is the argument for the rule:
//
//   * the selftest numbered the balls 1..15 in row order -- fine for physics,
//     which never reads an id, but not a legal 8-ball rack;
//   * the view used the real arrangement but built it with NO GAP, so every
//     neighbouring pair started at exactly 2R -- touching. Harmless while the
//     rack was static scenery; a degenerate initial condition the moment the
//     rack became live.
//
// This header keeps the view's arrangement and the selftest's gap, so both
// callers get the strictly better of the two behaviours.
//
// ── WHY THE GAP IS NOT COSMETIC ──────────────────────────────────────────────
//
// A mathematically perfect rack has neighbouring centres exactly 2R apart:
// the contact distance. The detector's root selection rejects that on physics
// rather than on a tolerance (a pair at 2R with a separating relative velocity
// has a positive derivative and is not a collision -- see Collision.hpp), so a
// perfect rack does not actually break the solver. But it starts the table on
// the boundary of the contact condition for fourteen pairs at once, which
// makes every one of them a double root, and a double root is the input the
// numerics handle least well. Real racks are not perfect either. A fifth of a
// millimetre costs nothing and moves every pair off the degenerate case.
//
// ── WHAT IS RULES AND WHAT IS CONVENTION ─────────────────────────────────────
//
// Only three constraints are actually 8-ball rules: the apex ball sits on the
// foot spot, the 8 is in the centre of the third row, and the two back corners
// are one solid and one stripe. Everything else below is a standard-looking
// convention rather than a derived truth, and is labelled as such so a future
// session does not defend an arbitrary choice as though it were a rule.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// Real racks are not perfect. See the note above -- this is a numerical
// decision as much as a physical one. This is the MINIMUM clearance the
// builder guarantees between any two centres beyond 2R, not the spacing: with
// variance the nominal spacing grows so that this floor survives the worst
// case. See RackSpec.
inline constexpr double kRackGap = 0.0002;   // m

// ── The imperfect rack (s7) ──────────────────────────────────────────────────
//
// Nobody racks by hand to a tenth of a millimetre. A real triangle sits a
// little off the foot spot, a little out of parallel with the foot rail, and
// its balls are individually a little out of place. Slate models all three,
// and the reason it does is not decoration: WHICH balls are actually touching
// is what decides how a break propagates, because energy travels through the
// pairs that are in contact and stops where the chain of contact stops. That
// is the difference between a rack that spreads and one that clumps, and it
// is a property of the arrangement rather than of the physics.
//
// TWO KINDS OF ERROR, AND THEY COST DIFFERENT THINGS:
//
//   * POSE (`shift`, `tilt`) is a RIGID motion of the whole triangle. A rigid
//     motion changes no pair's separation at all, so it cannot create an
//     overlap and needs no invariant to protect it. Free.
//   * PLACEMENT (`jitter`) moves each ball independently, and two neighbours
//     displaced towards each other close their gap by up to twice the jitter.
//
// WHICH FORCES THE MODEL'S ONE HONEST CONSEQUENCE: **a rack cannot be both
// randomly placed and everywhere touching.** Imperfection and tightness are
// the same axis. A badly racked triangle IS a loose triangle -- which is
// exactly why it breaks badly -- so the nominal row spacing is
//
//     2R + kRackGap + 2 * jitter
//
// and the worst case any pair can reach is 2R + kRackGap. The no-overlap
// invariant therefore holds BY CONSTRUCTION rather than by rejection sampling
// or a validity check the caller must remember to run (CANON: "make the right
// thing the easy thing and the wrong thing impossible"). The selftest asserts
// it over a sweep of seeds anyway, because "cannot drift" is a property of
// today's construction and construction is what an edit changes.
//
// DETERMINISM IS NOT SACRIFICED, BECAUSE THE SEED IS AN INPUT. `slate_core`
// never calls a generator it was not handed and never reads a clock; a given
// seed yields a given rack, bit for bit, forever. Randomness belongs to the
// GAME layer, which picks a fresh seed per rack and RECORDS it. So every break
// is different and every break is replayable -- which matters more here than
// in most projects, because the architecture's whole claim is that a game
// reduces to a replayable list, and a rack nobody can reproduce would be the
// one input to that game which is not in the record.
//
// The default is the EXACT triangle (all magnitudes zero), so the analytic
// assertions and the demos keep the arrangement they were written against.
// Each caller states the rack it wants, the same way each caller already
// states its table (CANON: "The path is part of the test").
struct RackSpec {
    double jitter = 0.0;   // max per-ball placement error, m
    double shift  = 0.0;   // max offset of the whole triangle off the foot spot, m
    double tilt   = 0.0;   // max rotation of the whole triangle about its apex, rad
    double gap    = kRackGap;   // guaranteed minimum clearance beyond 2R, m

    // Every magnitude above is a MAXIMUM, drawn deterministically from here.
    std::uint64_t seed = 0;
};

// Magnitudes for a rack a person made with a triangle: half a millimetre of
// per-ball placement error, two millimetres off the spot, half a degree out of
// parallel. CALIBRATION, in the same sense as e_cushion and the nose height --
// literature-free numbers chosen to look like the thing, and the first place
// to reach when a break feels wrong. Not measured against video yet.
RackSpec human_rack(std::uint64_t seed);

// The fifteen object balls, apex on the foot spot, rows advancing toward the
// foot rail. Row-major order: apex first, then each row left to right.
//
// The ORDER of the returned vector is part of the contract, not an incidental
// detail. simulate() breaks exact ties on pair index, so two shots over the
// same arrangement in a different vector order are not guaranteed to produce
// the same event list. Callers that compare event lists across runs -- the
// selftest's bit-identical-replay assertion, and any future pooltool diff --
// depend on this order being stable. Variance moves balls; it never reorders
// them, and it never touches an id.
std::vector<Ball> rack_8ball(const RackSpec& spec = {});

// A cue ball on the head spot, travelling down the table at `speed` m/s.
// `y` offsets it off the long centreline; the default is a dead-centre strike,
// which is the symmetric case the s2 handoff names as a known defect.
Ball break_cue(double speed, double y = 0.0);

// A full table ready to break: the cue ball first, then the fifteen objects.
// Cue-first ordering means index 0 is the cue in both this vector and in
// simulate()'s output, which is what lets callers say final_balls[0] without
// searching by id.
std::vector<Ball> break_table(double speed, double y = 0.0,
                              const RackSpec& spec = {});

}  // namespace slate::core
