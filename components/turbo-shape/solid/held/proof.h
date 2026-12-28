/**
 * @file proof.h
 * @brief Describes the certainty of a fitted surface relative to its construction.
 * @details Adapted from SolidCraft kernel-api rigor and SolidCore sampled_sheet_surface.
 * See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PROOF_H
#define TS_SOLID_HELD_PROOF_H

#include "solid/surface/surface.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Result for one face in an immutable held snapshot.
 */
enum class Certainty {
    /**
     * @brief Proved within the stated bound.
     */
    PROVED,

    /**
     * @brief Proved within ten times the stated bound.
     */
    CHECKED,

    /**
     * @brief No such bound was proved.
     */
    UNCHECKED
};

/**
 * @brief Local face ids and their proof outcomes in increasing native face order.
 */
using FaceProofs = std::vector<std::pair<std::uint64_t, Certainty>>;

/**
 * @brief Retains an unverified offset definition on an independently validated surface net.
 * @param net Fitted polynomial bicubic sheet for a face of Body::FromPatches.
 * @param base Original NURBS surface using the same parameter coordinates as the net.
 * @param distance Signed distance along the base's native U cross V normal.
 * @param bound Nonnegative estimated maximum error in model units.
 * @return Detached surface carrying the claim, or an invalid surface on bad input.
 */
[[nodiscard]] Surface
SampledOffset(const Surface& net, const Surface& base, double distance, double bound);

}

#endif
