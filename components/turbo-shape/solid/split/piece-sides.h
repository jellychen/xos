/**
 * @file piece-sides.h
 * @brief Stores one side classification per requested face and cutting field.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_PIECE_SIDES_H
#define TS_SOLID_SPLIT_PIECE_SIDES_H

#include <optional>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Identifies the positive side convention for one cutting field.
 */
enum class FieldKind {
    /**
     * @brief Along the normal.
     */
    PLANE,

    /**
     * @brief Outside the supporting surface.
     */
    FACE,

    /**
     * @brief Inside a swept loop.
     */
    LOOP,

    /**
     * @brief Left of an open curve along the sweep.
     */
    CURVE
};

/**
 * @brief Side matrix preserving requested face order and field order.
 */
struct PieceSides {
    /**
     * @brief One entry per plane, face or swept chain.
     */
    std::vector<FieldKind> fields_;

    /**
     * @brief Unknown near a tool or without a witness.
     */
    std::vector<std::vector<std::optional<bool>>> sides_;
};

}

#endif
