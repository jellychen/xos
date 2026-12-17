/**
 * @file edge.h
 * @brief Edge for polygon soup.
 */

#ifndef TS_SOUP_EDGE_H
#define TS_SOUP_EDGE_H

#include "base/require.h"

namespace XOS::TS {

/**
 * @brief Soup edge key for polygon soup.
 */
class SoupEdgeKey {
public:

    /**
     * @brief Canonical endpoint indices and their packed lookup key.
     */
    union {
        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief Endpoint index.
             */
            uint32_t a_;

            /**
             * @brief Endpoint index.
             */
            uint32_t b_;
        };

        /**
         * @brief Backing storage for the current instance.
         */
        uint64_t data_;
    };

    /**
     * @brief Initializes the soup edge key from the supplied parameters.
     * @param a First operand.
     * @param b Second operand.
     * @param nonDirection Flag controlling non direction.
     */
    explicit SoupEdgeKey(uint32_t a, uint32_t b, bool nonDirection = false) {
        Set(a, b, nonDirection);
    }

    /**
     * @brief Initializes the soup edge key with its default state.
     */
    SoupEdgeKey() = default;

    /**
     * @brief Compares values in ascending order.
     * @param other Value to compare with this instance.
     * @return True if the comparison holds.
     */
    inline bool operator<(const SoupEdgeKey& other) const {
        return data_ < other.data_;
    }

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    inline bool operator==(const SoupEdgeKey& other) const {
        return data_ == other.data_;
    }

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    inline bool operator!=(const SoupEdgeKey& other) const {
        return data_ != other.data_;
    }

    /**
     * @brief Tests valid for the supplied soup edge key data.
     * @return True if the supplied values satisfy the test.
     */
    inline bool Valid() const {
        return a_ != b_;
    }

    /**
     * @brief Checks whether the handle refers to a valid value.
     * @return True for a valid handle.
     */
    inline operator bool() const {
        return a_ != b_;
    }

    /**
     * @brief Stores the supplied soup edge key value.
     * @param a First operand.
     * @param b Second operand.
     * @param nonDirection Flag controlling non direction.
     */
    inline void Set(uint32_t a, uint32_t b, bool nonDirection = false) {
        if (nonDirection) {
            a_ = std::min(a, b);
            b_ = std::max(a, b);
        } else {
            a_ = a;
            b_ = b;
        }
    }

    /**
     * @brief Creates the non direction.
     * @return Non direction.
     */
    inline SoupEdgeKey MakeNonDirection() const {
        return SoupEdgeKey(a_, b_, true);
    }
};

}

#endif
