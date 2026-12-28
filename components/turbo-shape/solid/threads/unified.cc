/**
 * @file unified.cc
 * @brief Calculates Unified and UNJ tolerance zones with exact decimal steps.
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

namespace {

/**
 * @brief Rounds first to twelve decimal places and then onto a coarser grid.
 * @param x Inch dimension.
 * @param divisor Number of trillionths in one output unit.
 * @return Quantized integer units.
 */
std::int64_t Quantize(double x, std::int64_t divisor = 100000000) noexcept {
    return Even(std::llround(RoundEven(x, 1.e12) * 1.e12), divisor);
}

/**
 * @brief Selects the basic diameter for a nine-pitch engagement.
 * @param d Diameter in inches.
 * @return Representative diameter for the enclosing interval.
 */
double Basis(double d) noexcept {
    constexpr std::array<std::pair<double, double>, 23> table{
        {{.0781, .0625}, {.1094, .09375}, {.1562, .125}, {.2188, .1875}, {.3125, .25},
         {.4375, .375},  {.5625, .5},     {.6875, .625}, {.875, .75},    {1.125, 1.},
         {1.375, 1.25},  {1.625, 1.5},    {1.875, 1.75}, {2.25, 2.},     {2.75, 2.5},
         {3.25, 3.},     {3.75, 3.5},     {4.5, 4.},     {5.5, 5.},      {7., 6.},
         {9., 8.},       {11., 10.},      {13., 12.}}
    };
    for (auto [top, value] : table) {
        if (d <= top + 1.e-9 && d > .047) {
            return value;
        }
    }
    return d;
}

/**
 * @brief Selects the one-diameter or nine-pitch basis before grade scaling.
 * @param t Listed thread.
 * @param d Major diameter in inches.
 * @param n Threads per inch.
 * @return Class 2A tolerance in millionths of an inch.
 */
std::int64_t BaseTolerance(const Specification& t, double d, double n) noexcept {
    const bool full = t.item_ == Item::UNC || t.item_ == Item::UNF ||
                      (t.item_ == Item::UN_CONSTANT_PITCH && n <= 8.) ||
                      (t.item_ == Item::UNJ &&
                       (t.name_.ends_with("UNJC") || t.name_.ends_with("UNJF") || n == 8.)) ||
                      (d == 1. && n == 14.);
    const double dd = full ? d : Basis(d), length = full ? d : 9. / n;
    return Quantize(.0015 * std::pow(dd, 1. / 3.), 1000000) +
           Quantize(.0015 * std::sqrt(length), 1000000) +
           Quantize(.015 * std::pow(1. / n, 2. / 3.), 1000000);
}

/**
 * @brief Calculates minor diameter tolerance for an internal Unified thread.
 * @param d Diameter in inches.
 * @param n Threads per inch.
 * @param grade Numeric grade.
 * @param j True for UNJ.
 * @return Tolerance in inches.
 */
double MinorZone(double d, double n, int grade, bool j) noexcept {
    const double p = 1. / n, small = .05 * std::pow(p, 2. / 3.) + .03 * p / d - .002;
    if (j) {
        return n <= 12. ? .120 * p : std::clamp(small, .135315 * p, .259809 * p);
    }
    if (grade < 3) {
        const auto low = .25 * p - .4 * p * p;
        return d < .25 ? std::max(std::min(small, .394 * p), low) : n < 4. ? .15 * p : low;
    }
    return std::max(std::min(small, .394 * p), n >= 13. ? .23 * p - 1.5 * p * p : .120 * p);
}

/**
 * @brief Evaluates the six UNJ diameter limits from the rounded Table I columns.
 * @param size Basic diameter in ten-thousandths.
 * @param halves Twice the thread count per inch.
 * @param grade Selected class.
 * @param tol Pitch tolerance in ten-thousandths.
 * @return Native diameter limits.
 */
