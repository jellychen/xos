/**
 * @file edges.h
 * @brief Edges for polygon soup.
 */

#ifndef TS_SOUP_RENDERABLE_PROCESSOR_EDGES_H
#define TS_SOUP_RENDERABLE_PROCESSOR_EDGES_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Soup renderable processor edges for polygon soup.
 */
class SoupRenderableProcessorEdges final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup renderable processor edges with its default state.
     */
    SoupRenderableProcessorEdges() = default;

    /**
     * @brief Computes the update result for polygon soup.
     * @param soup Polygon soup borrowed for the operation.
     * @return True if the requested operation succeeds.
     */
    bool Update(const Soup* soup);

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::vec3> points_;
};

}

#endif
