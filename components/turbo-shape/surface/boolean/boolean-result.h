/**
 * @file boolean-result.h
 * @brief Immutable evaluation records shared by ordered Boolean prefixes.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_RESULT_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_RESULT_H

#include "boolean-map.h"
#include "boolean/constants.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Keeps correspondence and the exact certified mesh version together.
 */
struct BooleanResult {
    /**
     * @brief Checked geometry and its output selection.
     */
    std::shared_ptr<const Mesh> mesh_;
    BooleanMap                  map_;

    /**
     * @brief Labels the surviving face slots of an unchanged operand.
     * @param mesh Checked solid retained by the result.
     * @param operand Position in the control expression, zero for the base.
     * @return Owned result sharing all mesh pages with its input.
     */
    [[nodiscard]] static std::shared_ptr<const BooleanResult> Input(
        std::shared_ptr<const Mesh> mesh,
        size_t                      operand);

    /**
     * @brief Clips an evaluated prefix against a checked operand and transfers attributes.
     * @param left Cached prefix.
     * @param right Checked next operand.
     * @param operand Position of the next operand, starting at one.
     * @param op Operation in left-to-right order.
     * @return Owned checked output or null on rejection.
     */
    [[nodiscard]] static std::shared_ptr<const BooleanResult> Combine(
        const std::shared_ptr<const BooleanResult>& left,
        const std::shared_ptr<const Mesh>&          right,
        size_t                                      operand,
        Boolean                                     op);
};

}

#endif
