/**
 * @file subdivision-channels.h
 * @brief Owns optional vertex and face-varying UV outputs of a subdivision plan.
 */

#ifndef TS_SUBDIVISION_SUBDIVISION_CHANNELS_H
#define TS_SUBDIVISION_SUBDIVISION_CHANNELS_H

#include "mem-number.h"
#include "base/math/subdivision-uv.h"

namespace XOS::TS::Parallel {

/**
 * @brief Stores independently allocated vertex and corner charts in geometry output order.
 */
struct SubdivisionChannels {
    /**
     * @brief Vertex samples in the same order as the output positions.
     */
    MemNumber<glm::vec2> vertices_;

    /**
     * @brief Face-local samples in the same order as the output corner indices.
     */
    MemNumber<glm::vec2> corners_;

    /**
     * @brief Borrows both channels until their next replacement.
     * @return Packed view suitable for another subdivision level.
     */
    [[nodiscard]] SubdivisionUV View() const noexcept {
        return {
            {vertices_.Data(), vertices_.Count()},
            { corners_.Data(),  corners_.Count()}
        };
    }
};

}

#endif
