/**
 * @file fillet-mitre.h
 * @brief Describes a two-radius intersection on an orthogonal convex corner.
 * @details Adapted from SmFilletCorner and SmFilletEdge. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_FILLET_MITRE_H
#define TS_SOLID_BLEND_FILLET_MITRE_H

#include "solid/curve/curve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Local frame of two circular fillets meeting on a common plane.
 * @details The split starts on the side plane of the smaller roll. Both rolls share
 * the same intersection curve from that split to the mutual tangent point.
 */
struct FilletMitre {
    /**
     * @brief Original vertex and unit outward normals of the large, small and shared faces.
     */
    glm::dvec3 corner_, outer_, inner_, common_;

    /**
     * @brief Strictly decreasing positive radii in model units.
     */
    double large_, small_;

    /**
     * @brief Generator lengths of the small and large rolls before trimming the stock.
     */
    double span_, length_;

    /**
     * @brief Locates the shared endpoint of both rails on the common plane.
     * @return Tangency point in world coordinates.
     */
    [[nodiscard]] glm::dvec3 Contact() const noexcept;

    /**
     * @brief Intersects the shorter side rail with the larger cylinder.
     * @return Extra vertex on the side plane of the small fillet.
     */
    [[nodiscard]] glm::dvec3 SplitPoint() const noexcept;

    /**
     * @brief Trims the large cylinder against the remaining side plane.
     * @return Arc from the third edge to the split point, or no value for a degenerate span.
     */
    [[nodiscard]] std::optional<Curve> SideArc() const;

    /**
     * @brief Traces the mutual surface intersection between two known endpoints.
     * @return Shared cubic spatial curve from the split to the contact, or no value on failure.
     */
    [[nodiscard]] std::optional<Curve> Trace() const;
};

}

#endif
