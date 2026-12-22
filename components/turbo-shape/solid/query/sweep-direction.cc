/**
 * @file sweep-direction.cc
 * @brief Selects a spatial wire sweep from the nearest target normals.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "face-index.h"

#include "solid/affine/orthogonal.h"
#include "solid/split/wire.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Samples the chain at the reference stride, always including the last point again.
 * @param faces Face numbers in tie-breaking order.
 * @param segments One checked spatial path.
 * @param given Optional explicit projection direction.
 * @return Sweep unit vector or no value when every normal is within one degree of tangency.
 */
std::optional<glm::dvec3> BodyQuery::SweepDirection(
    std::span<const std::size_t>   faces,
    std::span<const PlacedSegment> segments,
    std::optional<glm::dvec3>      given) const {
    if (!index_ || faces.empty() ||
        !Detail::CheckedWire({
            segments, {0., 0., 1.}
    })) {
        return {};
    }
    for (auto id : faces) {
        if (id >= index_->normals_.size()) {
            return {};
        }
    }
    const auto bounds = index_->body_.Bounds(1.e-9, false);
    if (!bounds) {
        return {};
    }

    /*
     * Chord sampling uses the retained selection scale. The stride caps
     * the number of probes at 64 plus the repeated final endpoint.
     */
    const auto pad    = glm::distance(bounds->first, bounds->second) + 1.;
    const auto reach  = std::max(1., glm::distance(bounds->first - pad, bounds->second + pad));
    const auto points = Detail::WireSamples(
        segments, std::max(index_->PickSize() * .01, 1.e-6), 1 + segments.size() * 512);
    if (points.empty()) {
        return {};
    }
    std::array<glm::dvec3, 65> normals;
    std::size_t                count  = 0;
    const auto                 stride = (points.size() + 63) / 64;
    const auto                 sample = [&](glm::dvec3 point) {
        double     best = std::numeric_limits<double>::infinity();
        glm::dvec3 nearest(0.);
        for (auto face : faces) {
            glm::dvec3 foot;
            if (index_->Exact(face)) {
                foot = index_->Foot(face, point);
            } else {
                const auto projected = FaceSurfaceClosest(face, point);
                if (!projected) {
                    continue;
                }
                foot = projected.point_;
            }
            const double distance = glm::distance(point, foot);
            if (!(distance <= reach && distance < best)) {
                continue;
            }
            const auto normal = OutwardNormal(face, foot, ZoneTolerance());
            if (normal && std::isfinite(glm::length(*normal))) {
                nearest = *normal;
                best    = distance;
            }
        }
        if (Detail::Unitize(nearest)) {
            normals[count++] = nearest;
        }
    };
    for (std::size_t i = 0; i < points.size(); i += stride) {
        sample(points[i]);
    }
    sample(points.back());

    /*
     * A given direction can be used when no face was reached. With samples,
     * at least one local normal must have a sufficient axial component.
     */
    glm::dvec3 direction = given.value_or(glm::dvec3(0.));
    if (!given) {
        for (std::size_t i = 0; i < count; ++i) {
            direction += normals[i];
        }
    }
    if (!Detail::Unitize(direction)) {
        return {};
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (std::abs(glm::dot(normals[i], direction)) >= .017452406437283512) {
            return direction;
        }
    }
    return count ? std::nullopt : std::optional(direction);
}

}
