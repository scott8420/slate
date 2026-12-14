#include "core/Table.hpp"

namespace slate::core {

const std::vector<BoundaryEdge>& boundary() {
    // Built once, on first call. Twelve edges, counterclockwise from the head
    // end of the right rail, strictly alternating rail and mouth.
    //
    // The VERTICES are the only numbers typed in, and each is a table extent
    // adjusted by one of exactly two quantities: the corner setback (how far a
    // nose stops short of a corner, derived from the corner mouth) and half the
    // side mouth. Everything else in m3's geometry -- every normal, offset,
    // extent and jaw tip -- is computed from these twelve points, so there is
    // one place a pocket dimension can be wrong and it is Units.hpp.
    static const std::vector<BoundaryEdge> loop = [] {
        const double L = table::half_length;
        const double W = table::half_width;
        const double d = table::corner_setback();     // nose stops this short
        const double s = table::side_half_mouth;      // side jaw tip from centre

        const Vec3 v1 {-L + d, -W,     0.0};
        const Vec3 v2 {-s,     -W,     0.0};
        const Vec3 v3 { s,     -W,     0.0};
        const Vec3 v4 { L - d, -W,     0.0};
        const Vec3 v5 { L,     -W + d, 0.0};
        const Vec3 v6 { L,      W - d, 0.0};
        const Vec3 v7 { L - d,  W,     0.0};
        const Vec3 v8 { s,      W,     0.0};
        const Vec3 v9 {-s,      W,     0.0};
        const Vec3 v10{-L + d,  W,     0.0};
        const Vec3 v11{-L,      W - d, 0.0};
        const Vec3 v12{-L,     -W + d, 0.0};

        return std::vector<BoundaryEdge>{
            {v1,  v2,  true,  3},   // right rail, head half
            {v2,  v3,  false, 3},   //   side-right pocket
            {v3,  v4,  true,  3},   // right rail, foot half
            {v4,  v5,  false, 1},   //   foot-right corner pocket
            {v5,  v6,  true,  0},   // foot rail
            {v6,  v7,  false, 0},   //   foot-left corner pocket
            {v7,  v8,  true,  2},   // left rail, foot half
            {v8,  v9,  false, 2},   //   side-left pocket
            {v9,  v10, true,  2},   // left rail, head half
            {v10, v11, false, 4},   //   head-left corner pocket
            {v11, v12, true,  1},   // head rail
            {v12, v1,  false, 5},   //   head-right corner pocket
        };
    }();
    return loop;
}

const Table& wpa_table() {
    static const Table t = [] {
        Table out;
        out.rails   = cushions();
        out.pockets = pockets();
        return out;
    }();
    return t;
}

const Table& free_space() {
    static const Table nothing;
    return nothing;
}

}  // namespace slate::core
