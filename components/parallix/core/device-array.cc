/**
 * @file device-array.cc
 * @brief Retain native arrays between checked kernel or graph submissions.
 */

#include "device-array.h"

#include "device-memory.h"

#include <stdexcept>
#include <utility>

namespace XOS::Parallix {

/**
 * @brief Wrap an allocation belonging to the creating computer.
 * @param memory Initialized allocation and its owning execution context.
 */
DeviceArray::DeviceArray(std::shared_ptr<Detail::DeviceMemory> memory) noexcept
    : memory_(std::move(memory)), view_(*memory_) {
}

/**
 * @brief Inspect the logical length without waiting or reading any element.
 * @return Number of float elements, zero for a moved-from handle.
 */
std::size_t DeviceArray::Size() const noexcept {
    return memory_ ? view_.Size() : 0;
}

/**
 * @brief Wait for queued writes and return a snapshot. The original stays on the device.
 * @return Independent host copy, valid after the handle is released.
 * @throws std::invalid_argument For a moved-from handle.
 * @throws std::runtime_error On device or transfer failure.
 */
std::vector<float> DeviceArray::Get() const {
    std::vector<float> result(Size());
    Get(result);
    return result;
}

/**
 * @brief Fetch only this array into caller-owned storage without consuming the handle.
 * @param result Equal-length host destination.
 * @throws std::invalid_argument For a moved-from handle or incorrect length.
 * @throws std::runtime_error On device or transfer failure.
 */
void DeviceArray::Get(std::span<float> result) const {
    if (!memory_ || Size() != result.size()) {
        throw std::invalid_argument("Invalid device array or read length");
    }
    /*
     * Pack the selected logical elements on the owning device. In
     * particular a small slice never downloads the entire parent array.
     */
    if (!CoversStorage()) {
        if (!result.empty()) {
            Clone().Get(result);
        }
        return;
    }
    const std::lock_guard lock(memory_->owner_->mutex_);
    memory_->owner_->Retire(true);
    memory_->Read(result);
}

/**
 * @brief Check whether a flat transfer spans exactly this logical array.
 * @return True if the entire allocation can be copied in physical order.
 */
bool DeviceArray::CoversStorage() const noexcept {
    return memory_ && view_.Size() == memory_->size_ && !view_.Offset() && view_.IsContiguous();
}

/**
 * @brief Inspect the layout after validating that this handle still owns its allocation.
 * @return Borrowed layout for constructing a new view or copy.
 * @throws std::invalid_argument On a moved-from handle.
 */
const View& DeviceArray::Layout() const {
    if (!memory_) {
        throw std::invalid_argument("Invalid device array");
    }
    return view_;
}

/**
 * @brief Inspect the logical dimensions without reading device memory.
 * @return Values borrowed from this handle, empty after a move.
 */
std::span<const std::uint32_t> DeviceArray::Shape() const noexcept {
    return memory_ ? view_.Shape() : std::span<const std::uint32_t>{};
}

/**
 * @brief Inspect the logical signed strides in floats without reading device memory.
 * @return Values borrowed from this handle, empty after a move.
 */
std::span<const std::int64_t> DeviceArray::Strides() const noexcept {
    return memory_ ? view_.Strides() : std::span<const std::int64_t>{};
}

/**
 * @brief Test for positive row-major order, independent of the start offset.
 * @return True for a valid contiguous or empty view.
 */
bool DeviceArray::IsContiguous() const noexcept {
    return memory_ && view_.IsContiguous();
}

/**
 * @brief Regroup a contiguous view without copying its elements.
 * @param shape New dimensions, optionally with one inferred -1. Empty flattens the view.
 * @return A logical view sharing this array's storage.
 * @throws std::invalid_argument For an invalid handle or incompatible layout.
 */
DeviceArray DeviceArray::Reshape(std::initializer_list<std::int64_t> shape) const {
    const auto& source = Layout();
    if (!source.IsContiguous() || shape.size() > 4) {
        throw std::invalid_argument("Reshape requires contiguous data and at most four axes");
    }

    /*
     * Infer exactly one axis only when the remaining product divides
     * the element count. A zero product gives no unique inferred extent.
     */
    std::array<std::uint32_t, 4> dimensions{};
    std::size_t                  inferred = shape.size();
    std::uint64_t                known    = 1;
    for (std::size_t i = 0; i < shape.size(); ++i) {
        const auto axis = shape.begin()[i];
        if (axis == -1 && inferred == shape.size()) {
            inferred = i;
            continue;
        }
        if (axis < 0 || axis > UINT32_MAX || known * axis > UINT32_MAX) {
            throw std::invalid_argument("Invalid reshape extent");
        }
        dimensions[i] = static_cast<std::uint32_t>(axis);
        known *= dimensions[i];
    }
    if (inferred < shape.size()) {
        if (!known || Size() % known) {
            throw std::invalid_argument("Cannot infer reshape extent");
        }
        dimensions[inferred] = static_cast<std::uint32_t>(Size() / known);
    }
    auto result = *this;
    result.view_.SetShape(std::span(dimensions).first(shape.size()));
    return result;
}

/**
 * @brief Reorder the axes by a complete permutation without moving any elements.
 * @param axes Input axis for each output axis. Omit to reverse their order.
 * @return A view sharing the parent allocation.
 * @throws std::invalid_argument For an invalid permutation or moved-from handle.
 */
DeviceArray DeviceArray::Transpose(std::initializer_list<std::uint32_t> axes) const {
    const auto& source = Layout();
    if (axes.size() && axes.size() != source.rank_) {
        throw std::invalid_argument("Transpose permutation rank mismatch");
    }

    /*
     * Repeated dimensions would alias output lanes. Only a permutation
     * may reorder shape and strides while keeping the same extent.
     */
    auto                result = *this;
    std::array<bool, 4> used{};
    for (std::uint32_t i = 0; i < source.rank_; ++i) {
        const auto axis = axes.size() ? axes.begin()[i] : source.rank_ - 1 - i;
        if (axis >= source.rank_ || used[axis]) {
            throw std::invalid_argument("Invalid transpose permutation");
        }
        used[axis]               = true;
        result.view_.shape_[i]   = source.shape_[axis];
        result.view_.strides_[i] = source.strides_[axis];
    }
    return result;
}

/**
 * @brief Exchange two axes without copying any data.
 * @param first First zero-based axis.
 * @param second Second zero-based axis.
 * @return A logical view sharing this array's storage.
 * @throws std::invalid_argument For an invalid handle or incompatible layout.
 */
DeviceArray DeviceArray::Transpose(std::uint32_t first, std::uint32_t second) const {
    auto result  = *this;
    result.view_ = Layout().Transpose(first, second);
    return result;
}

/**
 * @brief Reverse the logical order along an axis.
 * @param axis Axis to reverse.
 * @return A logical view sharing this array's storage.
 * @throws std::invalid_argument For an invalid handle or incompatible layout.
 */
DeviceArray DeviceArray::Flip(std::uint32_t axis) const {
    auto result  = *this;
    result.view_ = Layout().Flip(axis);
    return result;
}

/**
 * @brief Select a regularly spaced subset while retaining the original allocation.
 * @param axis Zero-based axis.
 * @param first First selected logical coordinate.
 * @param count Number of elements along this axis.
 * @param step Positive spacing between successive elements.
 * @return A logical view sharing this array's storage.
 * @throws std::invalid_argument For an invalid handle or incompatible layout.
 */
DeviceArray DeviceArray::Slice(
    std::uint32_t axis,
    std::uint32_t first,
    std::uint32_t count,
    std::uint32_t step) const {
    auto result  = *this;
    result.view_ = Layout().Slice(axis, first, count, step);
    return result;
}

/**
 * @brief Repeat a singleton dimension for read-only use.
 * @param axis Singleton axis.
 * @param count Number of repetitions.
 * @return A logical view sharing this array's storage.
 * @throws std::invalid_argument For an invalid handle or incompatible layout.
 */
DeviceArray DeviceArray::Broadcast(std::uint32_t axis, std::uint32_t count) const {
    auto result  = *this;
    result.view_ = Layout().Broadcast(axis, count);
    return result;
}

/**
 * @brief Copy logical elements into an independent contiguous array on the same device.
 * @return A dense copy of the original shape, ready for subsequent device work.
 * @throws std::invalid_argument For an invalid handle or allocation size.
 * @throws std::runtime_error On device failure.
 */
DeviceArray DeviceArray::Clone() const {
    const auto& source = Layout();
    DeviceArray result(Detail::DeviceMemory::Allocate(memory_->owner_, Size()));
    result.view_.SetShape(source.Shape());
    if (Size()) {
        memory_->owner_->Copy(source, result.view_);
    }
    return result;
}

/**
 * @brief Obtain a row-major array on the same device.
 * @return This view when already contiguous, otherwise an independent dense copy.
 * @throws std::invalid_argument For an invalid handle or allocation size.
 * @throws std::runtime_error On device failure.
 */
DeviceArray DeviceArray::Contiguous() const {
    return IsContiguous() ? *this : Clone();
}

}  // namespace XOS::Parallix
