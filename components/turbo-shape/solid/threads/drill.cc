/**
 * @file drill.cc
 * @brief Computes tap drill diameters and handbook hole estimates.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drill.h"
#include "tolerance.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid::Threads {

namespace {
#include "stock.inc"

/**
 * @brief Scales a stock diameter using nearest-even rounding of the binary product.
 * @param inch Size in inches.
 * @return Published millimetres at four decimal places.
 */
double Written(double inch) noexcept {
    return Detail::RoundEven(inch * 25.4, 10000.);
}

/**
 * @brief Looks up an ISO drill by size code.
 * @param table Sorted stock table.
 * @param code Nominal size.
 * @return Diameter in hundredths of a millimetre, or zero.
 */
unsigned Stock(const auto& table, unsigned code) noexcept {
    auto it = std::ranges::lower_bound(table, code, {}, [](auto pair) { return pair[0]; });
    return it != std::end(table) && (*it)[0] == code ? (*it)[1] : 0;
}

/**
 * @brief Applies the ISO 2306 pitch rule in integer hundredths.
 * @param t Resolved metric size.
 * @return Rule diameter or zero if outside the grid.
 */
double Metric(const Specification& t) noexcept {
    const double d = std::round(t.major_ * 100.), p = std::round(t.pitch_ * 100.);
    if (!(p > 0. && d > p && std::abs(d / 100. - t.major_) < 1.e-9 &&
          std::abs(p / 100. - t.pitch_) < 1.e-9)) {
        return 0.;
    }
    const double rounded = p < 50. ? p : 10. * std::nearbyint(p / 10.);
    return d > rounded ? (d - rounded) / 100. : 0.;
}

/**
 * @brief Finds the rounded basic minor at the end of the useful length.
 * @param t Thread dimensions.
 * @return Fallback diameter in millimetres.
 */
double Minor(const Specification& t) noexcept {
    auto minor = t.item_ == Item::NPSH ? t.internal_.x : 2. * t.hole_.x;
    if (t.taper_ && t.length_) {
        minor = t.internal_.x - *t.taper_ * *t.length_;
    }
    return std::round(minor * 1000.) / 1000.;
}

/**
 * @brief Reads a handbook entry including exceptions printed in the standard.
 * @param row Size, half TPI count, stock diameter and class.
 * @return Drill with probable hole when tabulated.
 */
Drill Handbook(std::array<unsigned, 4> row) noexcept {
    const auto [size, halves, stock, group] = row;
    const double major = size / 10000., d = stock / 10000., height = 1.299038 / (halves * .5);
    const auto   percent = [&](double hole) {
        return int(std::round((major - hole) / height * 100.));
    };
    Drill out;
    out.diameter_ = Written(d);
    out.class_    = DrillClass(group);
    out.source_   = DrillSource::HANDBOOK;
    out.percent_  = percent(d);
    if (size == 1900 && halves == 48 && stock == 1540) {
        out.percent_ = 66;
    }
    if (size == 2160 && halves == 48 && stock == 1719) {
        out.percent_ = 82;
    }
    if (std::pair(size, halves) > std::pair(11250u, 32u) ||
        (group == 2 && ((size == 4375 && halves == 32 && stock == 3750) ||
                        (size == 5000 && halves == 24 && stock == 4219) ||
                        (size == 5625 && halves == 32 && stock == 5000)))) {
        return out;
    }
    const auto step =
        std::ranges::lower_bound(kOversize, stock, {}, [](auto pair) { return pair[0]; });
    if (step == std::end(kOversize)) {
        return out;
    }
    auto amount = (*step)[1];
    if (size == 8750 && halves == 32 && stock == 8125) {
        amount = 53;
    }
    if (size == 10000 && halves == 16 && (stock == 8594 || stock == 8750)) {
        amount = 59;
    }
    if (size == 11250 && halves == 14 && stock == 9688) {
        amount = 62;
    }
    out.oversize_     = amount / 10000.;
    out.hole_         = (stock + amount) / 10000.;
    out.hole_mm_      = Written(*out.hole_);
    out.hole_percent_ = size == 990 && halves == 96 && stock == 810 ? 60 : percent(*out.hole_);
    return out;
}

/**
 * @brief Visits matching rows without allocating an intermediate list.
 * @param t Resolved size.
 * @param emit Consumer called in stock order.
 */
