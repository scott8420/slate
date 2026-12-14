#include "rules/Rules.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// rules/Report -- the single forward pass over the event list.
//
// This file is the ONLY place in the rules module that knows what an
// EventType is. Everything downstream reads a ShotReport, which means a change
// to the physics vocabulary lands here and stops. That is the seam doing its
// job in the direction nobody usually checks: the rules were designed not to
// reach into the physics, and this keeps the physics from leaking outward.
//
// Every question below is answered by ORDER, which is why the pass is forward
// and single. A second pass, or a sort, would be a place for the order to get
// lost.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::rules {

bool ShotReport::potted(int ball) const {
    for (const Pot& p : pots)
        if (p.ball == ball) return true;
    return false;
}

bool ShotReport::potted_in(int ball, int pocket) const {
    for (const Pot& p : pots)
        if (p.ball == ball && p.pocket == pocket) return true;
    return false;
}

ShotReport read_shot(const core::ShotResult& r, int cue_id) {
    using core::EventType;

    ShotReport out;

    // "After contact" is the whole legality question, so the flag that gates
    // it is a local rather than a field: the report states the CONCLUSION, not
    // the bookkeeping that reached it.
    bool contacted = false;
    bool seen_rail[16] = {};

    for (const core::Event& e : r.events) {
        switch (e.type) {
            case EventType::BallBall: {
                // The cue ball's first contact. Either side of the pair may be
                // the cue -- the solver names the pair, not the aggressor --
                // so both are checked, and the OTHER one is the ball struck.
                if (!contacted && (e.ball_a == cue_id || e.ball_b == cue_id)) {
                    out.first_contact = (e.ball_a == cue_id) ? e.ball_b : e.ball_a;
                    contacted = true;
                }
                break;
            }

            case EventType::BallCushion: {
                // ANY ball reaching a cushion after the contact satisfies the
                // rail requirement -- not just the cue ball, and not just the
                // ball that was struck. A jaw tip publishes BallCushion too,
                // because a jaw IS a cushion (s6 m3), which is exactly the
                // reading the rule wants: clipping a jaw is reaching a rail.
                //
                // The COUNT is of distinct balls, because a legal WPA break
                // needs four of them and one ball rattling four times is not
                // four balls. `seen_rail` is the only bookkeeping this pass
                // keeps, and it keeps it because "distinct" is a fact about
                // the whole list rather than about any one event.
                if (contacted) {
                    out.cushion_after_contact = true;
                    if (e.ball_a >= 0 && e.ball_a < 16 && !seen_rail[e.ball_a]) {
                        seen_rail[e.ball_a] = true;
                        ++out.balls_to_rail;
                    }
                }
                break;
            }

            case EventType::BallPocket: {
                if (e.ball_a == cue_id) {
                    out.cue_pocketed = true;
                } else {
                    out.pots.push_back(Pot{e.ball_a, e.ball_b, e.t});
                    if (e.ball_a == kEightId) {
                        out.eight_pocketed = true;
                        out.eight_pocket   = e.ball_b;
                    }
                }
                break;
            }

            case EventType::BallLeftTable:
                out.ball_left_table = true;
                break;

            // Motion-state transitions and the shot's own bookends say nothing
            // about legality. Listed rather than defaulted so that a new event
            // kind is a COMPILER ERROR here instead of a silent omission --
            // the same discipline that keeps the solver's own switch
            // exhaustive (core/Ball.hpp, MotionState::Airborne).
            case EventType::SlideToRoll:
            case EventType::RollToStop:
            case EventType::RollToSpin:
            case EventType::SpinToStop:
            case EventType::BallAirborne:
            case EventType::BallLand:
            case EventType::ShotStart:
            case EventType::ShotEnd:
                break;
        }
    }

    return out;
}

}  // namespace slate::rules