Limits Aerospace(std::int64_t size, std::int64_t halves, Grade grade, std::int64_t tol) noexcept {
    const double d = size / 10000., n = halves * .5;
    const auto   center = Even(size * 100 - Even(2 * 649519, halves), 100);
    Limits       out{grade.side_};
    if (grade.side_ == Side::EXTERNAL) {
        auto low           = center - tol;
        out.major_         = {(size - Quantize(.060 * std::pow(1. / n, 2. / 3.))) / 10000., d};
        const auto rootMin = Even(10 * low - Even(2 * 56580, halves), 10);
        const auto rootMax = Even(10 * center - Even(2 * 50518, halves), 10);
        /* Retain the handbook pitch exceptions only after constructing the roots. */
        if (size == 17500 && n == 8.) {
            low = 16632;
        }
        if (size == 9375 && n == 12.) {
            low = 8793;
        }
        if (size == 21250 && n == 16.) {
            low = 20803;
        }
        if (size == 22500 && n == 16.) {
            low = 22053;
        }
        out.pitch_ = {low / 10000., center / 10000.};
        out.minor_ = {rootMin / 10000., rootMax / 10000.};
    } else {
        const auto minor = (size * 10 - Even(2 * 97428, halves) + 9) / 10;
        const auto high =
            Even(minor * 100000000 + Quantize(MinorZone(d, n, 3, true), 1), 100000000);
        out.major_[0] = d;
        out.pitch_    = {center / 10000., (center + tol) / 10000.};
        out.minor_    = {minor / 10000., high / 10000.};
        if (size == 3125 && n == 32.) {
            out.minor_ = {.282, .288};
        }
        if (size == 3750 && n == 24.) {
            out.minor_[1] = .3418;
        }
    }
    return out;
}
}

