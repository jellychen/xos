/**
 * @file block.h
 * @brief Cached normals and scratch storage for one spatial brush block.
 */
#ifndef TS_SCULPTER_STROKE_BLOCK_H
#define TS_SCULPTER_STROKE_BLOCK_H

#include "../geo/fan.h"

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Exclusive scratch for one contiguous span of the frozen spatial permutation.
 */
struct DrawBlock {
    /**
     * @brief Maximum number of vertex slots per work item.
     */
    static constexpr size_t kSize = 512;

    /**
     * @brief Immutable triangle fans, plus frozen Draw normals or live Smooth displacements.
     */
    std::array<DrawFan, kSize>    fans_;
    std::array<glm::dvec3, kSize> directions_;
    /**
     * @brief One-based first neighbor to try for each cached fan. Zero marks a cold slot.
     * @details The hint only orders edge tests. A new sample must prove its own path.
     */
    std::array<std::uint8_t, kSize> first_neighbor_{};
    /**
     * @brief Reflected spheres affecting this slot, filtered before deformation.
     * @details Single stamps leave the mask unused. Overlapping stamps store
     * their peak-to-sum ratio in weights_ instead of eight weights per vertex.
     */
    std::array<std::uint8_t, kSize> copies_;
    /**
     * @brief Current stamp weights and the compact list of vertices that actually moved.
     */
    std::array<double, kSize>          weights_;
    std::array<Surface::Vertex, kSize> edits_;
    /**
     * @brief Weighted normals and facing flags reduced in stable spatial order.
     */
    std::vector<std::pair<glm::dvec3, bool>> contributions_;
    /**
     * @brief Half-open global range, number of edits and success of the current phase.
     */
    size_t first_ = 0, end_ = 0, edit_count_ = 0;
    bool   valid_ = false;
};
}
#endif
