/**
 * @file power.cc
 * @brief Computes Acme and inch buttress tolerance zones.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tolerance.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads::Detail {

namespace {
/**
 * @brief Rounds Acme dimensions on the handbook's ten-place input grid.
 * @param value Diameter in inches.
 * @return Diameter rounded to four decimal places, ties to even.
 */
double AcmeRound(double value) noexcept {
    const auto decimal = std::llround(RoundEven(value, 1.e10) * 1.e10);
    const auto q = decimal / 1000000, r = decimal % 1000000;
    return (q + (r > 500000 || (r == 500000 && q % 2 != 0))) / 10000.;
}

/**
 * @brief Finds the nearest positive integer root using the exact midpoint test.
 * @param num Numerator.
 * @param den Denominator.
 * @param cube Select a cubic root instead of a square root.
 * @return Rounded root of the positive fraction.
 */
int Root(std::int64_t num, int den, bool cube) noexcept {
    auto power = [&](std::int64_t x) { return x * x * (cube ? x : 1); };
    int  lo = 0, hi = 2048;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (power(mid) * den <= num) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const auto midpoint = power(2 * lo + 1) * den, target = power(2) * num;
    return lo + int(midpoint < target || (midpoint == target && lo % 2 != 0));
}

/**
 * @brief Applies the handbook's two increments and printed exceptions.
 * @param band Diameter band.
 * @param quarters Four times the thread count per inch.
 * @param k Class number.
 * @return Pitch tolerance in inches.
 */
double Increment(int band, int quarters, int k) noexcept {
    constexpr std::array                        bounds{8, 11, 16, 24, 40, 64, 96, 160, 256, 384};
    constexpr std::array<std::array<int, 4>, 7> kept{
        {{1, 1, 48, 104},
         {1, 1, 40, 111},
         {1, 4, 20, 160},
         {1, 8, 20, 197},
         {2, 8, 32, 115},
         {3, 1, 64, 42},
         {3, 7, 5, 135}}
    };
    for (auto [grade, index, tpi, value] : kept) {
        if (k == grade && band == index && quarters == tpi) {
            return value / 10000.;
        }
    }
    auto      a  = Root(8000000LL * (bounds[band] + bounds[band + 1]), 32, true);
    auto      b  = Root(1730 * 1730 * 4, quarters, false);
    const int up = k == 1 ? 3 : k == 2 ? 1 : 2, down = k == 1 ? 2 : k == 2 ? 1 : 3;
    return ((up * (a + b) + 5 * down) / (10 * down)) / 10000.;
}

/**
 * @brief Calculates buttress limits for an adequate wall.
 * @param d Diameter in inches.
 * @param quarters Four times the thread count.
 * @param grade Selected numeric class.
 * @return Native thread limits.
 */
Limits Buttress(double d, int quarters, Grade grade) noexcept {
    constexpr std::array ends{11, 16, 24, 40, 64, 96, 160, 256, 384};
    constexpr int        crests[3][9] = {
        {50, 50, 60, 60, 60, 80, 100, 110, 130},
        {40, 40, 50, 50, 50, 70,  80,  90, 100},
        {30, 30, 40, 50, 50, 60,  60,  70,  80}
    };
    const int    band = int(std::ranges::lower_bound(ends, d * 16.) - ends.begin());
    const int    k    = grade.name_.front() - '0';
    const double p = 4. / quarters, t = Increment(band, quarters, k),
                 g = Increment(band, quarters, 3);
    const double c = crests[k - 1][band] / 10000., h = .6 * p, root = .80803 * p;
    const auto   r = [](double x) { return std::trunc(x * 10000. + .5 + 1.e-9) / 10000.; };
    if (grade.side_ == Side::EXTERNAL) {
        return {
            grade.side_,
            {           r(d - g - c),               r(d - g)},
            {       r(d - h - g - t),           r(d - h - g)},
            {r(d - h - g - t - root), r(d - 1.32542 * p - g)}
        };
    }
    return {
        grade.side_,
        {r(d + .12542 * p), r(d - h + t + root)},
        {         r(d - h),        r(d - h + t)},
        {    r(d - 2. * h),   r(d - 2. * h + c)}
    };
}

/**
 * @brief Builds general and centralizing Acme diameters.
 * @param d Diameter in inches.
 * @param n Threads per inch.
 * @param grade Selected tolerance.
 * @param stub Select the shortened tooth.
 * @return Native thread limits.
 */
