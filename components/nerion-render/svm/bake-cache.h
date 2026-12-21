/**
 * @file bake-cache.h
 * @brief Identify reusable procedural maps by their complete upstream edit history.
 */

#ifndef NXR_NERION_RENDER_SVM_BAKE_CACHE_H
#define NXR_NERION_RENDER_SVM_BAKE_CACHE_H

#include "../shader/shader-node.h"
#include "baked-map.h"

#include <compare>
#include <tuple>

namespace XOS::Nerion::Detail {

/**
 * @brief A binding's ordered sources, variants and sampling parameters.
 * @details Revisions propagate only along dependencies. Stable handles prevent an unrelated
 * topology edit from invalidating maps when the dense evaluation indices move.
 */
struct BakeKey {
    /**
     * @brief Destination input, producer identity, latest dependency edit and output socket.
     */
    std::vector<std::tuple<std::string, ShaderNodeId, std::uint64_t, std::string>> sources_;

    /**
     * @brief Extent of the sampled field. Bump height and strength remain runtime controls.
     */
    int width_{}, height_{};

    /**
     * @brief Distinguish filtered spectral branches while sharing all other maps.
     */
    bool filtered_{};

    /**
     * @brief Compare complete keys without relying on collision-prone digests.
     * @param other Candidate from the previous publication.
     * @return Deterministic order of bindings.
     */
    auto operator<=>(const BakeKey& other) const = default;
};

/**
 * @brief Retain only the maps referenced by the latest successful material publication.
 */
using BakeCache = std::map<BakeKey, BakedMap>;

}

#endif
