/**
 * @file subdivision-arena.h
 * @brief Subdivision arena for polygon soup.
 */

#ifndef TS_SOUP_RENDERABLE_PROCESSOR_SUBDIVISION_ARENA_H
#define TS_SOUP_RENDERABLE_PROCESSOR_SUBDIVISION_ARENA_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "soup/soup.h"
#include "soup/subdivision/subdivision.h"
#include "soup/tess/indices.h"
#include "soup/tess/triangulator.h"

#include <span>

namespace XOS::TS {

/**
 * @brief Soup subdivision arena for polygon soup.
 */
class SoupSubdivisionArena final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup subdivision arena with its default state.
     */
    SoupSubdivisionArena() = default;

    /**
     * @brief Selects the polygon soup used by subsequent operations.
     * @param soup Shared soup handle.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetSoup(std::shared_ptr<Soup> soup);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Refines the control polygons through the requested number of levels.
     * @param level Refinement or hierarchy level.
     * @return True if the requested operation succeeds.
     */
    bool Subdivide(int level = 1);

    /**
     * @brief Evaluates explicit optional chart data without modifying the input soup.
     * @param level Positive number of subdivisions.
     * @param uv Borrowed vertex and corner controls. Empty selects geometry only.
     * @return False preserves the last accepted geometry and render buffers.
     */
    [[nodiscard]] bool Subdivide(int level, const SubdivisionUV& uv);

    /**
     * @brief Borrows the accepted quads and optional vertex and corner texture arrays.
     * @return Geometry retained until the next successful subdivision, reset or input change.
     */
    [[nodiscard]] const Soup& Output() const noexcept {
        return subdivided_;
    }

    /**
     * @brief Borrows the most recent triangulation.
     * @return Packed position indices, empty before Tess or after a geometry change.
     */
    [[nodiscard]] std::span<const uint32_t> TriangleIndices() const noexcept {
        const auto& indices = indices_container_.Indices();
        return {indices.Data(), indices.Count()};
    }

    /**
     * @brief Borrows face-corner UVs in the exact order of TriangleIndices.
     * @return Empty for geometry only. Face-local values take priority over vertex values.
     */
    [[nodiscard]] std::span<const glm::vec2> TriangleUV() const noexcept {
        return indices_container_.TriangleUV();
    }

    /**
     * @brief Retrieves the tess of the soup subdivision arena.
     * @return True if the requested operation succeeds.
     */
    bool Tess();

    /**
     * @brief Calculates the vertices normal.
     * @return True if the requested operation succeeds.
     */
    bool CalcVerticesNormal();

    /**
     * @brief Checks for content.
     * @return True if geometry is available.
     */
    bool HasContent() const;

    /**
     * @brief Checks for vertices normal.
     * @return True if vertices normal is available.
     */
    bool HasVerticesNormal() const;

private:

    /**
     * @brief Shared ownership of the input soup.
     */
    std::shared_ptr<Soup> input_soup_;

    /**
     * @brief Subdivided.
     */
    Soup subdivided_;

    /**
     * @brief Indices container.
     */
    SoupTrianglesIndicesContainer indices_container_;
};

}

#endif
