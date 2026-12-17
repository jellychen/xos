/**
 * @file soup-uv-wireframe-duplicate-filter.cc
 * @brief Soup uv wireframe duplicate filter for polygon soup.
 */

#include "soup-uv-wireframe-duplicate-filter.h"

namespace XOS::TS {

/**
 * @brief Tests whether the soup UV wireframe duplicate filter is exist.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @return True when the soup UV wireframe duplicate filter is exist.
 */
bool SoupUVWireframeDuplicateFilter::IsExist(const glm::vec2& a, const glm::vec2& b) {
    Data data;
    data.a_         = (a.x * kScaleValue + a.y) * kScaleValue;
    data.b_         = (b.x * kScaleValue + b.y) * kScaleValue;
    const auto iter = set_.find(data);
    if (set_.end() != iter) {
        return true;
    } else {
        set_.emplace(data);
    }

    return false;
}

}
