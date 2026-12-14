#include "rules/Rules.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// rules/Rules -- the vocabulary's own small definitions: which 8-ball, which
// group, and where the game is.
//
// The two RuleSet values below are the answer to a question the handoffs
// carried from s5: house rules or WPA as the shipped default. WPA ships,
// because it is the standard a player can look up and because it is the
// stricter of the two -- and the project has already made that call once, in
// choosing pocket mouths at the WPA MINIMUM on the grounds that a core which
// flatters the player is the wrong kind of wrong. House rules exist as a
// VALUE rather than as a fork through the module, which is what makes the
// choice reversible.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::rules {

const char* to_string(Group g) {
    switch (g) {
        case Group::Open:    return "open";
        case Group::Solids:  return "solids";
        case Group::Stripes: return "stripes";
    }
    return "?";
}

const char* to_string(Foul f) {
    switch (f) {
        case Foul::None:           return "none";
        case Foul::Scratch:        return "scratch";
        case Foul::NoContact:      return "no contact";
        case Foul::WrongBallFirst: return "wrong ball first";
        case Foul::NoRail:         return "no rail after contact";
        case Foul::BallOffTable:   return "ball off the table";
    }
    return "?";
}

// The one place a ball's number becomes a group. The 8 is deliberately Open
// rather than a group of its own: it belongs to whichever player has cleared
// theirs, so "which group is the 8 in" is a question about the GAME, not about
// the ball, and answering it here would put game state in a pure function.
Group group_of(int ball_id) {
    if (ball_id >= 1 && ball_id <= 7)   return Group::Solids;
    if (ball_id >= 9 && ball_id <= 15)  return Group::Stripes;
    return Group::Open;                              // cue ball and the 8
}

RuleSet wpa_8ball() {
    return RuleSet{};                                // the defaults ARE WPA
}

RuleSet house_8ball() {
    RuleSet r;
    r.name                   = "house";
    r.call_shot              = false;                // slop counts
    r.uncalled_pot_ends_turn = false;
    r.eight_on_break_wins    = true;
    r.break_scratch_restricted = false;              // ball in hand anywhere
    r.break_assigns_groups   = true;
    return r;
}

RuleSet bar_8ball() {
    RuleSet r;                                       // WPA ...
    r.name                   = "bar";
    r.uncalled_pot_ends_turn = false;                // ... but a pot is a pot
    return r;
}

std::string describe(const RuleSet& r) {
    std::string s = std::string(r.name) + " 8-ball\n\n";

    s += "CALLING\n";
    if (!r.call_shot) {
        s += "  Nothing is called. Anything that drops counts, including the 8.\n";
    } else if (r.uncalled_pot_ends_turn) {
        s += "  Every shot is called: name the ball and the pocket.\n";
        s += "  Pot a ball you did not call and it stays down, but your turn ends.\n";
        s += "  The 8 must be called into a named pocket to win.\n";
    } else {
        s += "  Ordinary pots are not called. Sink whatever drops and keep shooting.\n";
        s += "  The 8 IS called: name its pocket, or you lose the game.\n";
    }
    s += "  Right-click a pocket to call it, Ctrl+K cycles, Ctrl+L clears.\n";

    s += "\nTHE BREAK\n";
    s += "  Cue ball in hand behind the head string.\n";
    s += r.eight_on_break_wins
       ? "  The 8 on the break wins the game.\n"
       : "  The 8 on the break is spotted and play continues.\n";
    s += r.break_assigns_groups
       ? "  A ball dropped on the break assigns the groups.\n"
       : "  The table stays open after the break, even if balls dropped.\n";
    s += r.break_scratch_restricted
       ? "  Scratch on the break: incoming player has the head string.\n"
       : "  Scratch on the break: incoming player has ball in hand anywhere.\n";

    s += "\nFOULS -- the turn passes and the incoming player has ball in hand\n";
    s += "  Pocketing the cue ball.\n";
    s += "  Hitting nothing at all.\n";
    s += "  Hitting the other group first, or the 8 before clearing your own.\n";
    s += "  No ball to a cushion and nothing potted (four to a cushion on the break).\n";
    s += "  Driving a ball off the table.\n";

    s += "\nWINNING\n";
    s += "  Clear your group, then pot the 8.\n";
    s += "  Potting the 8 early, or with a foul, loses the game.\n";

    return s;
}

GameState GameState::fresh() {
    GameState s;
    for (int i = 0; i <= 15; ++i) s.on_table[i] = true;
    return s;
}

int GameState::remaining(Group g) const {
    int n = 0;
    for (int i = 1; i <= 15; ++i)
        if (on_table[i] && group_of(i) == g) ++n;
    return n;
}

bool GameState::cleared(Player p) const {
    // An open table is nobody's group cleared. Said explicitly because
    // remaining(Open) counts nothing and would otherwise answer "yes".
    if (group[p] == Group::Open) return false;
    return remaining(group[p]) == 0;
}

}  // namespace slate::rules
