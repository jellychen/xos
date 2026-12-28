/**
 * @file class-limits.cc
 * @brief Checks class applicability and converts native limits for use in geometry.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "class-limits.h"

#include "tolerance.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads {

namespace {
/**
 * @brief Checks ordering of limits within and between the three diameter zones.
 * @param limits Candidate in one unit.
 * @return True for finite, positive, non-overlapping diameter zones.
 */
bool Ordered(const Limits& limits) noexcept {
    double top = 0.;
    for (auto pair : {limits.minor_, limits.pitch_, limits.major_}) {
        if (!pair[0] && !pair[1]) {
            continue;
        }
        const auto lo = pair[0].value_or(pair[1].value_or(0.)), hi = pair[1].value_or(lo);
        if (!(lo > top && hi >= lo && std::isfinite(hi))) {
            return false;
        }
        top = hi;
    }
    return top > 0.;
}

/**
 * @brief Converts each present endpoint without filling unbounded limits.
 * @param values Original size intervals.
 * @param printed Round after multiplying by 25.4.
 * @return Converted size intervals.
 */
Limits Convert(const ClassLimits& values, bool printed) noexcept {
    auto result = values.native_;
    if (values.inch_) {
        for (auto pair : {&result.major_, &result.pitch_, &result.minor_}) {
            for (auto& x : *pair) {
                if (x) {
                    *x *= 25.4;
                    if (printed) {
                        *x = Detail::RoundEven(*x, 10000.);
                    }
                }
            }
        }
    }
    return result;
}

/**
 * @brief Returns possible class names before applying size restrictions.
 * @param t Nominal size.
 * @return Ordered class selectors with static label storage.
 */
std::span<const Grade> Candidates(const Specification& t) noexcept {
    constexpr auto         e = Side::EXTERNAL, i = Side::INTERNAL;
    static constexpr Grade metric[]{
        {  "4H", i},
        {  "5G", i},
        {  "5H", i},
        {  "6G", i},
        {  "6H", i},
        {  "7G", i},
        {  "7H", i},
        {  "8G", i},
        {  "8H", i},
        {"3h4h", e},
        {  "4g", e},
        {  "4h", e},
        {"5g4g", e},
        {"5g6g", e},
        {"5h4h", e},
        {"5h6h", e},
        {  "6e", e},
        {  "6f", e},
        {  "6g", e},
        {  "6h", e},
        {"7e6e", e},
        {"7g6g", e},
        {"7h6h", e},
        {  "8e", e},
        {  "8g", e},
        {"9e8e", e},
        {"9g8g", e}
    };
    static constexpr Grade mj[]{
        {"4h6h", e},
        {"4H6H", i},
        {"4H5H", i}
    };
    static constexpr Grade unified[]{
        {"1A", e},
        {"1B", i},
        {"2A", e},
        {"2B", i},
        {"3A", e},
        {"3B", i}
    };
    static constexpr Grade pipe[]{
        {"external", e},
        {"internal", i}
    };
    static constexpr Grade acme[]{
        {"2G", e},
        {"2G", i},
        {"3G", e},
        {"3G", i},
        {"4G", e},
        {"4G", i},
        {"2C", e},
        {"2C", i},
        {"3C", e},
        {"3C", i},
        {"4C", e},
        {"4C", i},
        {"5C", e},
        {"5C", i},
        {"6C", e},
        {"6C", i}
    };
    static constexpr Grade butt[]{
        {"1", e},
        {"1", i},
        {"2", e},
        {"2", i},
        {"3", e},
        {"3", i}
    };
    static constexpr Grade trapezoid[]{
        {"7H", i},
        {"7e", e},
        {"8e", e},
        {"8c", e},
        {"9c", e}
    };
    static constexpr Grade g[]{
        {"internal", i},
        {       "A", e},
        {       "B", e}
    };
    static constexpr Grade insert[]{
        {"2B", i},
        {"3B", i}
    };
    static constexpr Grade hose[]{
        {  "nipple", e},
        {"coupling", i}
    };
    static constexpr Grade whitworth[]{
        {   "close (class 3)", e},
        {   "close (class 3)", i},
        {  "medium (class 2)", e},
        {  "medium (class 2)", i},
        {"free (class 1 1/2)", e},
        {"free (class 1 1/2)", i},
        {   "loose (class 1)", e},
        {   "loose (class 1)", i}
    };
    switch (t.item_) {
    case Item::ISO_METRIC_COARSE:
    case Item::ISO_METRIC_FINE:
    case Item::CAMERA_FILTER:     return metric;
    case Item::MJ:                return mj;
    case Item::UNC:
    case Item::UNF:
    case Item::UNEF:
    case Item::UN_CONSTANT_PITCH:
    case Item::UNS:
    case Item::UNJ:               return unified;
    case Item::ACME:
    case Item::STUB_ACME:         return acme;
    case Item::TRAPEZOIDAL:       return trapezoid;
    case Item::BUTTRESS_INCH:     return butt;
    case Item::WHITWORTH_BSF:
    case Item::WHITWORTH_BSW:     return whitworth;
    case Item::STI_INCH:          return insert;
    case Item::BSPP_G:            return g;
    case Item::NPSH:              return hose;
    case Item::NPSM:              return std::span(unified).subspan(2, 2);
    case Item::NPSL:
    case Item::NPT:
    case Item::NPTF:              return pipe;
    case Item::BSPT_R:            return std::span(pipe).subspan(t.name_.starts_with("R ") ? 0 : 1, 1);
    default:                      return {};
    }
}

