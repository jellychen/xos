/**
 * @file storage.h
 * @brief Describe the byte ranges shared by native device uploads and readbacks.
 */

#ifndef PARALLIX_CORE_STORAGE_H
#define PARALLIX_CORE_STORAGE_H

#include "dispatch.h"

#include <cstddef>

namespace XOS::Parallix::Detail {

/**
 * @brief Borrow a host array or a persistent device binding during submission.
 */
struct Storage {
    /**
     * @brief Contiguous host bytes, empty for a device-only allocation.
     */
    std::span<std::byte> bytes_;

    /**
     * @brief A visible write, requiring readback only for borrowed host storage.
     */
    bool writable_;

    /**
     * @brief Whether this allocation needs the initial host contents.
     */
    bool upload_ = true;

    /**
     * @brief Existing device allocation, or null for ordinary host arrays.
     */
    const DeviceMemory* memory_ = nullptr;

    /**
     * @brief Measure the active byte extent even for unmapped GPU buffers.
     * @return Number of bytes required by a native storage binding.
     */
    [[nodiscard]] std::size_t Size() const noexcept;

    /**
     * @brief Resolve a native allocation for a checked floating view.
     * @param view Internal view created by the owning computer.
     * @return Borrowed allocation, null for a normal host view.
     */
    [[nodiscard]] static const DeviceMemory* Memory(const View& view) noexcept {
        return view.memory_;
    }

    /**
     * @brief Check whether two logical slots only read from a shared allocation.
     * @param first Native view with graph-wide access metadata.
     * @param second Other native view of the same allocation.
     * @return True when neither slot can change the underlying data.
     */
    [[nodiscard]] static bool CanShare(const View& first, const View& second) noexcept {
        return first.read_only_ && second.read_only_;
    }
};

/**
 * @brief Order validated ranges by device binding slot.
 * @param kernel Frozen declaration order.
 * @param dispatch Borrowed host views.
 * @param limit Maximum bytes per storage buffer.
 * @return Borrowed ranges valid until the end of submission.
 * @throws std::length_error For an oversized device buffer.
 */
[[nodiscard]] std::vector<Storage>
BindStorage(const Kernel& kernel, const Dispatch& dispatch, std::uint64_t limit);

}  // namespace XOS::Parallix::Detail

#endif