/**
 * @brief Calculates unified size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> UnifiedLimits(const Specification& thread, Grade grade) noexcept {
    const auto item = thread.item_;
    if ((!thread.listed_ && item != Item::UNS) ||
        !(thread.major_ > 0. && thread.major_ <= 25400. && thread.pitch_ >= .0254 &&
          thread.pitch_ <= 2540.)) {
        return {};
    }
    const auto size   = std::llround(thread.major_ / 25.4 * 10000.),
               halves = std::llround(50.8 / thread.pitch_);
    const double d = size / 10000., n = std::round(2540. / thread.pitch_) / 100., p = 1. / n;
    const bool   inside = grade.side_ == Side::INTERNAL;
    if (grade.name_.size() != 2 || grade.name_[1] != (inside ? 'B' : 'A')) {
        return {};
    }
    const int k = grade.name_.front() - '0';
    if (k < 1 || k > 3 || (k == 1 && ((item != Item::UNC && item != Item::UNF) || d < .25)) ||
        (item == Item::UNJ && k != 3)) {
        return {};
    }
    const auto           base = BaseTolerance(thread, d, n);
    constexpr std::array factors{1500, 1950, 1000, 1300, 750, 975};
    auto                 tol = Even(base * factors[2 * (k - 1) + int(inside)], 100000);
    if (item == Item::UNJ) {
        return Aerospace(size, halves, grade, tol);
    }

    const auto center = Quantize(d - .649519 * p);
    Limits     out{grade.side_};
    if (!thread.listed_) {
        const auto low       = Quantize(d - 1.082532 * p);
        const auto majorRoot = Even(size * 100000000 - Quantize(1.226869 * p, 1), 100000000);
        if (majorRoot > (size >= 1380 ? Even(low, 10) * 10 : low)) {
            return {};
        }
    }
    if (!inside) {
        auto allowance = k == 3 ? 0 : Even(base * 3, 1000);
        if (k < 3 && item == Item::UNC && size == 6250 && n == 11.) {
            allowance = 16;
        }
        if (k == 2 && item == Item::UN_CONSTANT_PITCH && n == 16. &&
            (size == 8125 || size == 8750)) {
            tol = 49;
        }
        const auto top = size - allowance;
        out.major_     = {
            (top - Quantize((k == 1 ? .090 : .060) * std::pow(p, 2. / 3.))) / 10000., top / 10000.};
        out.pitch_    = {(center - allowance - tol) / 10000., (center - allowance) / 10000.};
        out.minor_[1] = Even(top * 100000000 - Quantize(1.226869 * p, 1), 100000000) / 10000.;
        if (k == 3 && item == Item::UNS && size == 21875 && n == 16.) {
            out.pitch_[0] = 2.1428;
        }
    } else {
        auto low = Quantize(d - 1.082532 * p), high = low + Quantize(MinorZone(d, n, k, false));
        if (size >= 1380) {
            low = Even(low, 10) * 10;
            if (k < 3) {
                high = Even(high, 10) * 10;
            }
        }
        out.major_[0] = d;
        out.pitch_    = {center / 10000., (center + tol) / 10000.};
        out.minor_    = {low / 10000., high / 10000.};
        if (k == 2 && item == Item::UNS && size == 1900 && n == 36.) {
            out.minor_[1] = .166;
        }
        if (k == 2 && item == Item::UNEF && size == 15000 && n == 18.) {
            out.minor_[1] = 1.452;
        }
        if (k == 2 && item == Item::UN_CONSTANT_PITCH && size == 23750 && n == 6.) {
            out.minor_[1] = 2.226;
        }
    }
    return out;
}

/**
 * @brief Calculates insert thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> InsertLimits(const Specification& thread, Grade grade) noexcept {
    Item        owner{};
    const auto* row = Lookup(thread.name_, owner);
    if (!row || owner != Item::STI_INCH || grade.side_ != Side::INTERNAL) {
        return {};
    }
    const double  d = Extra(*row)[4], n = std::round(2. / row->pitch_) * .5, p = 1. / n;
    Specification screw;
    screw.item_ = Item::UNS;
    for (auto item : {Item::UNC, Item::UNF, Item::UNEF, Item::UN_CONSTANT_PITCH}) {
        if (SizeOf(item, d * 25.4, p * 25.4)) {
            screw.item_ = item;
            break;
        }
    }
    const bool   second = grade.name_ == "2B";
    const auto   tol    = Even(BaseTolerance(screw, d, n) * (second ? 1300 : 975), 100000) / 10000.;
    const auto   r      = [](double x) { return std::trunc(x * 10000. + .5 + 1.e-9) / 10000.; };
    const double pitch = r(r(d - .649519 * p) + 1.299038 * p), minor = r(pitch - .433013 * p);
    const double top      = r(pitch + tol - (n >= 36. ? .0008 : n >= 32. ? .0009 : .001));
    const double target   = d + 1.299038 * p;
    const auto   below    = std::clamp(std::floor(target * 16.), 4., 96.);
    double       nearest  = below / 16.;
    const auto   consider = [&](double v) {
        if (std::abs(v - target) < std::abs(nearest - target) ||
            (std::abs(v - target) == std::abs(nearest - target) && v < nearest)) {
            nearest = v;
        }
    };
    if (below < 96.) {
        consider((below + 1.) / 16.);
    }
    for (int number : {0, 1, 2, 3, 4, 5, 6, 8, 10, 12}) {
        consider((600 + 130 * number) / 10000.);
    }
    auto zone = MinorZone(nearest, n, 3, false);
    if (second && nearest >= .25) {
        zone = n == 12. ? .018 : n == 7. ? .0275 : .25 * p - .4 * p * p;
    }
    Limits out{
        grade.side_,
        {r(pitch + .649519 * p), r(top + .793857 * p)},
        {                 pitch,                  top},
        {                 minor,      r(minor + zone)}
    };
    if (d == .164 && n == 36.) {
        out.major_[1] = second ? .2069 : .206;
    }
    if (d == .25 && n == 20.) {
        out.minor_[0] = .2609;
        if (!second) {
            out.major_[1] = .3249;
        }
    }
    if (d == .25 && n == 28. && !second) {
        out.major_[1] = .3039;
    }
    if (d == .875 && n == 9. && !second) {
        out.minor_[1] = .9119;
    }
    if (d == 1.375 && n == 6. && second) {
        out.major_[1] = 1.6248;
    }
    return out;
}
}
