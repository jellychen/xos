/**
 * @file quad-preview.h
 * @brief Retains a single audited organic layout while the editor adjusts acceptance limits.
 */

#ifndef TS_TRIS_QUAD_PREVIEW_H
#define TS_TRIS_QUAD_PREVIEW_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS {

class Soup;
class Tris;

/**
 * @brief Optional single-entry workspace for repeated solid previews at a fixed sampling density.
 * @details Use one workspace per editing thread. No borrowed buffers survive a conversion.
 *          The next conversion always repeats the source and final geometric checks.
 */
class QuadPreview {
    friend class TrisQuad;

public:

    /**
     * @brief Tests the exact source geometry and the sampling triangle count.
     * @param input Current triangle mesh, borrowed for this comparison.
     * @param triangles Requested sampling density across all islands.
     * @return True if a complete saved candidate can be rechecked for this input.
     */
    [[nodiscard]] bool Matches(const Tris& input, size_t triangles) const;

    /**
     * @brief Releases the retained geometry and candidate without changing published outputs.
     */
    void Clear() noexcept;

private:

    /**
     * @brief Saves an isolated copy of a newly audited candidate.
     * @param input Original mesh before resampling.
     * @param triangles Sampling triangle count.
     * @param output Verified closed quad surface.
     */
    void Save(const Tris& input, size_t triangles, const Soup& output);

    /**
     * @brief Original vertex bit patterns and corner order, including implicit indexing.
     */
    std::vector<glm::vec3> vertices_;
    std::vector<uint32_t>  indices_;

    /**
     * @brief Density and private snapshot of the last successful organic layout.
     */
    size_t                      triangles_ = 0;
    std::shared_ptr<const Soup> layout_;
};
}

#endif
