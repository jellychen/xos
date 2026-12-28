/**
 * @file view.cc
 * @brief Describe multidimensional array bindings without materializing slices.
 */

#include "view.h"

#include "device-memory.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Borrow a dense resident array, including unmapped native buffers.
 * @param memory Allocation retained by the caller throughout submission.
 */
View::View(const Detail::DeviceMemory& memory) noexcept
    : memory_(&memory),
      data_(memory.elements_),
      rank_(1),
      size_(static_cast<std::uint32_t>(memory.size_)) {
    shape_[0]   = size_;
    strides_[0] = 1;
}

/**
 * @brief Borrow a dense array. The caller retains storage through every synchronous use.
 * @param data Flat float storage.
 * @param shape One to four row-major dimensions, defaulting to a single flat axis.
 * @throws std::invalid_argument For invalid dimensions or mismatched storage.
 */
View::View(std::span<float> data, std::initializer_list<std::uint32_t> shape) {
    if (data.size() > UINT32_MAX || shape.size() > 4) {
        throw std::invalid_argument("View exceeds four axes or 32-bit storage");
    }

    data_ = data;
    size_ = static_cast<std::uint32_t>(data.size());
    SetShape(shape);
}

/**
 * @brief Initialize a row-major layout while preserving the physical origin.
 * @param shape Up to four dimensions, empty for a flat array.
 * @throws std::invalid_argument On overflow or incompatible element count.
 */
void View::SetShape(std::span<const std::uint32_t> shape) {
    if (shape.size() > shape_.size()) {
        throw std::invalid_argument("View exceeds four axes");
    }

    /*
     * Initialize unused dimensions to one for device-side unflattening.
     * Bound partial products before any narrowing to device indices.
     */
    shape_.fill(1);
    strides_.fill(0);
    rank_ = shape.empty() ? 1u : static_cast<std::uint32_t>(shape.size());
    if (shape.empty()) {
        shape_[0] = size_;
    } else {
        std::ranges::copy(shape, shape_.begin());
    }
    std::uint64_t size = 1;
    for (auto i = rank_; i > 0; --i) {
        strides_[i - 1] = static_cast<std::int64_t>(size);
        size *= shape_[i - 1];
        if (size > UINT32_MAX) {
            throw std::invalid_argument("View shape exceeds 32-bit indexing");
        }
    }
    if (size != size_) {
        throw std::invalid_argument("View shape does not match storage");
    }
}

/**
 * @brief Count elements including repeated input values.
 * @return Logical element count.
 */
std::uint32_t View::Size() const noexcept {
    return size_;
}

/**
 * @brief Inspect the logical row-major shape.
 * @return Dimensions borrowed for the lifetime of this view.
 */
std::span<const std::uint32_t> View::Shape() const noexcept {
    return std::span(shape_).first(rank_);
}

/**
 * @brief Inspect signed steps in float elements.
 * @return Strides borrowed for the lifetime of this view.
 */
std::span<const std::int64_t> View::Strides() const noexcept {
    return std::span(strides_).first(rank_);
}

/**
 * @brief Inspect the backing interval, including gaps between strided elements.
 * @return Borrowed data starting at the lowest touched address.
 */
std::span<float> View::Storage() const noexcept {
    return data_;
}

/**
 * @brief Test whether a flat index is already a physical offset.
 * @return True for positive row-major order or an empty view.
 */
bool View::IsContiguous() const noexcept {
    /*
     * A singleton dimension never changes the address.
     */
    std::int64_t expected = 1;
    for (auto i = rank_; size_ && i > 0; --i) {
        if (shape_[i - 1] > 1 && strides_[i - 1] != expected) {
            return false;
        }
        expected *= shape_[i - 1];
    }
    return true;
}

/**
 * @brief Detect nonempty views with repeated addresses.
 * @return True when writes could race.
 */
