#include "game/Match.hpp"

#include "game/Session.hpp"

#include "core/Units.hpp"

#include <cstdio>
#include <istream>
#include <ostream>
#include <sstream>

namespace slate::game {

// ── Replay ───────────────────────────────────────────────────────────────────
//
// A FOLD OVER step(), and nothing else. s10 moved the body of this loop into
// `game/Session.cpp` so that a live game and a replayed file are the same
// computation rather than two implementations of one -- see the header block
// in game/Session.hpp for why that is the whole architecture of the milestone
// and not a tidy-up.
//
// What this function still owns is the SHAPE of a replay: where it starts,
// that it stops at the first malformed turn rather than inventing a recovery,
// and which turn the error names.
Playback replay(const Match& m) {
    Playback out;
    Position p = Position::opening(m.rack_seed);
    out.state  = p.state;

    for (std::size_t i = 0; i < m.turns.size(); ++i) {
        TurnResult r = step(p, m.turns[i], m.rules);
        if (!r.ok) {
            out.ok    = false;
            out.error = "turn " + std::to_string(i) + ": " + r.error;
            return out;
        }

        out.shots.push_back(std::move(r.shot));
        out.verdicts.push_back(r.verdict);
        out.state = p.state;
        ++out.turns_played;

        if (r.verdict.game_over) break;
    }

    return out;
}

// ── The file ─────────────────────────────────────────────────────────────────
namespace {

// 17 significant digits round-trips an IEEE-754 double exactly. See the header:
// 15 would be very nearly right, which is the worst possible outcome for a
// format whose entire claim is bit-for-bit reproduction.
void put(std::ostream& os, double d) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", d);
    os << buf;
}

}  // namespace

void write(const Match& m, std::ostream& os) {
    os << "slate-match " << Match::kFormat << "\n";
    os << "seed " << m.rack_seed << "\n";

    // The rule set is DATA (rules/Rules.hpp), so the data is what is written.
    // The name rides along for a human reading the file, and is ignored on the
    // way back in -- a file whose name and flags disagreed would otherwise
    // replay as whichever one the reader happened to trust.
    os << "rules " << m.rules.name
       << ' ' << (m.rules.call_shot                ? 1 : 0)
       << ' ' << (m.rules.uncalled_pot_ends_turn   ? 1 : 0)
       << ' ' << (m.rules.eight_on_break_wins      ? 1 : 0)
       << ' ' << (m.rules.break_scratch_restricted ? 1 : 0)
       << ' ' << (m.rules.break_assigns_groups     ? 1 : 0)
       << "\n";

    if (!m.note.empty()) os << "note " << m.note << "\n";

    for (const Turn& t : m.turns) {
        os << "turn ";
        put(os, t.strike.aim);   os << ' ';
        put(os, t.strike.speed); os << ' ';
        put(os, t.strike.vert);  os << ' ';
        put(os, t.strike.side);
        os << " call " << t.call.ball << ' ' << t.call.pocket;
        if (t.placed) {
            os << " place ";
            put(os, t.placement.x); os << ' ';
            put(os, t.placement.y);
        }
        os << "\n";
    }
}

bool read(Match& m, std::istream& is, std::string& error) {
    m = Match{};
    bool seen_header = false;
    std::string line;
    int lineno = 0;

    while (std::getline(is, line)) {
        ++lineno;
        std::istringstream ln(line);
        std::string key;
        if (!(ln >> key)) continue;          // blank
        if (key.size() && key[0] == '#') continue;

        auto bad = [&](const std::string& why) {
            error = "line " + std::to_string(lineno) + ": " + why;
            return false;
        };

        if (key == "slate-match") {
            int ver = 0;
            if (!(ln >> ver)) return bad("no format version");
            if (ver != Match::kFormat)
                return bad("unsupported format version " + std::to_string(ver));
            seen_header = true;
        } else if (!seen_header) {
            return bad("missing the slate-match header");
        } else if (key == "seed") {
            if (!(ln >> m.rack_seed)) return bad("bad seed");
        } else if (key == "rules") {
            std::string name;
            int a, b, c, d, e;
            if (!(ln >> name >> a >> b >> c >> d >> e)) return bad("bad rule set");
            // Start from the shipped default so a flag this format has not
            // heard of keeps its shipped value rather than a zero.
            m.rules = rules::wpa_8ball();
            m.rules.call_shot                = a != 0;
            m.rules.uncalled_pot_ends_turn   = b != 0;
            m.rules.eight_on_break_wins      = c != 0;
            m.rules.break_scratch_restricted = d != 0;
            m.rules.break_assigns_groups     = e != 0;
        } else if (key == "note") {
            std::getline(ln, m.note);
            if (!m.note.empty() && m.note[0] == ' ') m.note.erase(0, 1);
        } else if (key == "turn") {
            Turn t;
            std::string tag;
            if (!(ln >> t.strike.aim >> t.strike.speed
                     >> t.strike.vert >> t.strike.side))
                return bad("bad strike");
            if (!(ln >> tag) || tag != "call") return bad("expected 'call'");
            if (!(ln >> t.call.ball >> t.call.pocket)) return bad("bad call");
            if (ln >> tag) {
                if (tag != "place") return bad("expected 'place'");
                if (!(ln >> t.placement.x >> t.placement.y))
                    return bad("bad placement");
                t.placement.z = core::phys::ball_radius;
                t.placed = true;
            }
            m.turns.push_back(t);
        } else {
            return bad("unknown key '" + key + "'");
        }
    }

    if (!seen_header) { error = "not a slate match file"; return false; }
    error.clear();
    return true;
}

std::string to_string(const Match& m) {
    std::ostringstream os;
    write(m, os);
    return os.str();
}

bool from_string(Match& m, const std::string& text, std::string& error) {
    std::istringstream is(text);
    return read(m, is, error);
}

}  // namespace slate::game
