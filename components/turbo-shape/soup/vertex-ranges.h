/**
 * @file vertex-ranges.h
 * @brief Assigns disjoint vertex ranges to workers while preserving corner order.
 */

#ifndef TS_SOUP_VERTEX_RANGES_H
#define TS_SOUP_VERTEX_RANGES_H

#include "base/parallel/parallel.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Detail {

/**
 * @brief Index bounds for skipping unrelated corner blocks during a vertex reduction.
 */
class VertexRanges final {
public:

    /**
     * @brief Number of corners scanned per block, divisible by three and four.
     */
    static constexpr size_t width_ = 768;

    /**
     * @brief Computes inclusive index bounds, preferring one pass for scattered input.
     * @param indices Packed input indices in the original face order.
     * @param vertices Number of independently writable vertices.
     * @return False when any corner lies outside the vertex buffer.
     */
    [[nodiscard]] bool Build(std::span<const uint32_t> indices, size_t vertices) {
        count_   = vertices;
        workers_ = std::max<size_t>(1, std::min<size_t>(Base::Concurrency(), vertices / 2048));
        const auto blocks = (indices.size() + width_ - 1) / width_;
        bounds_.resize(blocks);
        Base::ParallelFor(blocks, 16, [&](size_t block) {
            const auto first = block * width_, last = std::min(first + width_, indices.size());
            uint32_t   low = UINT32_MAX, high = 0;
            for (size_t i = first; i < last; ++i) {
                low  = std::min(low, indices[i]);
                high = std::max(high, indices[i]);
            }
            bounds_[block] = {low, high};
        });

        /*
         * If vertices are randomly numbered, each owner would reread most blocks.
         * Limit the estimated scan overhead and let the caller use its serial fallback.
         */
        size_t span = 0;
        for (const auto& bounds : bounds_) {
            if (bounds.high_ >= vertices) {
                return false;
            }
            span += bounds.high_ - bounds.low_;
        }
        if (span * workers_ > 2 * vertices * blocks) {
            workers_ = 1;
        }
        return true;
    }

    /**
     * @brief Checks whether multiple independent ranges are profitable.
     * @return True for a coherent mesh in a threaded build.
     */
    [[nodiscard]] bool IsParallel() const noexcept {
        return workers_ > 1;
    }

    /**
     * @brief Visits each corner once in the range owned by its vertex.
     * @tparam reverse Traverse in reverse for head insertion into forward lists.
     * @param indices Same packed indices as in Build.
     * @param visit Operation on a corner index and its vertex index.
     */
    template <bool reverse, class Function>
    void Visit(std::span<const uint32_t> indices, const Function& visit) const {
        Base::ParallelFor(workers_, 1, [&](size_t worker) {
            const auto begin = count_ * worker / workers_, end = count_ * (worker + 1) / workers_;
            for (size_t j = 0; j < bounds_.size(); ++j) {
                const size_t block  = reverse ? bounds_.size() - 1 - j : j;
                const auto   bounds = bounds_[block];
                if (bounds.high_ < begin || bounds.low_ >= end) {
                    continue;
                }
                const auto first = block * width_, last = std::min(first + width_, indices.size());
                const bool local = bounds.low_ >= begin && bounds.high_ < end;
                for (size_t k = first; k < last; ++k) {
                    const auto i  = reverse ? last - 1 - (k - first) : k;
                    const auto id = indices[i];
                    if (local || (begin <= id && id < end)) {
                        visit(i, id);
                    }
                }
            }
        });
    }

private:

    /**
     * @brief Inclusive endpoints in the vertex array for a single corner block.
     */
    struct Bounds {
        /**
         * @brief Smallest and largest referenced vertex.
         */
        uint32_t low_, high_;
    };

    /**
     * @brief Block index bounds retained between calls.
     */
    std::vector<Bounds> bounds_;

    /**
     * @brief Number of vertices and disjoint ranges for the current operation.
     */
    size_t count_ = 0, workers_ = 1;
};

}

#endif
