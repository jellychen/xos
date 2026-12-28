/**
 * @file drop-loop.h
 * @brief Orients projected edge uses and accounts for collapsed parameter sides.
 */

#ifndef TS_SOLID_QUERY_DROP_LOOP_H
#define TS_SOLID_QUERY_DROP_LOOP_H

#include "solid/curve/curve.h"
#include "solid/surface/surface.h"

#include <span>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Borrowed UV trim with its orientation on the upward face use.
 */
struct DropLoop {
    const Curve* trim_;
    bool         reversed_;

    /**
     * @brief Constructs one closed UV loop in the input topological order.
     * @param support Tensor patch of the face.
     * @param uses Consecutive directed uses of projected curves.
     * @return Complete boundary or no value for a missing or disconnected edge.
     */
    [[nodiscard]] static std::optional<std::vector<Curve>> Orient(
        const Surface&            support,
        std::span<const DropLoop> uses);
};

}

#endif
