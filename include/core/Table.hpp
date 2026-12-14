#pragma once
#include "core/Cushion.hpp"
#include "core/Pocket.hpp"
#include "core/Units.hpp"

#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Table -- the playing surface's OUTLINE, and the two lists derived from
// it. This file exists because m3 discovered that s5's four rails were not the
// boundary; they were four of its twelve edges.
//
// ── THE BOUNDARY IS ONE CLOSED LOOP ──────────────────────────────────────────
//
// The edge of a pool table is a closed polygon that alternates between cushion
// nose and pocket mouth: rail, mouth, rail, mouth, all the way round. Twelve
// edges -- six rails (the two short rails whole, the two long rails cut in two
// by their side pockets) and six mouths -- meeting at twelve vertices, which
// are the jaw tips.
//
// Slate models THE LOOP and derives everything else from it, rather than
// listing rails and pockets separately. The reason is a bug this shape makes
// impossible: two hand-maintained lists can disagree about where a rail stops
// and a pocket starts, and the disagreement is a GAP -- a stretch of table
// edge that is neither cushion nor pocket, which a ball leaves through. With
// one loop, consecutive edges SHARE an endpoint by construction, so the
// boundary is closed because there is nothing for it to be open between. The
// selftest asserts the closure anyway (CANON: make the wrong thing impossible,
// then assert that it stayed impossible).
//
// This is the same discipline as core/Rack being the one authority for the
// arrangement both the solver and the renderer read: before s3 the rack was a
// private copy inside TableView, scenery that could not be hit. The pocket
// positions were STILL a private copy inside TableView at the end of s5, for
// exactly the same reason and with exactly the same drift available to them.
// They are not any more.
//
// ── WHY THE VERTICES ARE THEMSELVES GEOMETRY ─────────────────────────────────
//
// A ball has a radius, so the curve its CENTRE is confined to is not the
// boundary but the boundary's inward offset by R: straight stretches parallel
// to each rail, joined by arcs of radius R around each vertex. Those arcs are
// the JAW TIPS, and they are real contacts -- a ball rounding a jaw clips it.
// Kiefl adds zero-radius circular segments at exactly these points.
//
// s6 checked whether Slate needs them before spending the milestone on them
// (HANDOFF s5->s6, hot item 4). It does. Under a capture region sized to the
// mouth, the corner tips are exposed by 20.2 mm and the side tips by 28.6 mm;
// closing the gap by inflating the capture region instead would need a side
// radius of 69.6 mm against a mouth half-width of 63.5 mm -- the pocket would
// have to be larger than the pocket, and the corner circle that swallows its
// tips also swallows a ball whose centre is still 114 mm out from the corner,
// two ball diameters clear of the pocket. The tips are cheaper AND honest.
//
// With them, the centre's confining curve closes: each rail's contact plane
// runs out exactly where its vertex arc is tangent to it, the arc carries the
// centre round to where it crosses the mouth line a distance R in from the
// tip, and the mouth takes over. Nothing escapes, and the window a centre can
// cross a mouth through is the mouth LESS ONE BALL DIAMETER -- which is the
// effective pocket size every pool player already knows, arrived at by
// geometry rather than modelled.
//
// ── ORIENTATION ──────────────────────────────────────────────────────────────
//
// The loop runs COUNTERCLOCKWISE in the table plane, so the playing surface is
// on the left of every directed edge and the outward normal of an edge running
// in direction d is (d.y, -d.x). Every normal in this file is derived that way
// rather than typed in, which is what stops a sign error in one of twelve
// entries from producing a rail that attracts.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

// One edge of the outline, in NOSE coordinates -- the physical cushion lip,
// not the offset plane a ball centre reaches. The offsets are applied when the
// cushions and pockets are derived, each in the way its own contact needs.
struct BoundaryEdge {
    Vec3 a, b;          // endpoints, counterclockwise
    bool rail = true;   // true: a cushion, which rebounds.
                        // false: a pocket mouth, which swallows.
    int  id   = 0;      // rail index 0-3, or pocket index 0-5 -- the number the
                        // event carries, so the rules module can name it
};

// The outline of the WPA playing surface: twelve edges, alternating rail and
// mouth, counterclockwise from the head end of the right rail.
//
// RAIL INDICES are unchanged from m2b, and both segments of a long rail share
// one index: a rules module wants to know "the left rail", not "the second
// piece of the left rail". The event vocabulary loses nothing, and the s5
// contract survives the table gaining pockets.
//
//   0: foot rail (+x)   1: head rail (-x)   2: left rail (+y)   3: right (-y)
//
// POCKET INDICES read left to right, foot end first:
//
//   0: foot-left (+L,+W)   1: foot-right (+L,-W)   2: side-left (0,+W)
//   3: side-right (0,-W)   4: head-left (-L,+W)    5: head-right (-L,-W)
const std::vector<BoundaryEdge>& boundary();

// The outward unit normal of a counterclockwise edge. Derived, never stored.
inline Vec3 outward_normal(const BoundaryEdge& e) {
    const Vec3 d = unit(e.b - e.a);
    return Vec3{d.y, -d.x, 0.0};
}

// ── WHICH TABLE THE SHOT IS ON ───────────────────────────────────────────────
// s5 gave simulate() a rails argument so the free-space analytic assertions
// could run on an unbounded plane while the demos ran on the real surface.
// m3 makes the same argument carry pockets too, and bundling them is not
// packaging: a rail list without its pocket list is a table with a hole in the
// boundary, which is precisely the state this milestone existed to leave. One
// type means a caller cannot hold half a table.
struct Table {
    std::vector<Cushion> rails;     // 6 plane segments + 12 jaw tips
    std::vector<Pocket>  pockets;   // 6 mouths

    bool empty() const { return rails.empty() && pockets.empty(); }
};

// The standard 9-foot WPA surface, built once from boundary() on first call.
const Table& wpa_table();

// The unbounded plane -- no rails, no pockets. Named rather than left as `{}`
// at each call site, because "this shot is played in free space" is a claim
// about the world the assertion lives in and deserves to be readable as one
// (CANON: "The path is part of the test").
const Table& free_space();

}  // namespace slate::core
