/**
 * @file metric.cc
 * @brief Evaluates ISO 965 deviations, crest tolerances and pitch tolerances.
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
 * @brief Returns a recognised table pitch in hundredths of a millimetre.
 * @param p Pitch in millimetres.
 * @return Table key or zero for a rule-only pitch.
 */
int TablePitch(double p) noexcept {
    constexpr std::array table{20,  25,  30,  35,  40,  45,  50,  60,  70,  75,  80,  100, 125,
                               150, 175, 200, 250, 300, 350, 400, 450, 500, 550, 600, 800};
    const auto           q = int(std::round(p * 100.));
    return std::abs(q / 100. - p) < 1.e-9 && std::ranges::binary_search(table, q) ? q : 0;
}

/**
 * @brief Looks up a printed deviation or applies the ISO deviation rule.
 * @param p Axial pitch.
 * @param q Table pitch key.
 * @param position ISO position letter.
 * @return Signed deviation in micrometres.
 */
std::optional<double> Deviation(double p, int q, char position) noexcept {
    if (position == 'h' || position == 'H') {
        return 0.;
    }
    if (position == 'f') {
        if (!q || q < 35) {
            return {};
        }
        constexpr std::array<std::pair<int, int>, 9> kept{
            {{45, 35},
             {60, 36},
             {80, 38},
             {125, 42},
             {150, 45},
             {175, 48},
             {200, 52},
             {250, 58},
             {350, 70}}
        };
        for (auto [pitch, amount] : kept) {
            if (q == pitch) {
                return -amount;
            }
        }
        return -Preferred(30. + 11. * p, 0, true, true);
    }
    if (position == 'e') {
        if (q == 50) {
            return -50.;
        }
        if (q == 60) {
            return -53.;
        }
        if (q == 75) {
            return -56.;
        }
        if (q ? p < .5 : p < 1.) {
            return {};
        }
        return -Preferred(50. + 11. * p, 0, true, true);
    }
    const double deviation = q == 75    ? 22.
                             : q == 800 ? 100.
                                        : Preferred(15. + 11. * p, 0, true, true);
    return position == 'G' ? deviation : -deviation;
}

/**
 * @brief Checks the minimum pitch at which a grade applies.
 * @param inside Select the internal tolerance.
 * @param grade Crest or pitch grade.
 * @return Smallest pitch in millimetres.
 */
double From(bool inside, int grade) noexcept {
    if (grade >= 8) {
        return .80;
    }
    if (grade == 7) {
        return inside ? .50 : .35;
    }
    if (inside && grade == 6) {
        return .30;
    }
    if (inside && grade == 5) {
        return .25;
    }
    return 0.;
}

/**
 * @brief Extracts and validates pitch and crest grades.
 * @param grade ISO class selector.
 * @param mj True for the aerospace profile.
 * @param d Basic diameter.
 * @return Grades or a pair of zeros on failure.
 */
std::pair<int, int> Parse(Grade grade, bool mj, double d) noexcept {
    auto       name   = grade.name_;
    const bool inside = grade.side_ == Side::INTERNAL;
    if (mj && name != (inside ? (d <= 5. ? "4H6H" : "4H5H") : "4h6h")) {
        return {};
    }
    if (name.size() != 2 && name.size() != 4) {
        return {};
    }
    const int a = name[0] - '0', b = name.size() == 2 ? a : name[2] - '0';
    if (name.size() == 4 && (name[1] != name[3] || a == b)) {
        return {};
    }
    if (inside) {
        if ((name[1] != 'G' && name[1] != 'H') || a < 4 || a > 8 || b < 4 || b > 8) {
            return {};
        }
    } else if (name[1] < 'e' || name[1] > 'h' || a < 3 || a > 9 || (b != 4 && b != 6 && b != 8)) {
        return {};
    }
    return {a, b};
}
}

/**
 * @brief Calculates metric size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> MetricLimits(const Specification& thread, Grade grade) noexcept {
    const auto p = thread.pitch_, d = thread.major_;
    const bool mj = thread.item_ == Item::MJ, inside = grade.side_ == Side::INTERNAL;
    const auto [a, b] = Parse(grade, mj, d);
    if (!a || !(d > .99 && d <= 355. && p >= .2 - 1.e-9 && p <= 8. &&
                p >= std::max(From(inside, a), From(inside, b)) - 1.e-9)) {
        return {};
    }
    const int  q      = TablePitch(p);
    const auto offset = Deviation(p, q, grade.name_[1]);
    if (!offset) {
        return {};
    }
    constexpr std::array ends{.99, 1.4, 2.8, 5.6, 11.2, 22.4, 45., 90., 180., 355.};
    const auto           hi = std::ranges::lower_bound(ends, d);
    if (inside && a == 8 && q == 100 && *hi == 45.) {
        return {};
    }

    /* Table offsets adjust the R40 index, before printing the tolerance. */
    const auto band = std::sqrt(*hi * *std::prev(hi));
    int        ps   = 4 * (a - 6) + (inside ? 5 : 0);
    if ((*hi == 5.6 && q == 50) || (*hi == 90. && q == 500)) {
        --ps;
    }
    if (*hi == 355. && q == 300) {
        ++ps;
    }
    const double pitch = Preferred(90. * std::pow(p, .4) * std::pow(band, .1), ps, true, true);
    int          cs    = 4 * (b - 6);
    double       basis = 0.;
    if (inside) {
        basis = p < 1. ? 433. * p - 190. * std::pow(p, 1.22) : 230. * std::pow(p, .7);
        if (q == 25) {
            --cs;
        }
        if (q == 50 || q == 250) {
            ++cs;
        }
    } else {
        basis = 180. * std::pow(p, 2. / 3.) - 3.15 / std::sqrt(p);
        if (q == 75) {
            --cs;
        }
        if (q == 400 || (q == 800 && b == 8)) {
            ++cs;
        }
    }
    const double crest  = Preferred(basis, cs, true, true);
    const double center = d - .649519 * p, minor = d - (mj ? .974279 : 1.082532) * p;
    auto         r = [](double x) { return RoundEven(x, 1000.); };
    Limits       out{grade.side_};
    if (inside) {
        out.major_[0] = r(d + *offset / 1000.);
        out.pitch_    = {r(center + *offset / 1000.), r(center + (*offset + pitch) / 1000.)};
        out.minor_    = {r(minor + *offset / 1000.), r(minor + (*offset + crest) / 1000.)};
    } else {
        out.major_ = {r(d + (*offset - crest) / 1000.), r(d + *offset / 1000.)};
        out.pitch_ = {r(center + (*offset - pitch) / 1000.), r(center + *offset / 1000.)};
        if (mj) {
            out.minor_ = {r(center - pitch / 1000. - .565805 * p), r(center - .505181 * p)};
        } else {
            out.minor_[1] = r(minor + *offset / 1000.);
        }
    }
    return out;
}

}
