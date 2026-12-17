/**
 * @file tess.h
 * @brief Tess for polygon soup.
 */

#ifndef TS_SOUP_TESS_TESS_H
#define TS_SOUP_TESS_TESS_H

#include "corner-normals.h"
#include "base/containers/noncopyable.h"
#include "tessellation/triangulation-mode.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS {

class Soup;

/**
 * @brief Soup tess for polygon soup.
 */
class SoupTess final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup tess with its default state.
     */
    SoupTess() = default;

    /**
     * @brief Builds the soup tess from the current inputs.
     * @param soup Shared soup handle.
     * @param hardEdgeAngleDegrees Hard edge angle degrees.
     * @param enableHardEdge Whether to enable hard edge.
     * @param mode Direct retains every triangle even for a collapsed polygon.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build(
        std::shared_ptr<Soup> soup,
        float                 hardEdgeAngleDegrees = 45.0f,
        bool                  enableHardEdge       = true,
        TriangulationMode     mode                 = TriangulationMode::DIRECT);

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Checks whether the soup tess contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Vertices.
     */
    std::span<const glm::vec3> Vertices() const;

    /**
     * @brief Retrieves the vertices normal of the soup tess.
     * @return Vertices normal.
     */
    std::span<const glm::vec3> VerticesNormal() const;

    /**
     * @brief Retrieves the indices of the soup tess.
     * @return Indices.
     */
    std::span<const uint32_t> Indices() const;

    /**
     * @brief Retrieves the source vertex indices of the soup tess.
     * @return Source vertex indices.
     */
    std::span<const uint32_t> SourceVertexIndices() const;

    /**
     * @brief Retrieves the error of the soup tess.
     * @return Error.
     */
    std::string Error() const;

private:

    /**
     * @brief Resets observable results while preserving allocations for the next build.
     */
    void ResetOutput();

    /**
     * @brief Scratch storage private to this instance and reusable between builds.
     */
    Detail::CornerNormals workspace_;

    /**
     * @brief Polygon soup associated with the current operation.
     */
    std::shared_ptr<Soup> soup_;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec3> vertices_;

    /**
     * @brief Vertices normal in storage order.
     */
    std::vector<glm::vec3> vertices_normal_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<uint32_t> indices_;

    /**
     * @brief Source vertex indices in storage order.
     */
    std::vector<uint32_t> source_vertex_indices_;

    /**
     * @brief Error.
     */
    std::string error_;
};

}

#endif
