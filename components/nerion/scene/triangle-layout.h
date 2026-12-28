/**
 * @file triangle-layout.h
 * @brief Validated connectivity shared by immutable revisions of a deforming surface.
 */
#ifndef NXR_SCENE_TRIANGLE_LAYOUT_H
#define NXR_SCENE_TRIANGLE_LAYOUT_H

#include <algorithm>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Retain a fixed vertex domain and index width across render submissions.
 */
class TriangleLayout final {
public:

    /**
     * @brief Validate local indices once, before any revision can reference them.
     * @param count Exact number of vertices in each revision.
     * @param indices Ordered triples, transferred into immutable storage.
     * @throws std::invalid_argument If connectivity is incomplete or out of range.
     */
    TriangleLayout(std::size_t count, std::vector<std::uint32_t>&& indices)
        : count_(count), indices_(std::move(indices)) {
        if (indices_.empty() || indices_.size() % 3 ||
            std::ranges::any_of(indices_, [count](auto i) { return i >= count; })) {
            throw std::invalid_argument("Invalid fixed triangle layout");
        }
    }

    /**
     * @brief Read the validated vertex domain.
     * @return Exact vertex count required by this layout.
     */
    [[nodiscard]] std::size_t VertexCount() const noexcept {
        return count_;
    }

    /**
     * @brief Borrow the fixed index stream.
     * @return Triangle triples valid for the lifetime of the layout.
     */
    [[nodiscard]] std::span<const std::uint32_t> Indices() const noexcept {
        return indices_;
    }

private:

    const std::size_t                count_;
    const std::vector<std::uint32_t> indices_;
};

}  // namespace XOS::Nerion
#endif
