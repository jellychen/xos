/**
 * @file dimensions.cc
 * @brief Converts basic diameters to straight and tapered axial sections.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "dimensions.h"

#include "catalogue.h"
#include "flank.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Threads::Detail {

namespace {
/**
 * @brief Returns the trapezoidal crest clearance.
 * @param pitch Pitch in millimetres.
 * @return Clearance in millimetres.
 */
double Clearance(double pitch) noexcept {
    if (pitch <= 1.5) {
        return .15;
    }
    if (pitch <= 5.) {
        return .25;
    }
    return pitch <= 12. ? .5 : 1.;
}

/**
 * @brief Converts the included angles of a custom form to individual flanks.
 * @param profile Custom tooth shape.
 * @param angle Included angle of a symmetric V in degrees.
 * @return Lower and upper angles in degrees.
 */
glm::dvec2 Flanks(Custom profile, double angle) noexcept {
    switch (profile) {
    case Custom::V:               return glm::dvec2(angle * .5);
    case Custom::TRAPEZOIDAL:     return {15., 15.};
    case Custom::ACME:            return {14.5, 14.5};
    case Custom::METRIC_BUTTRESS: return {3., 30.};
    case Custom::INCH_BUTTRESS:   return {7., 45.};
    case Custom::SQUARE:          return {};
    }
    return {};
}
}

/**
 * @brief Computes basic dimensions and the exact cutting section from a size row.
 * @param item Catalogue series.
 * @param row Native dimensions and supplementary standard data.
 * @param custom Custom profile, absent for a standard series.
 * @param angle Included angle of a custom V in degrees.
 * @param listed True for an original catalogue entry.
 * @return Specification in millimetres or no value for invalid geometry.
 */
