/**
 * @file whitworth.cc
 * @brief Calculates the handbook BSW and BSF diameters.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tolerance.h"
#include "catalogue.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Calculates whitworth thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> WhitworthLimits(const Specification& thread, Grade grade) noexcept {
    Item        item{};
    const auto* row = Lookup(thread.name_, item);
    if (!row || item != thread.item_ || grade.name_.empty()) {
        return {};
    }
    const double d = row->major_;
    if (item == Item::WHITWORTH_BSW ? (d < .125 || d > 3.) : (d < .1875 || d > 1.5)) {
        return {};
    }
    const auto         eighths = std::llround(8. / row->pitch_);
    const double       p       = 8. / eighths;
    const std::int64_t size = std::llround(10000. * d), depth = Even(640327 * 8, 100 * eighths);
    const auto         center = size - depth, root = center - depth;
    const double       t = .002 * std::pow(d, 1. / 3.) + .003 * std::sqrt(d) + .005 * std::sqrt(p);
    const char         fit      = grade.name_.front();
    const double       adjusted = fit == 'c' ? 2. * t / 3. : fit == 'm' ? t : 1.5 * t;
    const auto         tol      = Even(std::llround(RoundEven(adjusted, 1.e12) * 1.e12), 100000000);
    Limits             out{grade.side_};
    if (grade.side_ == Side::EXTERNAL) {
        const auto allowance = fit == 'l' ? Even(283205 * 8, 1000 * eighths) : 0;
        out.pitch_           = {(center - allowance - tol) / 10000., (center - allowance) / 10000.};
        out.minor_[1]        = root / 10000.;
    } else {
        const int c   = eighths >= 208 ? 40 : eighths >= 176 ? 50 : 70;
        out.major_[0] = d;
        out.pitch_    = {center / 10000., (center + tol) / 10000.};
        out.minor_[1] = (root + Even(16000 + c * eighths, eighths)) / 10000.;
    }
    return out;
}

}
