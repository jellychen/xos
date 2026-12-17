/**
 * @file face-batches.h
 * @brief Validates polygon ranges and partitions packed output without per-face allocations.
 */

#ifndef TS_SOUP_FACE_BATCHES_H
#define TS_SOUP_FACE_BATCHES_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Detail {

/**
 * @brief Records logical corner prefixes for disjoint batches of input polygons.
 */
class FaceBatches final {
public:

    /**
     * @brief Number of faces per contiguous work item.
     */
    static constexpr size_t width_ = 512;

    /**
     * @brief Validates optional explicit starts, including disjoint padded ranges.
     * @param sizes Number of corners per polygon, at least three each.
     * @param starts Optional start in the source buffer for each face.
     * @param capacity Number of source index entries.
     * @return True if all reads are in bounds and the logical output fits 32-bit indices.
     */
    [[nodiscard]] bool
    Build(std::span<const uint32_t> sizes, std::span<const uint32_t> starts, size_t capacity) {
        if (sizes.empty() || capacity > UINT32_MAX || sizes.size() > capacity / 3 ||
            (!starts.empty() && starts.size() != sizes.size())) {
            return false;
        }

        /*
         * Uniform packed meshes admit a vectorized degree check. Only one prefix
         * per batch is needed to compute each worker's first output triangle.
         */
        const size_t batches = (sizes.size() + width_ - 1) / width_;
        offsets_.resize(batches + 1);
        uniform_          = 0;
        const auto degree = sizes.front();
        if (degree >= 3 && capacity == sizes.size() * degree) {
            uint32_t difference = 0;
            for (auto size : sizes) {
                difference |= size ^ degree;
            }
            for (size_t i = 0; i < starts.size(); ++i) {
                difference |= starts[i] ^ uint32_t(i * degree);
            }
            if (difference == 0) {
                for (size_t i = 0; i < batches; ++i) {
                    offsets_[i] = i * width_ * degree;
                }
                uniform_        = degree;
                offsets_.back() = capacity;
                return true;
            }
        }

        /*
         * For padded inputs only the selected ranges contribute to output offsets.
         */
        size_t total = 0, previousEnd = 0;
        for (size_t i = 0; i < sizes.size(); ++i) {
            const size_t begin = starts.empty() ? total : starts[i];
            if (sizes[i] < 3 || begin < previousEnd || begin > capacity ||
                sizes[i] > capacity - begin) {
                return false;
            }
            if (i % width_ == 0) {
                offsets_[i / width_] = total;
            }
            total += sizes[i];
            previousEnd = begin + sizes[i];
        }
        offsets_.back() = total;
        return !starts.empty() || total == capacity;
    }

    /**
     * @brief Reports the number of independent face batches.
     * @return Batch count after a successful build.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return offsets_.size() - 1;
    }

    /**
     * @brief Retrieves a packed output prefix excluding source padding.
     * @param batch Batch index or Count() for the total.
     * @return Logical number of preceding corners.
     */
    [[nodiscard]] size_t Offset(size_t batch) const noexcept {
        return offsets_[batch];
    }

    /**
     * @brief Retrieves the constant stride for tightly packed equal-sized faces.
     * @return Degree for uniform packed input, or zero for the general path.
     */
    [[nodiscard]] uint32_t Stride() const noexcept {
        return uniform_;
    }

private:

    /**
     * @brief Constant corner count for a verified packed layout.
     */
    uint32_t uniform_ = 0;

    /**
     * @brief Logical corner prefixes, including the terminal entry.
     */
    std::vector<size_t> offsets_;
};

}

#endif
