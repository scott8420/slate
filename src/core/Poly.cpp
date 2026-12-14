#include "core/Poly.hpp"

#include <cmath>

namespace slate::core {

double Poly::eval(double t) const {
    double acc = 0.0;
    for (int i = degree; i >= 0; --i) acc = acc * t + c[i];
    return acc;
}

Poly Poly::derivative() const {
    Poly d;
    if (degree <= 0) { d.degree = 0; d.c[0] = 0.0; return d; }
    for (int i = 1; i <= degree; ++i) d.c[i - 1] = c[i] * static_cast<double>(i);
    d.degree = degree - 1;
    return d;
}

Poly Poly::trimmed() const {
    Poly p = *this;
    while (p.degree > 0 && p.c[p.degree] == 0.0) --p.degree;
    return p;
}

namespace {

// Close a bracket in which p changes sign. Pure bisection: it is the only
// method that terminates on every input without a single tolerance, and the
// cost -- around sixty Horner evaluations -- is nothing next to the pair
// enumeration that calls it. The loop ends when the midpoint stops being
// strictly between the endpoints, which is the floating-point definition of
// "there is no room left", not an epsilon someone chose.
double close_bracket(const Poly& p, double a, double b) {
    double fa = p.eval(a);
    for (int i = 0; i < 200; ++i) {
        const double m = 0.5 * (a + b);
        if (m <= a || m >= b) break;
        const double fm = p.eval(m);
        if (fm == 0.0) return m;
        if ((fa < 0.0) == (fm < 0.0)) { a = m; fa = fm; }
        else                          { b = m; }
    }
    return 0.5 * (a + b);
}

}  // namespace

int real_roots_in(const Poly& pin, double lo, double hi, double out[4]) {
    const Poly p = pin.trimmed();

    if (!(hi >= lo)) return 0;              // empty or NaN window
    if (p.degree == 0) return 0;            // a constant has no isolated roots
                                            // (the identically-zero case would
                                            // mean two balls sharing a
                                            // trajectory -- see Collision.cpp)
    if (p.degree == 1) {
        const double t = -p.c[0] / p.c[1];
        if (t >= lo && t <= hi) { out[0] = t; return 1; }
        return 0;
    }

    // The roots of p' are the only places p can turn around, so they cut the
    // window into intervals on which p is monotone. Recursion bottoms out at
    // the linear case above.
    double crit[4];
    const int nc = real_roots_in(p.derivative(), lo, hi, crit);

    double br[6];
    int    nb = 0;
    br[nb++] = lo;
    for (int i = 0; i < nc; ++i)
        if (crit[i] > lo && crit[i] < hi) br[nb++] = crit[i];
    br[nb++] = hi;

    int n = 0;
    for (int i = 0; i + 1 < nb; ++i) {
        const double a  = br[i];
        const double b  = br[i + 1];
        const double fa = p.eval(a);
        const double fb = p.eval(b);

        // An exact zero at the left endpoint is a root. Reported here and not
        // by the previous interval's right endpoint, so each shared breakpoint
        // is emitted exactly once.
        if (fa == 0.0 && n < 4) out[n++] = a;

        // Monotone on [a, b], so a sign change means exactly one crossing.
        if (fa * fb < 0.0 && n < 4) out[n++] = close_bracket(p, a, b);

        // The final right endpoint has no successor interval to claim it.
        if (i + 2 == nb && fb == 0.0 && n < 4) out[n++] = b;
    }
    return n;
}

}  // namespace slate::core
