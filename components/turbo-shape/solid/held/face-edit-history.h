/**
 * @file face-edit-history.h
 * @brief Records one step of support editing in the input's local numbering.
 * @details Adapted from SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_FACE_EDIT_HISTORY_H
#define TS_SOLID_HELD_FACE_EDIT_HISTORY_H

#include <cstdint>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Maps each output face to its generating input face or sheet edge.
 */
struct FaceEditHistory {
    /**
     * @brief WALL refers to a sheet edge. RIM refers to an opening in a solid.
     */
    enum class Change : std::uint8_t {
        KEPT,
        MODIFIED,
        OFFSET,
        RIM,
        WALL
    };

    /**
     * @brief Pairs of change kind and source id in output order.
     * Empty when a curved support was recharted without a unique correspondence.
     */
    std::vector<std::pair<Change, std::uint32_t>> faces_;
};

}

#endif
