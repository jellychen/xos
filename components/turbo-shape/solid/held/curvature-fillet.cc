/**
 * @file curvature-fillet.cc
 * @brief Resolves picks and commits curvature-continuous and two-distance edge blends.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/blend/curvature-section.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Resolves one immutable edge selection for both normal section laws.
 * @param body Original solid.
 * @param picks Model-space points near the intended edges.
 * @param law Dimensions shared by all selected edges.
 * @return Inspected body when every trim and surface was accepted.
 */
std::optional<HeldBody>
RoundSections(const Body& body, std::span<const glm::dvec3> picks, EdgeBlend law) {
    if (!body || picks.empty() || picks.size() > body.Shell().edges_.size() ||
        !(law.size_ > 1.e-6 && law.size_ < 1.e6) || WorkScope::Cancelled()) {
        return {};
    }
    const auto bounds = body.Bounds();
    if (!bounds) {
        return {};
    }
    const double           reach = .05 * glm::length(bounds->second - bounds->first) + 1.e-3;
    std::vector<EdgeBlend> edits;
    edits.reserve(picks.size());
    for (const auto p : picks) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
            WorkScope::Cancelled()) {
            return {};
        }
        const auto hit = NearestEdge(body, p);
        if (!hit || !(hit->distance_ <= reach)) {
            return {};
        }
        law.edge_ = hit->edge_;
        edits.push_back(law);
    }
    return HeldKernel::Hold(Detail::CurvatureBlend(body, edits));
}
}

/**
 * @brief Rounds independent straight edges with curvature continuity on planar sides.
 * @param body Immutable planar solid with square end cuts.
 * @param picks Model-space points near visible edges.
 * @param radius Rolling radius fixing the two contact rails.
 * @return Inspected native body or no value for an invalid or unsupported selection.
 */
std::optional<HeldBody>
HeldKernel::FilletG2(const HeldBody& body, std::span<const glm::dvec3> picks, double radius) {
    return RoundSections(body.Native(), picks, {0, BlendKind::ROUND, radius});
}

/**
 * @brief Builds tangent conic sections at two independent contact distances.
 * @param body Immutable planar solid with square end cuts.
 * @param picks Model-space points near independent straight edges.
 * @param distances Positive setbacks, starting on the more upward facing side.
 * @param flip Swap the two sides.
 * @return Inspected native body or no value for an invalid or unsupported selection.
 */
std::optional<HeldBody> HeldKernel::FilletTwoDistances(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    glm::dvec2                  distances,
    bool                        flip) {
    if (!(distances.y > 1.e-6 && distances.y < 1.e6)) {
        return {};
    }
    return RoundSections(
        body.Native(), picks, {0, BlendKind::DISTANCES, distances.x, distances.y, flip});
}

}
