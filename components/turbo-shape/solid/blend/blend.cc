/**
 * @file blend.cc
 * @brief Dispatches complete edge selections and validates their normal sections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "blend.h"
#include "section.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {
namespace Detail {

/**
 * @brief Solves the normal section triangle for two setbacks and an optional radius.
 * @param edit Requested section law.
 * @param cosine Dot product of the two unit inward side directions.
 * @param first Whether the first side has priority before flipping.
 * @return Side distances and radius, or all zeros for invalid dimensions.
 */
glm::dvec3 Setbacks(const EdgeBlend& edit, double cosine, bool first) {
    constexpr double kLimit = 1e6;
    const double     size = edit.size_, second = edit.second_;
    if (!(size > 0. && size <= kLimit && std::abs(cosine) < 1. - 1e-14)) {
        return {};
    }
    switch (edit.kind_) {
    case BlendKind::CHAMFER: return {size, size, 0.};
    case BlendKind::CHORD:
    case BlendKind::ROUND:   {
        const auto r = edit.kind_ == BlendKind::ROUND ? size : size / std::sqrt(2. * (1. + cosine));
        const auto t = r * std::sqrt((1. + cosine) / (1. - cosine));
        return {t, t, r};
    }
    case BlendKind::DISTANCES:
    case BlendKind::ANGLE:     break;
    default:                   return {};
    }

    /*
     * A section with face angle beta leaves pi-beta for the other two angles.
     * At equality the opposite rail is at infinity.
     */
    if (!(second > 0. && second <= kLimit)) {
        return {};
    }
    double other = second;
    if (edit.kind_ == BlendKind::ANGLE) {
        const double room = std::acos(-cosine) - second;
        if (!(room > 0.)) {
            return {};
        }
        other = size * std::sin(second) / std::sin(room);
    }
    return first != edit.flip_ ? glm::dvec3{size, other, 0.} : glm::dvec3{other, size, 0.};
}

}

namespace {

/**
 * @brief Expands one dimension to the selected edge indices.
 * @param body Original solid.
 * @param edges Distinct picks.
 * @param kind Round or bevel.
 * @param size Common radius or setback.
 * @return A committed candidate or an invalid handle.
 */
Body Uniform(const Body& body, std::span<const std::size_t> edges, BlendKind kind, double size) {
    if (!body || edges.size() > body.Shell().edges_.size()) {
        return {};
    }
    std::vector<EdgeBlend> edits;
    edits.reserve(edges.size());
    for (const auto edge : edges) {
        edits.push_back({edge, kind, size});
    }
    return BlendEdges(body, edits);
}
}

/**
 * @brief Builds all rounds and bevels on one candidate without modifying the source.
 * @param body Borrowed immutable solid.
 * @param edits Unique edges of this snapshot with individual dimensions.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body BlendEdges(const Body& body, std::span<const EdgeBlend> edits) {
    if (!body || edits.empty() || edits.size() > body.Shell().edges_.size()) {
        return {};
    }
    if (auto profile = Detail::ReadCompleteRoundProfile(body)) {
        return Detail::BlendRims(body, *profile, edits);
    }
    return Detail::BlendStraight(body, edits);
}

/**
 * @brief Bevels selected edges at an equal setback on both sides.
 * @param body Borrowed immutable solid.
 * @param edge Edge index in this snapshot.
 * @param distance Positive distance in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body Chamfer(const Body& body, std::size_t edge, double distance) {
    const EdgeBlend edit{edge, BlendKind::CHAMFER, distance};
    return BlendEdges(body, std::span(&edit, 1));
}

/**
 * @brief Bevels selected edges at an equal setback on both sides.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param distance Positive distance in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body Chamfer(const Body& body, std::span<const std::size_t> edges, double distance) {
    return Uniform(body, edges, BlendKind::CHAMFER, distance);
}

/**
 * @brief Rounds selected edges at a fixed rolling radius.
 * @param body Borrowed immutable solid.
 * @param edge Edge index in this snapshot.
 * @param radius Positive radius in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body Fillet(const Body& body, std::size_t edge, double radius) {
    const EdgeBlend edit{edge, BlendKind::ROUND, radius};
    return BlendEdges(body, std::span(&edit, 1));
}

/**
 * @brief Rounds selected edges at a fixed rolling radius.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param radius Positive radius in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body Fillet(const Body& body, std::span<const std::size_t> edges, double radius) {
    return Uniform(body, edges, BlendKind::ROUND, radius);
}

/**
 * @brief Rounds independent picks at individual radii in one edit.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param radii One positive radius per pick in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
Body FilletEach(
    const Body&                  body,
    std::span<const std::size_t> edges,
    std::span<const double>      radii) {
    if (!body || edges.size() != radii.size() || edges.size() > body.Shell().edges_.size()) {
        return {};
    }
    std::vector<EdgeBlend> edits;
    edits.reserve(edges.size());
    for (std::size_t i = 0; i < edges.size(); ++i) {
        edits.push_back({edges[i], BlendKind::ROUND, radii[i]});
    }
    return BlendEdges(body, edits);
}

}
