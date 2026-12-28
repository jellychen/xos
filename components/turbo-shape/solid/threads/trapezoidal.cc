/**
 * @file trapezoidal.cc
 * @brief Computes ISO 2903 limits in integer micrometres.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tolerance.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Calculates trapezoidal thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> TrapezoidalLimits(const Specification& thread, Grade grade) noexcept {
    constexpr std::array ends{5.6, 11.2, 22.4, 45., 90., 180., 355.};
    constexpr int        cells[6][11] = {
        {15, 20, 30},
        {20, 30, 40, 50, 80},
        {30, 50, 60, 70, 80, 100, 120},
        {30, 40, 80, 90, 100, 120, 140, 160, 180},
        {40, 60, 80, 120, 140, 160, 180, 200, 220, 240, 280},
        {40, 80, 120, 180, 200, 220, 240, 320, 360, 400, 440}
    };
    const double d = thread.major_, p = thread.pitch_;
    if (!(d >= 8. && d <= 300. && p >= 1.5 && p <= 44.) || grade.name_.size() != 2) {
        return {};
    }
    const int  k      = grade.name_.front() - '0';
    const bool inside = grade.side_ == Side::INTERNAL, c = grade.name_[1] == 'c';
    const auto band = std::ranges::lower_bound(ends, d) - ends.begin() - 1;
    if (!std::ranges::count(cells[band], p * 10.) || (band >= 3 && k != 7) ||
        (k == 9 && d > 100.) || (inside && band == 5 && (p == 22. || p >= 40.))) {
        return {};
    }
    const int size = int(std::round(d * 1000.)), lead = int(p * 1000.);
    if (std::abs(size / 1000. - d) > 1.e-9) {
        return {};
    }
    const int  gap  = p <= 1.5 ? 300 : p <= 5. ? 500 : p <= 12. ? 1000 : 2000;
    const auto step = [](double v, int shift = 0) {
        return int(Preferred(v, shift, false, false));
    };
    const auto basis = 90. * std::pow(p, .4) * std::pow(std::sqrt(ends[band] * ends[band + 1]), .1);
    auto       width = step(basis, 4 * (k - 6) + (inside ? 5 : 0));
    if (k == 9 && band == 1 && p == 4.) {
        width = 400;
    }
    if (k == 9 && band == 2 && p == 12.) {
        width = 710;
    }
    if (k == 7 && band == 3 && p == 18.) {
        width = inside ? 750 : 560;
    }
    const auto mm = [](int v) { return v / 1000.; };
    if (inside) {
        const int minor = p == 12. ? 800 : step(.63 * 230. * std::pow(p, .7));
        return Limits{
            grade.side_,
            {     mm(size + gap),                          {}},
            {mm(size - lead / 2), mm(size - lead / 2 + width)},
            {    mm(size - lead),     mm(size - lead + minor)}
        };
    }
    const double e      = p <= 6. ? 50. + 11. * p : 47.5 * std::sqrt(p);
    const int    offset = c ? (p == 1.5 ? 140 : p == 2. ? 150 : step(2. * e)) : step(e);
    const int    crest =
        p == 4. ? 300 : step(.63 * (180. * std::pow(p, 2. / 3.) - 3.15 / std::sqrt(p)));
    const int root =
        (5 * width + (width == 170 || width == 250 || width == 630 ? 0 : 2)) / 4 + offset;
    const int top = size - lead / 2 - offset, bottom = size - lead - gap;
    return Limits{
        grade.side_,
        { mm(size - crest),          d},
        {  mm(top - width),    mm(top)},
        {mm(bottom - root), mm(bottom)}
    };
}

}
