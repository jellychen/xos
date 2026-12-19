/**
 * @file op-percent-offset-context.h
 * @brief Op percent offset context for polygon soup.
 */

#ifndef TS_SOUP_MODIFIER_OP_PERCENT_OFFSET_CONTEXT_H
#define TS_SOUP_MODIFIER_OP_PERCENT_OFFSET_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "soup/soup.h"

namespace XOS::TS {

class SoupOP;

/**
 * @brief Soup percent offset context for polygon soup.
 */
class SoupPercentOffsetContext final : public XOS::TS::Base::Noncopyable {
    friend class SoupOP;

public:

    /**
     * @brief Retains shared ownership of the soup for the lifetime of this soup percent offset
     * context.
     * @param soup Shared soup handle.
     */
    SoupPercentOffsetContext(std::shared_ptr<Soup> soup);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    SoupPercentOffsetContext* GetPtr() {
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
         * @brief Target of the current operation.
         */
        glm::vec3 target_ = {0, 0, 0};
    };

    /**
     * @brief Reports the current relative displacement.
     * @return Percent offset.
     */
    float PercentOffset() const;

    /**
     * @brief Updates the displacement relative to the reference length.
     * @param percent Relative amount as a fraction of the reference value.
     */
    void SetPercentOffset(float percent);

private:

    /**
     * @brief Percent.
     */
    float percent_ = 0;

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
