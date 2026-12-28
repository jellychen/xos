/**
 * @file seam-frame.cc
 * @brief Rebuilds the analytic scale of transposed rectangular support charts.
 * @details Adapted from NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-seams.h"
#include "boundary.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Restores unit coordinates after the original surface axes were exchanged.
 * @param shell Outward candidate with immutable original support origins.
 * @param turned Face corrections relative to the incoming trim directions.
 * @param inward Whether the source region test selected the opposite walk.
 * @return True when an affected coordinate requires a new checked shell.
 */
bool PlanarSeams::Rebuild(
    const Boundary&                shell,
    std::span<const unsigned char> turned,
    bool                           inward) noexcept {
    bool          changed = false;
    std::uint32_t last    = UINT32_MAX;
    glm::dvec2    low{}, scale{1.};
    for (auto& [use, uv] : parameters_) {
        const auto id = shell.loops_[shell.uses_[use].loop_].face_;
        if (bool(turned[id]) == inward) {
            continue;
        }

        /*
         * The transposed control net is converted back to an analytic
         * plane from its three corners. Recover lengths before mapping
         * back to the unit frame used by planar topology.
         */
        if (id != last) {
            const auto& face  = shell.faces_[id];
            const auto& plane = face.plane_;
            const auto& loop  = shell.loops_[face.first_];
            low               = shell.uses_[loop.first_].uv_;
            auto high         = low;
            for (std::uint32_t i = 1; i < loop.size_; ++i) {
                const auto point = shell.uses_[loop.first_ + i].uv_;
                low              = glm::min(low, point);
                high             = glm::max(high, point);
            }
            const auto p = plane.origin_ + low.x * plane.du_ + low.y * plane.dv_;
            const auto u = plane.origin_ + high.x * plane.du_ + low.y * plane.dv_;
            const auto v = plane.origin_ + low.x * plane.du_ + high.y * plane.dv_;
            scale        = glm::dvec2(glm::distance(u, p), glm::distance(v, p)) / (high - low);
            last         = id;
        }
        const auto point = low + (uv - low) * scale;
        changed          = changed || point != uv;
        uv               = point;
    }
    return changed;
}

}
