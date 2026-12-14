#pragma once
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Event -- THE SEAM between the physics and the rules.
//
// This is the load-bearing design decision of the whole project. The rules
// module (8-ball: group assignment, legal shot, fouls, called pocket, win)
// reads ONLY an ordered event list plus the final ball positions. It never
// touches a trajectory, a velocity, or a coordinate.
//
// The reason it must be an event LIST and not a state diff: "the cue ball
// struck the 3 before it touched any cushion" is a fact the rules need and
// CANNOT reconstruct from before/after positions. Legality is a statement
// about ORDER, and order is only preserved if the physics publishes it.
//
// The payoff is that both halves become independently testable, and a whole
// game reduces to a replayable list -- round-trip fidelity in the form this
// project happens to take (CANON: "Round-trip fidelity is non-negotiable").
//
// s1 STATUS: the vocabulary below is complete; the SOLVER produces only the
// two transition events. The rest are declared because the seam's contract
// should be designed once, not grown one enum member at a time as each
// milestone discovers it needs another. Each variant carries its status, and
// nothing in s1 fabricates an event it cannot actually detect.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::core {

enum class EventType {
    // ── Motion-state transitions (s1: PRODUCED) ──────────────────────────────
    SlideToRoll,    // contact point reached zero relative velocity
    RollToStop,     // rolling ball came to rest, with no english left

    // ── Motion-state transitions (s4 m2a: PRODUCED) ──────────────────────────
    // A rolling ball reaching v == 0 does NOT necessarily stop: if it still
    // carries english it becomes a ball spinning in place, which is a distinct
    // motion state with a distinct trajectory (r and v pinned, w.z decaying)
    // and therefore a distinct event. RollToSpin is the one enum member this
    // project has added since the vocabulary was designed, and it is added
    // rather than folded into RollToStop because the alternative is an event
    // whose name is false half the time it fires -- the rules module reads
    // "stop" as "this ball is finished", and a spinning ball is not.
    RollToSpin,     // rolling ball reached v == 0 still carrying english
    SpinToStop,     // residual vertical spin decayed away

    // ── Collisions (s2) ──────────────────────────────────────────────────────
    BallBall,       // a.k.a. the quartic. ball_a and ball_b both set.
    BallCushion,    // ball_b carries the cushion index
    BallPocket,     // ball_b carries the pocket index

    // ── Off the plane (deferred; see Ball.hpp MotionState::Airborne) ─────────
    BallAirborne,   // ball left the cloth
    BallLand,       // ball returned to the cloth
    BallLeftTable,  // ball departed the playing surface entirely -- a foul in
                    // every rule set, and loss of game if it is the 8.

    // ── Bookkeeping ──────────────────────────────────────────────────────────
    ShotStart,      // t == 0, carries the struck ball
    ShotEnd,        // every ball at rest
};

const char* to_string(EventType t);

// Is this event a ball TOUCHING something, as opposed to its own motion
// changing character?
//
// The distinction is not cosmetic and it is not the rules module's: a motion
// transition is a fact about one ball's own decay curve and nothing else on
// the table participates, whereas a contact is the first instant at which the
// shot's outcome stops being a function of the strike alone. That is exactly
// the line the aim preview stops at (Shot.hpp, simulate_to_first_contact) --
// everything up to the first contact is determined by the strike, and
// everything after it is the shot.
//
// Kept here rather than in the preview's caller so that there is one answer to
// "what counts as a contact", in the same file as the enum it partitions.
inline bool is_contact(EventType t) {
    return t == EventType::BallBall
        || t == EventType::BallCushion
        || t == EventType::BallPocket;
}

// One thing that happened, and when. Deliberately flat and copyable: the whole
// point is that this crosses a seam and gets serialised.
struct Event {
    double    t      = 0.0;   // absolute time from the cue strike, seconds
    EventType type   = EventType::ShotStart;
    int       ball_a = -1;    // primary ball id, or -1
    int       ball_b = -1;    // secondary ball id / cushion / pocket, or -1
};

// The full result of one shot. This -- and nothing else -- is what the rules
// module will be handed.
struct ShotResult {
    std::vector<Event> events;   // strictly non-decreasing in t
    double duration = 0.0;       // t of ShotEnd
};

}  // namespace slate::core
