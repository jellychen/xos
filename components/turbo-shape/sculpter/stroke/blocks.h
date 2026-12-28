/**
 * @file blocks.h
 * @brief Scratch for the current footprint and the previous block ownership.
 */
#ifndef TS_SCULPTER_STROKE_BLOCKS_H
#define TS_SCULPTER_STROKE_BLOCKS_H

#include "block.h"
#include "../spatial/tree.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Match consecutive stamps by spatial block and recycle storage within a stroke.
 */
struct BlockSet {
    /**
     * @brief Sorted half-open ranges emitted by the current spatial query.
     */
    std::vector<VertexTree::Range> ranges_;
    /**
     * @brief Current owners and temporary slots used only during reassignment.
     */
    std::vector<std::unique_ptr<DrawBlock>> active_, scratch_;
    /**
     * @brief Identity and vertex order of the frozen tree for this stroke.
     */
    std::shared_ptr<const std::vector<Surface::Vertex>> order_;
    /**
     * @brief Logical pages touched by at least one positive brush weight.
     */
    std::vector<std::uint8_t> pages_;
    /**
     * @brief Candidate count and whether all workers completed the current footprint.
     */
    size_t capacity_ = 0;
    bool   ready_    = false;

    /**
     * @brief Keep matching fans and recycle storage from blocks leaving the footprint.
     * @param tree Frozen index that produced the sorted, unique block ranges.
     * @return False when this tree does not provide a spatial permutation.
     * @details Called by the stroke owner between parallel passes. No worker may
     * retain a block pointer across calls. New blocks start with all slots cold.
     */
    [[nodiscard]] bool Bind(const VertexTree& tree) {
        const auto order = tree.Order();
        if (!order) {
            return false;
        }

        /*
         * Reserve all exact matches before reusing an old block. A stamp can
         * move in either direction, or jump across a gap in the spatial order.
         */
        scratch_.clear();
        scratch_.resize(ranges_.size());
        if (order_ == order) {
            size_t cursor = 0;
            for (size_t i = 0; i < ranges_.size(); ++i) {
                const auto key = ranges_[i].first_ / DrawBlock::kSize;
                while (cursor < active_.size() &&
                       active_[cursor]->first_ / DrawBlock::kSize < key) {
                    ++cursor;
                }
                if (cursor < active_.size() && active_[cursor]->first_ / DrawBlock::kSize == key) {
                    scratch_[i] = std::move(active_[cursor++]);
                }
            }
        }

        /*
         * Compact unmatched owners before allocating. If allocation throws,
         * active_ still contains only valid owners in their original order.
         */
        std::erase(active_, nullptr);
        for (size_t i = 0; i < ranges_.size(); ++i) {
            auto& block = scratch_[i];
            if (!block) {
                if (active_.empty()) {
                    block = std::make_unique_for_overwrite<DrawBlock>();
                } else {
                    block = std::move(active_.back());
                    active_.pop_back();
                    block->first_neighbor_.fill(0);
                }
            }
            block->first_ = ranges_[i].first_;
            block->end_   = ranges_[i].end_;
        }
        active_.clear();
        active_.swap(scratch_);
        order_ = order;
        return true;
    }
};
}
#endif
