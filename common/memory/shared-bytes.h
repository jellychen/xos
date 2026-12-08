/**
 * @file shared-bytes.h
 * @brief Shares ownership of immutable byte storage and its slices.
 */

#ifndef COMMON_MEMORY_SHARED_BYTES_H
#define COMMON_MEMORY_SHARED_BYTES_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace XOS::Common {

/**
 * @brief Reference-counted immutable byte storage with zero-copy slices.
 * @details Copies retain shared ownership. Concurrent reads are safe after publication.
 */
class SharedBytes final {
public:

    /**
     * @brief Construct empty byte storage.
     */
    SharedBytes() noexcept = default;

    /**
     * @brief Transfer an existing buffer without copying its bytes.
     * @param bytes Owned vector whose previous mutable aliases must no longer be used.
     * @return Immutable shared buffer.
     * @throws std::bad_alloc If the shared owner cannot be allocated.
     */
    [[nodiscard]] static SharedBytes Take(std::vector<std::uint8_t>&& bytes) {
        const auto length = bytes.size();
        return SharedBytes(
            std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes)), 0, length);
    }

    /**
     * @brief Explicitly copy bytes from a borrowed span into shared storage.
     * @param bytes Input to copy.
     * @return Independently owned immutable data.
     * @throws std::bad_alloc If allocation fails.
     */
    [[nodiscard]] static SharedBytes Copy(std::span<const std::uint8_t> bytes) {
        if (bytes.empty()) {
            return {};
        }
        return Take(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    }

    /**
     * @brief Borrow the selected portion of the owned buffer.
     * @return View valid while an owner of the underlying memory remains alive.
     */
    [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept {
        if (!storage_) {
            return {};
        }
        return std::span(*storage_).subspan(offset_, length_);
    }

    /**
     * @brief Share a subrange of the current slice without allocating.
     * @param offset Byte offset relative to this slice.
     * @param count Number of bytes to retain.
     * @return New shared owner of the requested slice, or no value if out of range.
     */
    [[nodiscard]] std::optional<SharedBytes> Slice(std::size_t offset, std::size_t count)
        const noexcept {
        const auto available = Bytes().size();
        if (offset > available || count > available - offset) {
            return std::nullopt;
        }
        if (!storage_) {
            return SharedBytes{};
        }
        return SharedBytes(storage_, offset_ + offset, count);
    }

private:

    /**
     * @brief Attach an owner to an already validated byte subrange.
     * @param storage Shared immutable buffer.
     * @param offset Starting offset into storage.
     * @param length Number of bytes in the slice.
     */
    SharedBytes(
        std::shared_ptr<const std::vector<std::uint8_t>> storage,
        std::size_t                                      offset,
        std::size_t                                      length) noexcept
        : storage_(std::move(storage)), offset_(offset), length_(length) {
    }

    /**
     * @brief Shared immutable complete buffer.
     */
    std::shared_ptr<const std::vector<std::uint8_t>> storage_;

    // Offset and length identify the selected range within storage_.

    /**
     * @brief Byte offset into the retained backing storage.
     */
    std::size_t offset_ = 0;

    /**
     * @brief Number of bytes exposed by this slice.
     */
    std::size_t length_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_SHARED_BYTES_H
