// Takes the place of the file of the same name in Detour: sines from the C library differ between systems, and the same
// game has to give the same result everywhere. These are of sums and products alone.
#ifndef DETOURMATH_H
#define DETOURMATH_H
#include <cmath>

inline float dtMathSinf(float x) {
    constexpr double turn = 6.283185307179586476925;
    double a = double(x) - turn * std::floor(double(x) / turn + 0.5);  // From -pi to pi, and by its symmetry
    if (a > turn / 4) a = turn / 2 - a;
    if (a < -turn / 4) a = -turn / 2 - a;                              // to a quarter of a turn on either side.
    const double s = a * a;
    return float(a * (1 + s * (-1. / 6 + s * (1. / 120 + s * (-1. / 5040 + s * (1. / 362880 + s * (-1. / 39916800 + s / 6227020800.)))))));
}
inline float dtMathCosf(float x) {
    constexpr double turn = 6.283185307179586476925;
    double a = double(x) - turn * std::floor(double(x) / turn + 0.5);
    const double sign = a > turn / 4 || a < -turn / 4 ? -1 : 1;
    if (sign < 0) a = a > 0 ? a - turn / 2 : a + turn / 2;
    const double s = a * a;
    return float(sign * (1 + s * (-1. / 2 + s * (1. / 24 + s * (-1. / 720 + s * (1. / 40320 + s * (-1. / 3628800 + s * (1. / 479001600 - s / 87178291200.))))))));
}
inline float dtMathAtan2f(float y, float x) {
    const double ax = std::fabs(double(x)), ay = std::fabs(double(y)), big = ax > ay ? ax : ay;
    if (big == 0) return 0;
    double t = (ax > ay ? ay : ax) / big;
    // Twice half the angle, until the series is short.
    int doubled = 1;
    for (; t > 0.1; doubled *= 2) t = t / (1 + std::sqrt(1 + t * t));
    const double s = t * t;
    double a = doubled * t * (1 - s * (1. / 3 - s * (1. / 5 - s * (1. / 7 - s * (1. / 9 - s / 11)))));
    if (ay > ax) a = 1.570796326794896619231 - a;
    if (x < 0) a = 3.141592653589793238463 - a;
    return float(y < 0 ? -a : a);
}
inline float dtMathFabsf(float x) { return std::fabs(x); }
inline float dtMathSqrtf(float x) { return std::sqrt(x); }
inline float dtMathFloorf(float x) { return std::floor(x); }
inline float dtMathCeilf(float x) { return std::ceil(x); }
inline bool dtMathIsfinite(float x) { return std::isfinite(x); }
#define cosf dtMathCosf  // For the few places that do not go through the above.
#define sinf dtMathSinf
#endif
