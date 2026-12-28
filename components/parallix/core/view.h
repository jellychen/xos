/**
 * @file view.h
 * @brief Describe multidimensional array bindings without materializing slices.
 */

#ifndef PARALLIX_CORE_VIEW_H
#define PARALLIX_CORE_VIEW_H

#include <array>
#include <cstdint>
#include <initializer_list>
#include <span>

namespace XOS::Parallix {
namespace Detail {
struct DeviceMemory;
struct Storage;
}

/**
 * @brief Borrow a float array with up to four axes. Shape changes never copy the underlying data.
 */
class View final {
public:

    /**
     * @brief Borrow a dense array. The caller retains storage through every synchronous use.
     * @param data Flat float storage.
     * @param shape One to four row-major dimensions, defaulting to a single flat axis.
     * @throws std::invalid_argument For invalid dimensions or mismatched storage.
     */
    explicit View(std::span<float> data, std::initializer_list<std::uint32_t> shape = {});

    /**
     * @brief Count elements including repeated input values.
     * @return Logical element count.
     */
    [[nodiscard]] std::uint32_t Size() const noexcept;

    /**
     * @brief Inspect the logical row-major shape.
     * @return Dimensions borrowed for the lifetime of this view.
     */
    [[nodiscard]] std::span<const std::uint32_t> Shape() const noexcept;

    /**
     * @brief Inspect signed steps in float elements.
     * @return Strides borrowed for the lifetime of this view.
     */
    [[nodiscard]] std::span<const std::int64_t> Strides() const noexcept;

    /**
     * @brief Inspect the backing interval, including gaps between strided elements.
     * @return Borrowed data starting at the lowest touched address.
     */
    [[nodiscard]] std::span<float> Storage() const noexcept;

    /**
     * @brief Inspect the lowest addressed element relative to the native binding.
     * @return Element offset, always zero for host views with a rebased span.
     */
    [[nodiscard]] std::uint32_t Offset() const noexcept {
        return offset_;
    }

    /**
     * @brief Test whether a flat index is already a physical offset.
     * @return True for positive row-major order or an empty view.
     */
    [[nodiscard]] bool IsContiguous() const noexcept;

    /**
     * @brief Detect nonempty views with repeated addresses.
     * @return True when writes could race.
     */
    [[nodiscard]] bool HasBroadcast() const noexcept;

    /**
     * @brief Exchange two axes without moving elements.
     * @param first First zero-based axis.
     * @param second Second zero-based axis.
     * @return A view borrowing the same interval.
     * @throws std::invalid_argument For an axis outside the shape.
     */
    [[nodiscard]] View Transpose(std::uint32_t first = 0, std::uint32_t second = 1) const;

    /**
     * @brief Reverse one axis without moving elements.
     * @param axis Zero-based axis.
     * @return A view with a negated stride.
     * @throws std::invalid_argument For an axis outside the shape.
     */
    [[nodiscard]] View Flip(std::uint32_t axis) const;

    /**
     * @brief Select regularly spaced elements along an axis.
     * @param axis Zero-based axis.
     * @param first First logical coordinate.
     * @param count Number of selected elements, possibly zero.
     * @param step Positive spacing. Use Flip for reversed traversal.
     * @return A view limited to the selected address interval.
     * @throws std::invalid_argument For invalid coordinates or zero spacing.
     */
    [[nodiscard]] View Slice(
        std::uint32_t axis,
        std::uint32_t first,
        std::uint32_t count,
        std::uint32_t step = 1) const;

    /**
     * @brief Repeat one singleton dimension for read-only access.
     * @param axis Zero-based singleton axis.
     * @param count New logical length.
     * @return A zero-stride view. Repeated writes are rejected at launch.
     * @throws std::invalid_argument For a non-singleton axis or an oversized view.
     */
    [[nodiscard]] View Broadcast(std::uint32_t axis, std::uint32_t count) const;

    /**
     * @brief Regroup contiguous elements into new dimensions.
     * @param shape New row-major shape.
     * @return A dense view of the same storage.
     * @throws std::invalid_argument For strided input or a mismatched shape.
     */
    [[nodiscard]] View Reshape(std::initializer_list<std::uint32_t> shape) const;

private:

    friend class Computer;
    friend class DeviceArray;
    friend class Tape;
    friend struct Detail::Storage;

    /**
     * @brief Borrow a dense resident array, including unmapped native buffers.
     * @param memory Allocation retained by the caller throughout submission.
     */
    explicit View(const Detail::DeviceMemory& memory) noexcept;

    /**
     * @brief Initialize a row-major layout while preserving the physical origin.
     * @param shape Up to four dimensions, empty for a flat array.
     * @throws std::invalid_argument On overflow or incompatible element count.
     */
    void SetShape(std::span<const std::uint32_t> shape);

    /**
     * @brief Distance from the fixed device buffer base to the lowest addressed float.
     */
    std::uint32_t offset_ = 0;

    /**
     * @brief True only when no kernel in the current batch writes this binding.
     */
    bool read_only_ = false;

    /**
     * @brief Internal native allocation, borrowed only during resident submission.
     */
    const Detail::DeviceMemory* memory_ = nullptr;

    /**
     * @brief Rebased host interval or full device mapping when available.
     */
    std::span<float> data_;

    /**
     * @brief Logical dimensions with unused axes padded to one.
     */
    std::array<std::uint32_t, 4> shape_{1, 1, 1, 1};

    /**
     * @brief Signed physical steps measured in elements.
     */
    std::array<std::int64_t, 4> strides_{};

    /**
     * @brief Number of active axes.
     */
    std::uint32_t rank_{};

    /**
     * @brief Logical element count, independent of physical storage length.
     */
    std::uint32_t size_{};
};

}  // namespace XOS::Parallix

#endif