void Visit(const Specification& t, auto emit) {
    using enum Item;
    if (!(t.major_ > 0. && t.major_ <= 10000. && t.pitch_ > 0. && t.pitch_ <= t.major_)) {
        return;
    }
    Drill out;
    switch (t.item_) {
    case CUSTOM:
        out.diameter_ = Minor(t);
        out.source_   = DrillSource::BASIC;
        break;
    case PG:
        out.diameter_ = std::floor((std::round(t.hole_.x * 200.) + 5.) / 10.) / 10.;
        out.source_   = DrillSource::PG;
        break;
    case ISO_METRIC_COARSE:
    case ISO_METRIC_FINE:   {
        const bool coarse = t.item_ == ISO_METRIC_COARSE;
        if (!t.listed_ || (coarse ? t.major_ > 56. : t.pitch_ < .35 || t.major_ > 52.)) {
            return;
        }
        out.diameter_ = Metric(t);
        if (out.diameter_ == 0.) {
            return;
        }
        out.source_ = coarse ? DrillSource::COARSE : DrillSource::FINE;
        out.percent_ =
            int(std::nearbyint((t.major_ - out.diameter_) / (1.299038 * t.pitch_) * 100.));
        out.marked_ = !coarse && t.major_ == 3.5 && t.pitch_ == .35;
        break;
    }
    case BSPP_G:
    case BSPT_R: {
        const bool g = t.item_ == BSPP_G;
        if (!g && t.name_.starts_with("Rc")) {
            return;
        }
        out.diameter_ = (g ? Stock(kG, t.pipe_size_) : Stock(kRp, t.pipe_size_)) / 100.;
        out.source_   = g ? DrillSource::G : DrillSource::RP;
        out.marked_   = !g && t.pipe_size_ == 32;
        break;
    }
    case UNC:
    case UNF:
    case UNEF:
    case UN_CONSTANT_PITCH:
    case UNS:               {
        if (!t.listed_ || t.pitch_ < .001) {
            return;
        }
        const auto size    = unsigned(std::round(t.major_ / 25.4 * 10000.)),
                   halves  = unsigned(std::round(50.8 / t.pitch_));
        const unsigned iso = t.item_ == UNC   ? Stock(kUnc, size)
                             : t.item_ == UNF ? Stock(kUnf, size)
                                              : 0;
        if (iso > 0) {
            out.diameter_ = iso / 100.;
            out.source_   = t.item_ == UNC ? DrillSource::UNC : DrillSource::UNF;
            out.marked_   = t.item_ == UNF && (size == 8750 || size == 13750);
            out.percent_  = int(std::nearbyint(
                (Written(size / 10000.) - out.diameter_) / (1.299038 * 25.4 / (halves * .5)) *
                100.));
            emit(out);
        }
        const auto key = std::pair(size, halves);
        auto       it  = std::ranges::lower_bound(
            kHandbook, key, {}, [](const auto& v) { return std::pair(v[0], v[1]); });
        for (; it != std::end(kHandbook) && (*it)[0] == size && (*it)[1] == halves; ++it) {
            emit(Handbook(*it));
        }
        return;
    }
    default: return;
    }
    if (out.diameter_ > 0.) {
        emit(out);
    }
}
}

/**
 * @brief Enumerates standard drills, preserving table and class order.
 * @param thread Resolved size.
 * @return Available stock sizes with millimetre diameters.
 */
std::vector<Drill> TapDrills(const Specification& thread) {
    std::vector<Drill> rows;
    Visit(thread, [&](const Drill& drill) { rows.push_back(drill); });
    return rows;
}

/**
 * @brief Chooses the nearest 75 percent handbook drill, ISO entry or rule fallback.
 * @param thread Resolved size.
 * @return Selected drill with its source, or no positive diameter.
 */
std::optional<Drill> DefaultDrill(const Specification& thread) noexcept {
    Drill best;
    int   closest = std::numeric_limits<int>::max();
    Visit(thread, [&](const Drill& drill) {
        if (drill.class_ == DrillClass::B1_AND_2 && drill.percent_) {
            const auto distance = std::abs(*drill.percent_ - 75);
            if (distance < closest) {
                best    = drill;
                closest = distance;
            }
        } else if (drill.class_ == DrillClass::ISO && best.diameter_ == 0.) {
            best = drill;
        }
    });
    if (best.diameter_ == 0. &&
        (thread.item_ == Item::ISO_METRIC_COARSE || thread.item_ == Item::ISO_METRIC_FINE ||
         thread.item_ == Item::CAMERA_FILTER)) {
        best.diameter_ = Metric(thread);
    }
    if (best.diameter_ == 0.) {
        best.diameter_ = Minor(thread);
    }
    if (!(best.diameter_ > 0. && std::isfinite(best.diameter_))) {
        return {};
    }
    return best;
}

/**
 * @brief Computes the preferred tapping diameter.
 * @param thread Resolved size.
 * @return Diameter in millimetres, if valid.
 */
std::optional<double> DefaultTapDrill(const Specification& thread) noexcept {
    if (auto d = DefaultDrill(thread)) {
        return d->diameter_;
    }
    return {};
}

/**
 * @brief Bounds the permitted tapping diameters.
 * @param thread Resolved size.
 * @param limits Optional internal class limits in displayed millimetres.
 * @return Ordered low and high diameters, or no admissible range.
 */
std::optional<glm::dvec2> TapDrillRange(
    const Specification& thread,
    const Limits*        limits) noexcept {
    if (limits && limits->side_ != Side::INTERNAL) {
        return {};
    }
    auto d = DefaultTapDrill(thread);
    if (!d) {
        return {};
    }
    if (!thread.taper_ && limits && limits->minor_[0] && limits->minor_[1]) {
        auto low = *limits->minor_[0], high = *limits->minor_[1];
        if (!(low > 0. && low <= high && std::isfinite(high))) {
            return {};
        }
        return glm::dvec2(low, high);
    }
    auto minor =
        thread.taper_ || thread.item_ == Item::NPSH ? thread.internal_.x : 2. * thread.hole_.x;
    return glm::dvec2(std::min(minor, *d), std::max(minor, *d));
}

}
