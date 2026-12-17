/**
 * @file soup-uv-wireframe-duplicate-filter.h
 * @brief Soup uv wireframe duplicate filter for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UV_WIREFRAME_DUPLICATE_FILTER_H
#define TS_SOUP_SOUP_UV_WIREFRAME_DUPLICATE_FILTER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"

namespace XOS::TS {

/**
 * @brief Scale value.
 */
constexpr static uint32_t kScaleValue = 60000;

/**
 * @brief Soup UV wireframe duplicate filter for polygon soup.
 */
class SoupUVWireframeDuplicateFilter final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup UV wireframe duplicate filter with its default state.
     */
    SoupUVWireframeDuplicateFilter() = default;

private:

    /**
     * @brief Data for polygon soup.
     */
    struct Data {
        /**
         * @brief First component.
         */
        uint32_t a_;

        /**
         * @brief Second component.
         */
        uint32_t b_;

        /**
         * @brief Compares values in ascending order.
         * @param data Underlying values or storage.
         * @return True if the comparison holds.
         */
        bool operator<(const Data& data) const {
            if (a_ < data.a_) {
                return true;
            }
            if (a_ > data.a_) {
                return false;
            }
            if (b_ < data.b_) {
                return true;
            }

            return false;
        }
    };

    /**
     * @brief Set.
     */
    std::set<Data> set_;

public:

    /**
     * @brief Tests whether the soup UV wireframe duplicate filter is exist.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @return True when the soup UV wireframe duplicate filter is exist.
     */
    bool IsExist(const glm::vec2& a, const glm::vec2& b);
};

}

#endif