bool View::HasBroadcast() const noexcept {
    for (std::uint32_t i = 0; size_ && i < rank_; ++i) {
        if (shape_[i] > 1 && !strides_[i]) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Exchange two axes without moving elements.
 * @param first First zero-based axis.
 * @param second Second zero-based axis.
 * @return A view borrowing the same interval.
 * @throws std::invalid_argument For an axis outside the shape.
 */
View View::Transpose(std::uint32_t first, std::uint32_t second) const {
    if (first >= rank_ || second >= rank_) {
        throw std::invalid_argument("Invalid transpose axes");
    }
    auto result = *this;
    std::swap(result.shape_[first], result.shape_[second]);
    std::swap(result.strides_[first], result.strides_[second]);
    return result;
}

/**
 * @brief Reverse one axis without moving elements.
 * @param axis Zero-based axis.
 * @return A view with a negated stride.
 * @throws std::invalid_argument For an axis outside the shape.
 */
View View::Flip(std::uint32_t axis) const {
    if (axis >= rank_) {
        throw std::invalid_argument("Invalid flip axis");
    }
    auto result           = *this;
    result.strides_[axis] = -strides_[axis];
    return result;
}

/**
 * @brief Select regularly spaced elements along an axis.
 * @param axis Zero-based axis.
 * @param first First logical coordinate.
 * @param count Number of selected elements, possibly zero.
 * @param step Positive spacing. Use Flip for reversed traversal.
 * @return A view limited to the selected address interval.
 * @throws std::invalid_argument For invalid coordinates or zero spacing.
 */
View View::Slice(std::uint32_t axis, std::uint32_t first, std::uint32_t count, std::uint32_t step)
    const {
    if (axis >= rank_ || !step || first > shape_[axis] ||
        (count && (first == shape_[axis] || count - 1 > (shape_[axis] - 1 - first) / step))) {
        throw std::invalid_argument("Slice exceeds logical extent");
    }

    /*
     * Keep the backing span anchored at the lowest address, even when the
     * selected axis runs backwards. Empty views never form an element pointer.
     */
    auto result         = *this;
    result.shape_[axis] = count;
    if (!size_ || !count) {
        result.data_ = data_.first(0);
        result.size_ = 0;
        return result;
    }
    const auto stride  = strides_[axis];
    const auto spacing = static_cast<std::uint64_t>(stride < 0 ? -stride : stride);
    const auto last    = first + (count - 1) * step;
    const auto low     = stride < 0 ? shape_[axis] - 1 - last : first;
    const auto removed = shape_[axis] - 1 - (last - first);
    /*
     * Native descriptors always bind the entire allocation. A logical
     * offset need not meet Vulkan or WebGPU binding alignment constraints.
     */
    if (memory_) {
        result.offset_ += static_cast<std::uint32_t>(low * spacing);
    } else {
        result.data_ = data_.subspan(
            static_cast<std::size_t>(low * spacing),
            data_.size() - static_cast<std::size_t>(removed * spacing));
    }
    result.size_          = (size_ / shape_[axis]) * count;
    result.strides_[axis] = count > 1 ? stride * step : 0;
    return result;
}

/**
 * @brief Repeat one singleton dimension for read-only access.
 * @param axis Zero-based singleton axis.
 * @param count New logical length.
 * @return A zero-stride view. Repeated writes are rejected at launch.
 * @throws std::invalid_argument For a non-singleton axis or an oversized view.
 */
View View::Broadcast(std::uint32_t axis, std::uint32_t count) const {
    if (axis >= rank_ || shape_[axis] != 1 || std::uint64_t(size_) * count > UINT32_MAX) {
        throw std::invalid_argument("Invalid broadcast axis or count");
    }
    auto result           = *this;
    result.shape_[axis]   = count;
    result.strides_[axis] = 0;
    result.size_          = size_ * count;
    if (!count) {
        result.data_ = data_.first(0);
    }
    return result;
}

/**
 * @brief Regroup contiguous elements into new dimensions.
 * @param shape New row-major shape.
 * @return A dense view of the same storage.
 * @throws std::invalid_argument For strided input or a mismatched shape.
 */
View View::Reshape(std::initializer_list<std::uint32_t> shape) const {
    if (!IsContiguous()) {
        throw std::invalid_argument("Reshape requires contiguous storage");
    }
    auto result = *this;
    result.SetShape(shape);
    return result;
}

}  // namespace XOS::Parallix
