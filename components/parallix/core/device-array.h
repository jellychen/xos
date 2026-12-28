/**
 * @file device-array.h
 * @brief Keep shared float arrays and their logical views alive across launches on one computer.
 */

#ifndef PARALLIX_CORE_DEVICE_ARRAY_H
#define PARALLIX_CORE_DEVICE_ARRAY_H

#include "view.h"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace XOS::Parallix {
namespace Detail {
struct DeviceMemory;
}

/**
 * @brief Shared device allocation. Copying the handle never copies elements.
 */
class DeviceArray final {
public:

    /**
     * @brief Inspect the logical length without waiting or reading any element.
     * @return Number of float elements, zero for a moved-from handle.
     */
    [[nodiscard]] std::size_t Size() const noexcept;

    /**
     * @brief Wait for queued writes and return a snapshot. The original stays on the device.
     * @return Independent host copy, valid after the handle is released.
     * @throws std::invalid_argument For a moved-from handle.
     * @throws std::runtime_error On device or transfer failure.
     */
    [[nodiscard]] std::vector<float> Get() const;

    /**
     * @brief Fetch only this array into caller-owned storage without consuming the handle.
     * @param result Equal-length host destination.
     * @throws std::invalid_argument For a moved-from handle or incorrect length.
     * @throws std::runtime_error On device or transfer failure.
     */
    void Get(std::span<float> result) const;

    /**
     * @brief Inspect the logical dimensions without reading device memory.
     * @return Values borrowed from this handle, empty after a move.
     */
    [[nodiscard]] std::span<const std::uint32_t> Shape() const noexcept;

    /**
     * @brief Inspect the logical signed strides in floats without reading device memory.
     * @return Values borrowed from this handle, empty after a move.
     */
    [[nodiscard]] std::span<const std::int64_t> Strides() const noexcept;

    /**
     * @brief Test for positive row-major order, independent of the start offset.
     * @return True for a valid contiguous or empty view.
     */
    [[nodiscard]] bool IsContiguous() const noexcept;

    /**
     * @brief Regroup a contiguous view without copying its elements.
     * @param shape New dimensions, optionally with one inferred -1. Empty flattens the view.
     * @return A logical view sharing this array's storage.
     * @throws std::invalid_argument For an invalid handle or incompatible layout.
     */
    [[nodiscard]] DeviceArray Reshape(std::initializer_list<std::int64_t> shape) const;

    /**
     * @brief Reorder the axes by a complete permutation without moving any elements.
     * @param axes Input axis for each output axis. Omit to reverse their order.
     * @return A view sharing the parent allocation.
     * @throws std::invalid_argument For an invalid permutation or moved-from handle.
     */
    [[nodiscard]] DeviceArray Transpose(std::initializer_list<std::uint32_t> axes = {}) const;

    /**
     * @brief Exchange two axes without copying any data.
     * @param first First zero-based axis.
     * @param second Second zero-based axis.
     * @return A logical view sharing this array's storage.
     * @throws std::invalid_argument For an invalid handle or incompatible layout.
     */
    [[nodiscard]] DeviceArray Transpose(std::uint32_t first, std::uint32_t second) const;

    /**
     * @brief Reverse the logical order along an axis.
     * @param axis Axis to reverse.
     * @return A logical view sharing this array's storage.
     * @throws std::invalid_argument For an invalid handle or incompatible layout.
     */
    [[nodiscard]] DeviceArray Flip(std::uint32_t axis) const;

    /**
     * @brief Select a regularly spaced subset while retaining the original allocation.
     * @param axis Zero-based axis.
     * @param first First selected logical coordinate.
     * @param count Number of elements along this axis.
     * @param step Positive spacing between successive elements.
     * @return A logical view sharing this array's storage.
     * @throws std::invalid_argument For an invalid handle or incompatible layout.
     */
    [[nodiscard]] DeviceArray Slice(
        std::uint32_t axis,
        std::uint32_t first,
        std::uint32_t count,
        std::uint32_t step = 1) const;

    /**
     * @brief Repeat a singleton dimension for read-only use.
     * @param axis Singleton axis.
     * @param count Number of repetitions.
     * @return A logical view sharing this array's storage.
     * @throws std::invalid_argument For an invalid handle or incompatible layout.
     */
    [[nodiscard]] DeviceArray Broadcast(std::uint32_t axis, std::uint32_t count) const;

    /**
     * @brief Copy logical elements into an independent contiguous array on the same device.
     * @return A dense copy of the original shape, ready for subsequent device work.
     * @throws std::invalid_argument For an invalid handle or allocation size.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] DeviceArray Clone() const;

    /**
     * @brief Obtain a row-major array on the same device.
     * @return This view when already contiguous, otherwise an independent dense copy.
     * @throws std::invalid_argument For an invalid handle or allocation size.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] DeviceArray Contiguous() const;

private:

    friend class Computer;
    friend class Tape;

    /**
     * @brief Wrap an allocation belonging to the creating computer.
     * @param memory Initialized allocation and its owning execution context.
     */
    explicit DeviceArray(std::shared_ptr<Detail::DeviceMemory> memory) noexcept;

    /**
     * @brief Retain both the native buffer and the identity of its owner.
     */
    std::shared_ptr<Detail::DeviceMemory> memory_;

    /**
     * @brief Logical shape, strides and offset. The allocation above owns its lifetime.
     */
    View view_;

    /**
     * @brief Check whether a flat transfer spans exactly this logical array.
     * @return True if the entire allocation can be copied in physical order.
     */
    [[nodiscard]] bool CoversStorage() const noexcept;

    /**
     * @brief Inspect the layout after validating that this handle still owns its allocation.
     * @return Borrowed layout for constructing a new view or copy.
     * @throws std::invalid_argument On a moved-from handle.
     */
    [[nodiscard]] const View& Layout() const;
};

}  // namespace XOS::Parallix

#endif
