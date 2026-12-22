#include "long_double_math.hpp"
#include <cerrno>
#include <cmath>
#include <limits>

namespace dentaku::platform {
long double longDoubleLog(long double x) {
    // The esp-14.2.0_20260121 RV32 libm logl calls itself recursively. Do not
    // narrow the input to double: P4 long double has a 113-bit significand.
    if (std::isnan(x))
        return x;
    if (x == 0) {
        errno = ERANGE;
        return -std::numeric_limits<long double>::infinity();
    }
    if (x < 0) {
        errno = EDOM;
        return std::numeric_limits<long double>::quiet_NaN();
    }
    if (std::isinf(x))
        return x;
    int exponent = 0;
    // Exact binary scaling also covers subnormals, without frexpl/logl calls.
    while (x >= 0x1p256L) {
        x *= 0x1p-256L;
        exponent += 256;
    }
    while (x < 0x1p-256L) {
        x *= 0x1p256L;
        exponent -= 256;
    }
    while (x >= 2) {
        x *= 0.5L;
        ++exponent;
    }
    while (x < 1) {
        x *= 2;
        --exponent;
    }
    constexpr long double sqrt2 = 1.41421356237309504880168872420969807857L;
    constexpr long double ln2 = 0.69314718055994530941723212145817656808L;
    if (x > sqrt2) {
        x *= 0.5L;
        ++exponent;
    }
    // log(m)=2*atanh((m-1)/(m+1)). |z|<=0.171573 after reduction;
    // the truncation remainder after 80 terms is <1e-124, well below
    // binary128 roundoff. Stop earlier when additions no longer change sum.
    const long double z = (x - 1) / (x + 1), zz = z * z;
    long double term = z, sum = z;
    for (int k = 1; k < 80; ++k) {
        term *= zz;
        const long double next = sum + term / (2 * k + 1);
        if (next == sum)
            break;
        sum = next;
    }
    return exponent * ln2 + 2 * sum;
}
bool longDoubleLogSelfTest() {
    constexpr long double epsilon = std::numeric_limits<long double>::epsilon();
    const long double input[] = {2.L, 3.L, 10.L, .5L};
    const long double reference[] = {
        .69314718055994530941723212145817656808L, 1.09861228866810969139524523692252570465L,
        2.30258509299404568401799145468436420760L, -.69314718055994530941723212145817656808L};
    for (unsigned i = 0; i < 4; ++i) {
        const long double error = longDoubleLog(input[i]) - reference[i];
        const auto magnitude = reference[i] < 0 ? -reference[i] : reference[i];
        if (error > 8 * epsilon * magnitude || error < -8 * epsilon * magnitude)
            return false;
    }
    // A binary128 test below double resolution detects accidental narrowing.
    const long double tiny = std::numeric_limits<long double>::digits > 100 ? 0x1p-100L : 0x1p-30L;
    const long double expected = tiny - tiny * tiny / 2;
    const long double error = longDoubleLog(1 + tiny) - expected;
    return error <= 8 * epsilon * tiny && error >= -8 * epsilon * tiny;
}
}
extern "C" long double __wrap_logl(long double x) {
    return dentaku::platform::longDoubleLog(x);
}
