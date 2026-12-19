/**
 * @file op-normal-offset-context.h
 * @brief Op normal offset context for polygon soup.
 */

#ifndef TS_SOUP_MODIFIER_OP_NORMAL_OFFSET_CONTEXT_H
#define TS_SOUP_MODIFIER_OP_NORMAL_OFFSET_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "soup/soup.h"

namespace XOS::TS {

class SoupOP;

/**
 * @brief Soup normal offset context for polygon soup.
 */
class SoupNormalOffsetContext final : public XOS::TS::Base::Noncopyable {
    friend class SoupOP;

public:

    /**
     * @brief Retains shared ownership of the soup for the lifetime of this soup normal offset
     * context.
     * @param soup Shared soup handle.
     */
    SoupNormalOffsetContext(std::shared_ptr<Soup> soup);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    SoupNormalOffsetContext* GetPtr() {
        return this;
    }

    /**
     * @brief Records the source and target position of one vertex for an interactive edit.
     */
    struct V {
        /**
         * @brief Vertex associated with this record.
         */
        size_t vertex_;

        /**
         * @brief Initial position or range boundary.
         */
        glm::vec3 start_ = {0, 0, 0};

        /**
         * @brief Dir.
         */
        glm::vec3 dir_ = {1, 0, 0};
    };

    /**
     * @brief Returns the current displacement.
     * @return Offset.
     */
    float Offset() const;

    /**
     * @brief Updates the offset.
     * @param offset Displacement or starting offset.
     */
    void SetOffset(float offset);

private:

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

    /**
     * @brief Vs in storage order.
     */
    std::vector<V> vs_;

    /**
     * @brief Polygon soup associated with the current operation.
     */
    std::shared_ptr<Soup> soup_;

    /**
     * @brief Source vertex count recorded before constructing the preview.
     */
    size_t vertex_count_ = 0;
};

}

#endif
