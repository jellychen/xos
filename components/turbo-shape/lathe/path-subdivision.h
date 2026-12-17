/**
 * @file path-subdivision.h
 * @brief Samples connected cubic spans at uniform parameter intervals.
 */

#ifndef TS_LATHE_PATH_SUBDIVISION_H
#define TS_LATHE_PATH_SUBDIVISION_H

#include "path.h"

namespace XOS::TS::Lathe {

/**
 * @brief Reuses a sampled profile across edits and orients it before revolution.
 */
class PathSubdivision final {
public:

    /**
     * @brief Creates an empty sample buffer.
     */
    PathSubdivision() = default;

    /**
     * @brief Takes ownership of a profile sample buffer.
     * @param other Sample buffer to move.
     */
    PathSubdivision(PathSubdivision&& other) noexcept = default;

    /**
     * @brief Moves a sampled profile into this buffer.
     * @param other Sample buffer to move.
     * @return This buffer.
     */
    PathSubdivision& operator=(PathSubdivision&& other) noexcept = default;

    /**
     * @brief Checks whether the samples define at least one edge.
     * @return True for fewer than two points.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return samples_.size() < 2;
    }

    /**
     * @brief Discards all samples while retaining reusable storage.
     */
    void Clear() noexcept {
        samples_.clear();
    }

    /**
     * @brief Identifies periodic profiles whose seam vertices must be shared.
     * @return True if a sampled edge exists and the endpoints coincide.
     */
    [[nodiscard]] bool IsClosed() const noexcept {
        return !Empty() && Math::Equals(samples_.front(), samples_.back());
    }

    /**
     * @brief Exposes the sampled polyline, including the final knot.
     * @return Borrowed buffer whose contents change on the next edit.
     */
    [[nodiscard]] const std::vector<glm::vec2>& Points() const noexcept {
        return samples_;
    }

    /**
     * @brief Evaluates the start once and samples the right endpoint of each interval.
     * @param path Profile to read for this call.
     * @param segmentsCount Intervals per cubic, with zero clearing the samples.
     * @throws std::length_error If the requested number of samples cannot fit in memory.
     */
    void Performer(const Path& path, size_t segmentsCount = 8);

    /**
     * @brief Selects clockwise winding or descending height for a straight profile.
     */
    void CorrectOrder() noexcept;

private:

    /**
     * @brief One radius-height pair per knot or interior subdivision point.
     */
    std::vector<glm::vec2> samples_;
};

}

#endif
