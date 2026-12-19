/**
 * @file face-origin.h
 * @brief Source polygon and orientation of a clipped face.
 */

#ifndef TS_BOOLEAN_FACE_ORIGIN_H
#define TS_BOOLEAN_FACE_ORIGIN_H

#include <cstddef>

namespace XOS::TS {

/**
 * @brief Identifies a source polygon in an ordered Boolean expression.
 */
struct BooleanOrigin {
    /**
     * @brief Zero denotes the base and subsequent positions count from one.
     */
    size_t operand_ = 0;

    /**
     * @brief Face slot on the original operand, including any skipped deleted slots.
     */
    size_t face_ = 0;

    /**
     * @brief True if the emitted face is reversed relative to its source.
     */
    bool reversed_ = false;

    /**
     * @brief Compares complete polygon lineage.
     * @return True when operand, source slot and orientation agree.
     */
    bool operator==(const BooleanOrigin&) const = default;
};

}

#endif
