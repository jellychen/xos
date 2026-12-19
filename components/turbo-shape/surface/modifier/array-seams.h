/**
 * @file array-seams.h
 * @brief Matches transformed boundary points to free sides of adjacent array members.
 */

#ifndef TS_SURFACE_MODIFIER_ARRAY_SEAMS_H
#define TS_SURFACE_MODIFIER_ARRAY_SEAMS_H

#include "array-copy.h"
#include "base/math/spatial/aabb/box-tree.h"

#include <span>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Retains only boundary candidates for the next member and reuses the search buffers.
 */
class ArraySeams {
public:

    /**
     * @brief Finds unambiguous one-to-one welds before allocating new vertices.
     * @param mesh Private array with all preceding members.
     * @param rim Original vertex handles in boundary slot order.
     * @param positions Rounded incoming points indexed by original vertex.
     * @param distance Absolute matching radius in model units.
     * @param close Include the original boundary on the last member.
     * @param copy Empty correspondence receiving earlier vertex handles.
     * @return False when the tolerance would permit an ambiguous weld.
     */
    [[nodiscard]] bool Match(
        const Mesh&             mesh,
        std::span<const Vertex> rim,
        std::span<const Point>  positions,
        double                  distance,
        bool                    close,
        ArrayCopy&              copy);

    /**
     * @brief Retains the most recent boundary handles without keeping a complete member map.
     * @param rim Original ordered boundary vertices.
     * @param copy Complete correspondence for the newly added member.
     */
    void Advance(std::span<const Vertex> rim, const ArrayCopy& copy);

private:

    /**
     * @brief Last member's boundary handles and eligible targets for this step.
     */
    std::vector<Vertex> previous_;
    std::vector<Vertex> targets_;

    /**
     * @brief Point bounds, search hierarchy and unique ownership markers.
     */
    std::vector<XOS::TS::Detail::Bounds> points_;
    XOS::TS::Detail::BoxTree             tree_;
    std::vector<unsigned char>           claimed_;
};

}

#endif
