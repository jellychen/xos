/**
 * @file soup-uv-vertex-duplicate-filter.cc
 * @brief Soup uv vertex duplicate filter for polygon soup.
 */

#include "soup-uv-vertex-duplicate-filter.h"

namespace XOS::TS {

/**
 * @brief Tests whether the soup UV vertex duplicate filter is exist.
 * @param uv Texture coordinate data.
 * @return True when the soup UV vertex duplicate filter is exist.
 */
bool SoupUVVertexDuplicateFilter::IsExist(const glm::vec2& uv) {
    uint32_t   data = (uv.x * kScaleValue + uv.y) * kScaleValue;
    const auto iter = set_.find(data);
    if (set_.end() != iter) {
        return true;
    } else {
        set_.emplace(data);
    }

    return false;
}

}
