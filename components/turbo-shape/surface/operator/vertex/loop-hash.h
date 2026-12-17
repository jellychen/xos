/**
 * @file loop-hash.h
 * @brief Loop hash used by op weld.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_LOOP_HASH_H
#define TS_SURFACE_OPERATOR_VERTEX_LOOP_HASH_H

#include "op.h"

namespace XOS::TS::Surface::VertexOps::Detail {

/**
 * @brief Loop hash for vertex editing.
 */
struct LoopHash {
    /**
     * @brief Applies the object to the supplied arguments.
     * @param loop Boundary indices in cyclic order.
     * @return Value produced by the operation.
     */
    size_t operator()(const std::vector<IndexType>& loop) const noexcept {
        size_t result = 0U;
        for (const IndexType vertex : loop) {
            result ^=
                std::hash<IndexType>{}(vertex) + 0x9e3779b9U + (result << 6U) + (result >> 2U);
        }

        return result;
    }
};
}

#endif
