#include "core/Rack.hpp"
#include "core/Units.hpp"

#include <cmath>

namespace slate::core {

namespace {

// The arrangement, row by row from the apex. Zeroes are padding: row `n` holds
// `n + 1` balls.
//
// Rules-mandated: 1 at the apex (on the foot spot), 8 at the centre of the
// third row, back corners one solid (6) and one stripe (15). The rest is
// convention -- see the header.
constexpr int kRack[5][5] = {
    { 1,  0,  0,  0,  0},
    { 9,  2,  0,  0,  0},
    {10,  8,  3,  0,  0},
    {11,  4, 12,  5,  0},
    { 6, 13,  7, 14, 15},
};

constexpr double kPi = 3.14159265358979323846;

// splitmix64. Written out rather than reached for from <random> because the
// STANDARD LIBRARY IS NOT A REPRODUCIBILITY GUARANTEE: the ENGINES are
// specified bit for bit, but std::uniform_real_distribution is
// implementation-defined, so the same seed on two toolchains can legally give
// two different racks. That would break bit-identical replay across machines
// -- the property the selftest asserts and the pooltool oracle would need --
// in a way that looks like a physics bug rather than a library difference.
// Nine lines of arithmetic removes the question.
struct Rng {
    std::uint64_t s;

    std::uint64_t next() {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    // Uniform in [0, 1). 53 bits -- every double the interval can represent at
    // full precision, and no more.
    double unit() { return static_cast<double>(next() >> 11) / 9007199254740992.0; }

    // Uniform in [-1, 1].
    double sym() { return unit() * 2.0 - 1.0; }

    // Uniform over a DISC of radius `radius` -- isotropic, so a placement
    // error has no preferred direction. sqrt() is what makes it uniform by
    // area rather than crowded at the centre.
    Vec3 disc(double radius) {
        const double r = radius * std::sqrt(unit());
        const double a = 2.0 * kPi * unit();
        return Vec3{r * std::cos(a), r * std::sin(a), 0.0};
    }
};

}  // namespace

RackSpec human_rack(std::uint64_t seed) {
    RackSpec s;
    s.jitter = 0.0005;                      // 0.5 mm per ball
    s.shift  = 0.002;                       // 2 mm off the spot
    s.tilt   = 0.5 * kPi / 180.0;           // half a degree out of parallel
    s.seed   = seed;
    return s;
}

std::vector<Ball> rack_8ball(const RackSpec& spec) {
    // Within a row the balls touch, so the centre-to-centre spacing is the
    // contact distance plus the gap. Rows are offset by the height of an
    // equilateral triangle of that side: d * cos(30) = d * sqrt(3) / 2.
    //
    // THE SPACING CARRIES THE JITTER. Two neighbours displaced towards each
    // other close their gap by up to 2 * jitter, so the nominal spacing has to
    // open by that much for spec.gap to survive as a floor. This one line is
    // the whole no-overlap invariant -- see the header for why the resulting
    // "imperfect implies loose" coupling is the model rather than a compromise.
    const double d  = 2.0 * phys::ball_radius + spec.gap + 2.0 * spec.jitter;
    const double dx = d * std::sqrt(3.0) / 2.0;

    // The pose is drawn FIRST and the per-ball jitter after, in row-major
    // order. That consumption order is part of what a seed means: reordering
    // these draws would silently re-roll every rack every seed has ever
    // produced. Changing it is a deliberate act, like changing mu_roll.
    Rng rng{spec.seed};
    const Vec3   pose_shift = (spec.shift > 0.0) ? rng.disc(spec.shift) : Vec3{};
    const double pose_tilt  = (spec.tilt  > 0.0) ? rng.sym() * spec.tilt : 0.0;
    const double ct = std::cos(pose_tilt);
    const double st = std::sin(pose_tilt);

    std::vector<Ball> out;
    out.reserve(15);
    for (int row = 0; row < 5; ++row) {
        for (int k = 0; k <= row; ++k) {
            // Exact lattice position, relative to the apex.
            double px = row * dx;
            double py = (static_cast<double>(k) - row * 0.5) * d;

            // Placement error, one draw per ball in the contract's own order.
            const Vec3 j = rng.disc(spec.jitter);
            px += j.x;
            py += j.y;

            // Pose: rotate the triangle about its apex -- which is what takes
            // the back row out of parallel with the foot rail -- then carry
            // the whole thing off the spot. Rigid, so no separation moves.
            const double rx = px * ct - py * st;
            const double ry = px * st + py * ct;

            out.push_back(Ball::at(kRack[row][k],
                                   table::foot_spot_x + rx + pose_shift.x,
                                   ry + pose_shift.y));
        }
    }
    return out;
}

Ball break_cue(double speed, double y) {
    Ball cue = Ball::at(0, table::head_spot_x, y);
    cue.v = Vec3{speed, 0.0, 0.0};
    return cue;
}

std::vector<Ball> break_table(double speed, double y, const RackSpec& spec) {
    std::vector<Ball> balls;
    balls.reserve(16);
    balls.push_back(break_cue(speed, y));
    for (const Ball& b : rack_8ball(spec)) balls.push_back(b);
    return balls;
}

}  // namespace slate::core
