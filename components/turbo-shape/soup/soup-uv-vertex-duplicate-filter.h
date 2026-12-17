/**
 * @file soup-uv-vertex-duplicate-filter.h
 * @brief Soup uv vertex duplicate filter for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UV_VERTEX_DUPLICATE_FILTER_H
#define TS_SOUP_SOUP_UV_VERTEX_DUPLICATE_FILTER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"

namespace XOS::TS {

/**
 * @brief Scale value.
 */
constexpr static uint32_t kScaleValue = 60000;

/**
 * @brief Soup UV vertex duplicate filter for polygon soup.
 */
class SoupUVVertexDuplicateFilter final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup UV vertex duplicate filter with its default state.
     */
    SoupUVVertexDuplicateFilter() = default;

private:

    /**
     * @brief Set.
     */
    std::set<uint32_t> set_;

public:

    /**
     * @brief Tests whether the soup UV vertex duplicate filter is exist.
     * @param uv Texture coordinate data.
     * @return True when the soup UV vertex duplicate filter is exist.
     */
    bool IsExist(const glm::vec2& uv);
};

}

#endif
