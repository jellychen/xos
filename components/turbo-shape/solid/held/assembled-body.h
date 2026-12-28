/**
 * @file assembled-body.h
 * @brief Keeps a checked result together with canonical maps and face domains.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLED_BODY_H
#define TS_SOLID_HELD_ASSEMBLED_BODY_H

#include "assembly-history.h"
#include "held-body.h"

#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Reconstructed solid and the exact correspondence to editable assembly slots.
 */
struct AssembledBody {
    /**
     * @brief Closed and inspected canonical result.
     */
    HeldBody body_;

    /**
     * @brief Assembly face slot to output face, empty for a deleted slot.
     */
    std::vector<std::optional<std::uint32_t>> faces_;

    /**
     * @brief Output edge and vertex indices to original assembly slots.
     */
    std::vector<std::uint32_t> edges_, vertices_;

    /**
     * @brief Original natural chart orientation and low/high UV bounds per output face.
     * The native shell uses outward charts, negating V when natural_out_ is false.
     */
    std::vector<bool>                      natural_out_;
    std::vector<std::array<glm::dvec2, 2>> domains_;

    /**
     * @brief Present only when the caller supplied a valid one-operand history.
     */
    std::optional<AssemblyHistory> history_;
};

}

#endif