std::optional<Specification>
Resolve(Item item, const Size& row, std::optional<Custom> custom, double angle, bool listed) {
    const auto* info = ItemInfo(item);
    if ((custom && *custom > Custom::SQUARE) || !info ||
        (item == Item::CUSTOM) != custom.has_value()) {
        return {};
    }
    const double unit = info->inch_ ? 25.4 : 1.;
    const double d = row.major_, p = row.pitch_;
    if (!(d > 0. && p > 0. && std::isfinite(d) && std::isfinite(p))) {
        return {};
    }
    const auto           x = Extra(row);
    constexpr std::array forms{
        Item::CUSTOM,
        Item::TRAPEZOIDAL,
        Item::ACME,
        Item::BUTTRESS_METRIC,
        Item::BUTTRESS_INCH,
        Item::SQUARE};
    const auto    kind = custom ? forms[std::size_t(*custom)] : item;
    Specification t;
    if (kind == Item::BSPT_R || kind == Item::BSPP_G) {
        t.pipe_size_ = static_cast<unsigned>(x[4]);
    }
    t.name_   = row.name_;
    t.item_   = item;
    t.listed_ = listed;
    t.major_  = d * unit;
    t.pitch_  = p * unit;
    t.angles_ = (custom ? Flanks(*custom, angle) : info->flanks_) * (std::numbers::pi / 180.);

    /*
     * Compute basic diameters before converting inches. Keep these radii separate
     * from the ideal flank intersections used for a polygonal cutter.
     */
    double pitch = 0., outside = 0., inside = 0., bore = d;
    switch (kind) {
    case Item::CUSTOM: {
        const double height = p / (2. * FlankTangent(t.angles_.x));
        pitch               = d - .75 * height;
        outside = inside = d - 1.25 * height;
        break;
    }
    case Item::ISO_METRIC_COARSE:
    case Item::ISO_METRIC_FINE:
    case Item::CAMERA_FILTER:
    case Item::UNC:
    case Item::UNF:
    case Item::UNEF:
    case Item::UN_CONSTANT_PITCH:
    case Item::UNS:
    case Item::MJ:
    case Item::UNJ:               {
        const bool j = kind == Item::MJ || kind == Item::UNJ;
        pitch        = d - .649519 * p;
        inside       = d - (j ? .974279 : 1.082532) * p;
        outside      = d - (j ? 1.154701 : 1.226869) * p;
        break;
    }
    case Item::ACME:
    case Item::STUB_ACME: {
        const double height = (kind == Item::ACME ? .5 : .3) * p;
        const double clear  = (25.4 / t.pitch_ <= 10. ? .020 : .010) * 25.4;
        pitch               = d - height;
        inside              = d - 2. * height;
        outside             = inside;
        if (custom) {
            outside -= clear;
            bore += clear;
        }
        break;
    }
    case Item::TRAPEZOIDAL: {
        const double clear = Clearance(p);
        pitch              = d - .5 * p;
        outside            = d - p - 2. * clear;
        inside             = d - p;
        bore               = d + 2. * clear;
        break;
    }
    case Item::BUTTRESS_METRIC:
        pitch   = d - .75 * p;
        outside = d - 2. * .86777 * p;
        inside  = d - 1.5 * p;
        break;
    case Item::BUTTRESS_INCH:
        pitch   = d - .6 * p;
        outside = d - 1.32542 * p;
        inside  = d - 2. * .6 * p;
        bore    = d + .12542 * p;
        break;
    case Item::SQUARE:
        pitch   = d - .5 * p;
        outside = inside = d - p;
        break;
    case Item::NPT:
    case Item::NPTF:
    case Item::NPSL:
    case Item::NPSM: {
        /* American pipe dimensions use the pitch diameter at the gauge plane. */
        const auto crest = (x[0] + x[1]) * unit, minor = (x[0] - x[1]) * unit;
        t.external_ = {crest, x[0] * unit, minor};
        t.internal_ = {minor, x[0] * unit, crest};
        t.shaft_ = t.hole_ = {.5 * minor, .5 * crest};
        if (kind == Item::NPT || kind == Item::NPTF) {
            t.taper_  = 1. / 16.;
            t.gauge_  = x[2] * unit;
            t.length_ = x[3] * unit;
        }
        return t;
    }
    case Item::NPSH:
        t.external_ = glm::dvec3(d, x[0], x[1]) * unit;
        t.internal_ = x[2] > 0. ? glm::dvec3(x[2], x[3], x[4]) * unit
                                : glm::dvec3(t.external_.z, t.external_.y, t.external_.x);
        t.shaft_ = t.hole_ = {x[1] * unit * .5, d * unit * .5};
        return t;
    case Item::BSPT_R:
        if (!t.name_.starts_with("Rp")) {
            t.taper_  = 1. / 16.;
            t.gauge_  = x[2];
            t.length_ = x[3];
        }
        [[fallthrough]];
    case Item::BSPP_G:
    case Item::PG:
    case Item::WHITWORTH_BSW:
    case Item::WHITWORTH_BSF:
    case Item::BA:
    case Item::KNUCKLE:
    case Item::STI_INCH:
    case Item::STI_METRIC:
        pitch   = x[0];
        inside  = x[1];
        outside = kind != Item::BSPT_R && x[2] > 0. ? x[2] : inside;
        bore    = kind == Item::KNUCKLE ? x[3] : d;
        break;
    }
    if (!(outside > 0. && inside > 0. && outside < pitch && inside < pitch && pitch < d &&
          bore >= d)) {
        return {};
    }
    t.shaft_    = {.5 * (outside * unit), .5 * t.major_};
    t.hole_     = {.5 * (inside * unit), .5 * (bore * unit)};
    t.external_ = glm::dvec3(d, pitch, outside) * unit;
    t.internal_ = glm::dvec3(inside, pitch, bore) * unit;
    if (custom) {
        return t;
    }
    if (kind == Item::ACME || kind == Item::STUB_ACME) {
        const auto clearance = (25.4 / t.pitch_ <= 10. ? .020 : .010) * 25.4;
        t.external_.z -= clearance;
        t.internal_.z += clearance;
    }
    if (info->profile_ == Profile::V) {
        const auto h       = t.pitch_ * std::sqrt(3.) / 2.;
        const bool rounded = kind == Item::MJ || kind == Item::UNJ;
        t.external_.y = t.internal_.y = t.major_ - 3. * h / 4.;
        t.internal_.x                 = t.major_ - (rounded ? 9. * h / 8. : 5. * h / 4.);
        t.external_.z                 = t.major_ - (rounded ? 4. * h / 3. : 5. * h / 4.);
    }
    return t;
}

}
