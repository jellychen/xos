/**
 * @file knife-preview.cc
 * @brief Keeps each preview independent while sharing only indexed source geometry.
 */

#include "knife-preview.h"

#include "knife-plan.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains the search index and source coordinates for repeated strokes.
 * @param source Mesh to retain through copy-on-write storage.
 */
KnifePreview::KnifePreview(const Mesh& source) {
    auto index = std::make_shared<Surface::Detail::ContactIndex>();
    if (Detail::PrepareCut(source, *index)) {
        index_ = std::move(index);
    }
}

/**
 * @brief Rejects stale geometry and property-only changes as well as failed preparations.
 * @param mesh Current live mesh.
 * @return True for an exact version match.
 */
bool KnifePreview::IsCurrent(const Mesh& mesh) const noexcept {
    return index_ && mesh.SharesStateWith(*index_->source_);
}

/**
 * @brief Evaluates a surface path against the retained version.
 * @param path Points on the surface.
 * @param closed Connect the two ends.
 * @return Independently verified branch or null.
 */
std::shared_ptr<Mesh> KnifePreview::Cut(std::span<const glm::vec3> path, bool closed) const {
    return index_ ? Detail::Stroke(*index_, path, {}, nullptr, {closed, true}) : nullptr;
}

/**
 * @brief Evaluates a projected stroke without rebuilding the source hierarchy.
 * @param path Source polyline.
 * @param direction View direction in object space.
 * @param options Closure and depth policy.
 * @return Independent result or null.
 */
std::shared_ptr<Mesh> KnifePreview::Project(
    std::span<const glm::vec3> path,
    glm::vec3                  direction,
    KnifeOptions               options) const {
    const glm::dvec3 ray(direction);
    const double     length = glm::length(ray);
    return index_ && length > 0 && std::isfinite(length)
               ? Detail::Stroke(*index_, path, ray / length, nullptr, options)
               : nullptr;
}

/**
 * @brief Evaluates the perspective wire using the original eye position.
 * @param path Source polyline.
 * @param eye Projection center.
 * @param options Closure and depth policy.
 * @return Independent result or null.
 */
std::shared_ptr<Mesh> KnifePreview::ProjectFrom(
    std::span<const glm::vec3> path,
    glm::dvec3                 eye,
    KnifeOptions               options) const {
    return index_ ? Detail::Stroke(*index_, path, {}, &eye, options) : nullptr;
}

/**
 * @brief Evaluates the requested half-space or a connected plane seam.
 * @param point Plane point.
 * @param normal Plane normal.
 * @param keep Requested half-space, or both sides.
 * @param tolerance On-plane distance in model units.
 * @return Independent result or null.
 */
std::shared_ptr<Mesh>
KnifePreview::Bisect(glm::dvec3 point, glm::dvec3 normal, KnifeSide keep, double tolerance) const {
    PlaneCutStatus status;
    return index_ ? Detail::Section(
                        *index_->source_, index_.get(), point, normal, keep, tolerance, status)
                  : nullptr;
}

}
