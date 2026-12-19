/**
 * @file mirror-motion.h
 * @brief Per-axis vertex maps and local queries for repeated absolute mirror drags.
 */

#ifndef TS_SURFACE_MODIFIER_MIRROR_MOTION_H
#define TS_SURFACE_MODIFIER_MIRROR_MOTION_H

#include "surface/algorithms/contact-index.h"

#include <array>
#include <span>
#include <vector>

namespace XOS::TS::Surface {

struct Mirror;

namespace Detail {

/**
 * @brief Holds immutable spatial indices and correspondence only for an explicit drag session.
 */
struct MirrorMotion {
    /**
     * @brief Original control followed by the inspected X, Y and Z stages. Disabled slots are
     * empty.
     */
    std::array<ContactIndex, 4> stages_;

    /**
     * @brief For each active axis, original slot to shared or reflected slot.
     */
    std::array<std::vector<Vertex>, 3> copies_;

    /**
     * @brief Tests whether the selected vertices remain on their initial sides and welds.
     * @param mirror Unchanged settings for the session.
     * @param moved Control with constrained targets.
     * @param selection Changed control handles.
     * @return False if the full mirror must rebuild the neighborhood.
     */
    [[nodiscard]] bool
    Compatible(const Mirror& mirror, const Mesh& moved, std::span<const Vertex> selection) const;

    /**
     * @brief Updates only the affected positions, normal caches and indexed patch contacts.
     * @param mirror Original settings.
     * @param moved Control with the same welds and topology as the prepared input.
     * @param selection Distinct changed control handles.
     * @return Independent evaluated version or null on an unsafe update.
     */
    [[nodiscard]] std::shared_ptr<Mesh>
    Update(const Mirror& mirror, Mesh& moved, std::span<const Vertex> selection) const;
};

}

}

#endif
