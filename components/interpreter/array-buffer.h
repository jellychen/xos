/**
 * @file array-buffer.h
 * @brief Pins writable JavaScript ArrayBuffer storage without copying the payload.
 */

#ifndef COMPONENTS_INTERPRETER_ARRAY_BUFFER_H
#define COMPONENTS_INTERPRETER_ARRAY_BUFFER_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace XOS::Interpreter {

namespace Detail {
class Runtime;
}  // namespace Detail

/**
 * @brief Shared access to the fixed storage of a JavaScript ArrayBuffer.
 * @details Copies share the bytes. Keep a copy alive while using its pointer or span. JS and
 *          native writes require synchronization. Detachment leaves this original storage live.
 */
class ArrayBuffer final {
public:

    /**
     * @brief Create an empty view for later assignment.
     */
    ArrayBuffer() noexcept = default;

    /**
     * @brief Borrow the first byte until the last owner of this storage is released.
     * @return Writable address, possibly null when the byte count is zero.
     */
    [[nodiscard]] std::uint8_t* Data() const& noexcept {
        return storage_ ? data_ : nullptr;
    }

    /**
     * @brief Prevent an address from escaping a temporary owner.
     */
    std::uint8_t* Data() const&& = delete;

    /**
     * @brief Read the fixed length of this allocation.
     * @return Accessible byte count, zero for an empty or moved-from view.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return storage_ ? size_ : 0;
    }

    /**
     * @brief Borrow the entire byte range while retaining this owner.
     * @return Writable span into the same allocation as Data().
     */
    [[nodiscard]] std::span<std::uint8_t> Bytes() const& noexcept {
        return {Data(), Size()};
    }

    /**
     * @brief Prevent a span from escaping a temporary owner.
     */
    std::span<std::uint8_t> Bytes() const&& = delete;

private:

    friend class Detail::Runtime;

    /**
     * @brief Pin storage supplied by the active backend.
     * @param storage Backing store independent of the JavaScript context.
     * @param data Address of the first byte in this store.
     * @param size Number of valid bytes starting at data.
     */
    ArrayBuffer(std::shared_ptr<void> storage, void* data, std::size_t size) noexcept
        : storage_(std::move(storage)), data_(static_cast<std::uint8_t*>(data)), size_(size) {
    }

    /**
     * @brief Shared allocation, without a strong reference to any JS object or context.
     */
    std::shared_ptr<void> storage_;

    /**
     * @brief Byte address and count at the time the fixed buffer was acquired.
     */
    std::uint8_t* data_ = nullptr;
    std::size_t   size_ = 0;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_ARRAY_BUFFER_H