Limits Acme(double d, double n, Grade grade, bool stub) noexcept {
    constexpr std::array bounds{0,  3,  5,  7,  9,  11, 13, 15, 17, 19, 21, 23,
                                25, 30, 34, 38, 42, 46, 52, 60, 68, 76, 88};
    constexpr double     factors[5][5] = {
        {.030,  .006, .008, .0035, .0035},
        {.014, .0028, .006, .0015, .0035},
        {.010,  .002, .004,  .001,  .002},
        {.014, .0028, .008, .0015, .0035},
        {.010,  .002, .006,  .001,  .002}
    };
    const int k                        = grade.name_.front() - '0';
    const auto& [a, b, f, shaft, hole] = factors[k - 2];
    const auto   hi                    = std::ranges::lower_bound(bounds, 16. * d);
    const auto   r                     = AcmeRound;
    const double p = 1. / n, root = std::sqrt(d), exact = a * std::sqrt(p) + b * root,
                 tol       = r(exact);
    const double allowance = r(f * std::sqrt((*hi + *std::prev(hi)) / 32.));
    const double clear = n <= 10. ? .020 : .010, crest = std::max(.05 * p, .005);
    if (grade.name_[1] == 'G') {
        const double height = stub ? .3 : .5, e = r(d - height * p), minor = r(d - 2. * height * p);
        if (grade.side_ == Side::EXTERNAL) {
            return {
                grade.side_,
                {                                 r(d - crest),             r(d)},
                {                       r(e - allowance - tol), r(e - allowance)},
                {r(minor - clear - (stub ? tol : 1.5 * exact)), r(minor - clear)}
            };
        }
        return {
            grade.side_,
            {r(d + clear), r(d + clear + (stub ? tol : clear))},
            {           e,                          r(e + tol)},
            {       minor,                    r(minor + crest)}
        };
    }
    const double base = k >= 5 ? r(d - .025 * root) : d;
    if (grade.side_ == Side::INTERNAL) {
        const double major = r(base + r(.001 * root)), pitch = r(base - .5 * p),
                     minor = r(base - .9 * p);
        return {
            grade.side_,
            {major, r(major + r(hole * root))},
            {pitch,            r(pitch + tol)},
            {minor,       r(minor + r(crest))}
        };
    }
    const auto top = r(base - .5 * p - allowance), bottom = r(base - p - clear);
    auto       low = r(bottom - 1.5 * exact);
    constexpr std::array<std::array<int, 4>, 8> kept{
        {{56, 2, 2, 29314},
         {28, 4, 3, 14640},
         {56, 2, 3, 29574},
         {72, 2, 3, 39563},
         {72, 2, 4, 39631},
         {56, 2, 5, 29106},
         {72, 2, 5, 39033},
         {72, 2, 6, 39101}}
    };
    for (auto [size, tpi, no, value] : kept) {
        if (size == 16. * d && tpi == n && no == k) {
            low = value / 10000.;
        }
    }
    return {
        grade.side_, {r(base - r(shaft * root)), r(base)},
         {             r(top - tol),     top},
         {                      low,  bottom}
    };
}
}

/**
 * @brief Tests for an inch buttress diameter and preferred pitch within the handbook.
 * @param diameter Nominal size in inches.
 * @param turns Threads per inch.
 * @return True when assigned the three handbook classes.
 */
bool HandbookButtress(double diameter, double turns) noexcept {
    constexpr std::array allowed{80, 64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4};
    return diameter >= .5 && diameter <= 24. && std::ranges::count(allowed, turns * 4.);
}

/**
 * @brief Calculates power thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> PowerLimits(const Specification& thread, Grade grade) noexcept {
    if (!(thread.pitch_ > .025 && thread.pitch_ <= 2540.)) {
        return {};
    }
    const double d        = std::round(thread.major_ * 10000. / 25.4) / 10000.;
    const double turns    = std::round(2540. / thread.pitch_) / 100.;
    const int    quarters = int(std::round(4. * turns));
    if (thread.item_ == Item::BUTTRESS_INCH) {
        if (!(d >= .5 && d <= 24. && grade.name_.size() == 1 && grade.name_[0] >= '1' &&
              grade.name_[0] <= '3')) {
            return {};
        }
        if (!HandbookButtress(d, turns)) {
            return {};
        }
        return Buttress(d, quarters, grade);
    }
    const bool stub = thread.item_ == Item::STUB_ACME;
    if (!(d > 0. && d <= 5.5 && grade.name_.size() == 2 && grade.name_[0] >= '2' &&
          grade.name_[0] <= '6') ||
        (stub && grade.name_ != "2G") || (grade.name_[1] == 'C' && d < .5)) {
        return {};
    }
    return Acme(d, turns, grade, stub);
}

}
