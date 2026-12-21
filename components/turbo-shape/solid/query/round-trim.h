/**
 * @file round-trim.h
 * @brief Reconstructs a full rational circular boundary without changing split shell edges.
 * @details Adapted from USD BRep SmPrimitiveCreation and SmFace. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_ROUND_TRIM_H
#define TS_SOLID_QUERY_ROUND_TRIM_H

#include "planar-chart.h"

#include <optional>

namespace XOS::TS::Solid::Detail {

struct ContactFace;

/**
 * @brief A circular cap in the plane parameterization established before stitching.
 */
struct RoundTrim {
    /**
     * @brief Oriented integration frame and bounds including the seam vertex.
     */
    PlanarChart chart_;

    /**
     * @brief Single closed rational trim with four quadratic spans.
     */
    UVSpline curve_;

    /**
     * @brief Recovers a filled cap without altering the underlying manifold.
     * @param face Prepared plane on a retained solid.
     * @return A directed cap or no value for a hole or unsupported support.
     */
    [[nodiscard]] static std::optional<RoundTrim> Read(const ContactFace& face);
};

}

#endif
