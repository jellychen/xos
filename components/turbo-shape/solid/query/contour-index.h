/**
 * @file contour-index.h
 * @brief Accelerates crossing counts on large straight trim loops without reordering them.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_CONTOUR_INDEX_H
#define TS_SOLID_QUERY_CONTOUR_INDEX_H

#include "solid/topo/body.h"

#include <limits>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A consecutive chain of a single ring in the native plane.
 */
struct ContourNode {
    /**
     * @brief Closed UV enclosure of the chain, including both endpoints.
     */
    glm::dvec2 low_, high_;

    /**
     * @brief First directed use, exclusive end and traversal position after the chain.
     */
    std::size_t first_, end_, skip_;
};

/**
 * @brief One immutable crossing index for a planar polygon with optional holes.
 */
class ContourIndex {
public:

    /**
     * @brief Prepares the outer ring and each inner ring independently.
     * @param body Owning snapshot retained by the enclosing face index.
     * @param face Valid polygon face.
     */
    ContourIndex(const Body& body, std::size_t face);

    /**
     * @brief Evaluates trim membership after the caller checks the supporting plane.
     * @param shell Original immutable shell.
     * @param uv Native coordinates of the projected point.
     * @param point Original world position.
     * @param accept Nonnegative distance to include around trim edges.
     * @return True for interior and points near a boundary.
     */
    [[nodiscard]] bool
    Contains(const Boundary& shell, glm::dvec2 uv, glm::dvec3 point, double accept) const noexcept;

    /**
     * @brief Visits only leaf chains whose UV bounds touch a world-space pick band.
     * @tparam Visitor Callback accepting one contiguous span of directed uses.
     * @param shell Retained snapshot.
     * @param uv Point on the native plane.
     * @param accept Nonnegative tolerance in model units.
     * @param visit Processes candidate edge ranges in their native order.
     */
    template <class Visitor>
    void VisitNear(const Boundary& shell, glm::dvec2 uv, double accept, const Visitor& visit)
        const {
        const auto pad = Padding(uv, accept);
        const auto lo = uv - pad, hi = uv + pad;
        for (std::size_t i = 0; i < nodes_.size();) {
            const auto& node = nodes_[i++];
            if (node.high_.x < lo.x || node.high_.y < lo.y || node.low_.x > hi.x ||
                node.low_.y > hi.y) {
                i = node.skip_;
            } else if (i == node.skip_) {
                visit(std::span(shell.uses_).subspan(node.first_, node.end_ - node.first_));
            }
        }
    }

    /**
     * @brief Original face number for sparse lookup.
     */
    std::size_t face_;

private:

    /**
     * @brief World distance to UV scale and padding for stored trim coordinates.
     */
    glm::dvec2 scale_, slack_;

    /**
     * @brief Preorder chains for all rings with no parent spanning multiple rings.
     */
    std::vector<ContourNode> nodes_;

    /**
     * @brief Converts a world-space tolerance and coordinate rounding into a UV band.
     * @param uv Projected sample.
     * @param accept Model tolerance.
     * @return Conservative padding in native coordinates.
     */
    [[nodiscard]] glm::dvec2 Padding(glm::dvec2 uv, double accept) const noexcept {
        return accept * scale_ + slack_ +
               64. * std::numeric_limits<double>::epsilon() * glm::abs(uv);
    }

    /**
     * @brief Appends an interval of contiguous directed uses.
     * @param shell Source boundary.
     * @param first First use.
     * @param end One past the last use.
     */
    void Append(const Boundary& shell, std::size_t first, std::size_t end);
};

}

#endif
