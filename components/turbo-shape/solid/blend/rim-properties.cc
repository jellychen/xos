/**
 * @file rim-properties.cc
 * @brief Accumulates all zero-thickness face integrals of the trimmed cylinder.
 * @details Adapted from NVIDIA USD BRep SmBrep.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim-properties.h"

#include "rim-face.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {

/**
 * @brief Divides the three integrated first moments in the common frame.
 * @return Finite centroid if the total volume is positive.
 */
std::optional<glm::dvec3> RimProperties::Centroid() const noexcept {
    if (!(total_.volume_ > 0. && std::isfinite(total_.volume_))) {
        return {};
    }
    const auto p = total_.moments_[4] / total_.volume_;
    if (!Detail::Finite(p)) {
        return {};
    }
    return p;
}

/**
 * @brief Uses one error scale and a common origin across the complete face list.
 * @param radius Initial cylinder radius.
 * @param height Stock height.
 * @param lower Lower setback.
 * @param upper Upper setback.
 * @param estimatedArea Explicit scale or zero to derive it from the stock dimensions.
 * @return Complete signed result, absent if any face fails.
 */
std::optional<RimProperties> RimProperties::Compute(
    double radius,
    double height,
    double lower,
    double upper,
    double estimatedArea) {
    if (estimatedArea == 0.) {
        const double side = std::max(2. * radius, height);
        estimatedArea     = side * side / 100.;
    }
    if (!(estimatedArea > 0. && std::isfinite(estimatedArea))) {
        return {};
    }
    const auto faces = Detail::RimFace::Build(radius, height, lower, upper);
    return faces ? Detail::MeasureRims(*faces, estimatedArea) : std::nullopt;
}

/**
 * @brief Sums the original trimmed faces in the same order used for the final shell.
 * @param faces Complete ordered supports with directed UV loops.
 * @param estimatedArea Area scale for quadrature.
 * @return Finite properties with positive signed volume.
 */
std::optional<RimProperties> Detail::MeasureRims(
    std::span<const RimFace> faces,
    double                   estimatedArea) {
    RimProperties result;
    result.faces_.reserve(faces.size());
    for (const auto& face : faces) {
        const auto part = FaceIntegrals::Compute(face.surface_, face.loop_, 0., estimatedArea);
        if (!part) {
            return {};
        }
        result.faces_.push_back(*part);
        result.total_.area_ += part->area_;
        result.total_.volume_ += part->volume_;
        for (std::size_t i = 0; i < part->moments_.size(); ++i) {
            result.total_.moments_[i] += part->moments_[i];
        }
    }
    if (!result.Centroid() || !std::isfinite(result.total_.area_) ||
        !std::ranges::all_of(
            result.total_.moments_, [](const auto& m) { return Detail::Finite(m); })) {
        return {};
    }
    return result;
}

}