/**
 * @brief Checks that the class belongs to the set offered for modelling.
 * @param t Thread to model.
 * @param grade Class name and side.
 * @return True for a candidate before size filtering.
 */
bool Listed(const Specification& t, Grade grade) noexcept {
    const auto rows = Candidates(t);
    return std::ranges::find(rows, grade) != rows.end();
}
}

/**
 * @brief Converts limits to cutter dimensions without display rounding.
 * @return Diameter bounds in millimetres.
 */
Limits ClassLimits::Millimetres() const noexcept {
    return Convert(*this, false);
}

/**
 * @brief Converts inch limits to the four decimal places used in printed tables.
 * @return Published dimensions in millimetres.
 */
Limits ClassLimits::Published() const noexcept {
    return Convert(*this, true);
}

/**
 * @brief Lists supported classes in catalogue order.
 * @param thread Resolved designation.
 * @return Side and name of each available class.
 */
std::vector<Grade> Grades(const Specification& thread) {
    const auto         rows = Candidates(thread);
    std::vector<Grade> out;
    out.reserve(rows.size());
    const bool buttress =
        thread.item_ == Item::BUTTRESS_INCH && thread.pitch_ > 0. &&
        Detail::HandbookButtress(thread.major_ / 25.4, std::round(2540. / thread.pitch_) / 100.);
    for (auto grade : rows) {
        if (thread.taper_ || buttress || LimitsFor(thread, grade)) {
            out.push_back(grade);
        }
    }
    return out;
}

/**
 * @brief Evaluates one class in native units and millimetres.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Diameter limits, absent for unknown classes or gauge-only tapers.
 */
std::optional<ClassLimits> LimitsFor(const Specification& thread, Grade grade) noexcept {
    const auto* info = ItemInfo(thread.item_);
    if (!info || thread.taper_ || grade.side_ > Side::INTERNAL || grade.name_.empty()) {
        return {};
    }
    std::optional<Limits> native;
    switch (thread.item_) {
    case Item::ISO_METRIC_COARSE:
    case Item::ISO_METRIC_FINE:
    case Item::CAMERA_FILTER:
    case Item::MJ:
        if (!thread.listed_ && !Listed(thread, grade)) {
            return {};
        }
        native = Detail::MetricLimits(thread, grade);
        break;
    case Item::UNC:
    case Item::UNF:
    case Item::UNEF:
    case Item::UN_CONSTANT_PITCH:
    case Item::UNS:
    case Item::UNJ:               native = Detail::UnifiedLimits(thread, grade); break;
    case Item::TRAPEZOIDAL:
        if (!Listed(thread, grade)) {
            return {};
        }
        native = Detail::TrapezoidalLimits(thread, grade);
        break;
    case Item::ACME:
    case Item::STUB_ACME:
    case Item::BUTTRESS_INCH:
        if (!Listed(thread, grade)) {
            return {};
        }
        native = Detail::PowerLimits(thread, grade);
        break;
    case Item::BSPP_G:
    case Item::BSPT_R:
    case Item::NPSH:
    case Item::NPSM:
    case Item::NPSL:
        if (!Listed(thread, grade)) {
            return {};
        }
        native = Detail::PipeLimits(thread, grade);
        break;
    case Item::WHITWORTH_BSW:
    case Item::WHITWORTH_BSF:
        if (!Listed(thread, grade)) {
            return {};
        }
        native = Detail::WhitworthLimits(thread, grade);
        break;
    case Item::STI_INCH:
        if (!Listed(thread, grade)) {
            return {};
        }
        native = Detail::InsertLimits(thread, grade);
        break;
    default: return {};
    }
    if (!native || !Ordered(*native)) {
        return {};
    }
    ClassLimits result{*native, info->inch_};
    if (result.inch_ && !Ordered(result.Published())) {
        return {};
    }
    return result;
}

/**
 * @brief Places a polygonal cutter using unrounded class limits.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Valid cutter for an offered class, if any.
 */
std::optional<Groove> ModelledGroove(const Specification& thread, Grade grade) noexcept {
    if (!Listed(thread, grade)) {
        return {};
    }
    const auto made = LimitsFor(thread, grade);
    if (!made) {
        return {};
    }
    const auto bounds = made->Millimetres();
    return ModelledGroove(thread, grade.side_, &bounds);
}

/**
 * @brief Evaluates a tolerance-adjusted crest.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Crest diameter in millimetres for a valid cutter.
 */
std::optional<double> ModelledCrestDiameter(const Specification& thread, Grade grade) noexcept {
    if (auto groove = ModelledGroove(thread, grade)) {
        return 2. * groove->crest_;
    }
    return {};
}

/**
 * @brief Computes a tapped hole interval from the published limits.
 * @param thread Resolved designation.
 * @param grade Internal class.
 * @return Ordered diameters in millimetres or no eligible interval.
 */
std::optional<glm::dvec2> TapDrillRange(const Specification& thread, Grade grade) noexcept {
    if (grade.side_ != Side::INTERNAL) {
        return {};
    }
    if (thread.taper_ && Listed(thread, grade)) {
        return TapDrillRange(thread);
    }
    const auto made = LimitsFor(thread, grade);
    if (!made) {
        return {};
    }
    const auto bounds = made->Published();
    return TapDrillRange(thread, &bounds);
}

}
