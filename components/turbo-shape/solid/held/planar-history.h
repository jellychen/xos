/**
 * @file planar-history.h
 * @brief Tracks planar face and trim lineage through one edit.
 * @details Adapted from SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PLANAR_HISTORY_H
#define TS_SOLID_HELD_PLANAR_HISTORY_H

#include <cstdint>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Input ids in the output sheet's canonical face and edge order.
 */
struct PlanarHistory {
    /**
     * @brief A new edge along a restored parameter boundary has no source edge.
     */
    static constexpr std::uint32_t generated_ = UINT32_MAX;

    /**
     * @brief Source ids in the local numbering of the selected sheet or solid.
     */
    std::vector<std::uint32_t> faces_, edges_;
};

}

#endif
