/**
 * @file bytes-io.h
 * @brief Implements a seekable binary stream backed by memory.
 */

#ifndef NXR_IO_BYTES_IO_H
#define NXR_IO_BYTES_IO_H

#include "buffer-view.h"
#include "buffered-io-base.h"

namespace XOS::IO {

/**
 * @brief Owned byte stream with a logical cursor and optional pinned views.
 */
class BytesIO final : public BufferedIOBase {
public:

    /**
     * @brief Copy the initial bytes into an open stream at position zero.
     * @param initial Borrowed initial contents.
     */
    explicit BytesIO(std::span<const std::byte> initial = {});

    /**
     * @brief Check open read access.
     * @return True until close.
     */
    [[nodiscard]] bool IsReadable() const noexcept override;

    /**
     * @brief Check open write access.
     * @return True until close.
     */
    [[nodiscard]] bool IsWritable() const noexcept override;

    /**
     * @brief Check open seek access.
     * @return True until close.
     */
    [[nodiscard]] bool IsSeekable() const noexcept override;

    /**
     * @brief Read bytes at the current cursor.
     * @param output Borrowed destination.
     * @return Number copied and terminal status.
     */
    [[nodiscard]] Transfer ReadInto(std::span<std::byte> output) override;

    /**
     * @brief Read through LF directly from the backing memory.
     * @param size Maximum bytes, including the newline.
     * @return Owned line or a closed-stream error.
     */
    [[nodiscard]] Result<Bytes> ReadLine(std::size_t size = kReadAll) override;

    /**
     * @brief Overwrite bytes or extend the backing memory.
     * @param input Borrowed source bytes.
     * @return Number consumed and terminal status.
     */
    [[nodiscard]] Transfer Write(std::span<const std::byte> input) override;

    /**
     * @brief Change the logical cursor without extending storage.
     * @param offset Signed byte offset.
     * @param origin Base for the movement.
     * @return New cursor or an error.
     */
    [[nodiscard]] Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN) override;

    /**
     * @brief Shrink the memory stream without moving its cursor.
     * @param size Requested length or the current cursor.
     * @return Requested length or an error. A larger length leaves storage unchanged.
     */
    [[nodiscard]] Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {}) override;

    /**
     * @brief Copy all current bytes without moving the cursor.
     * @return Owned bytes or a closed-stream error.
     */
    [[nodiscard]] Result<Bytes> GetValue() const;

    /**
     * @brief Export writable storage and prevent changes to its allocation.
     * @return Owned view or a closed-stream error.
     */
    [[nodiscard]] Result<BufferView> GetBuffer() const;

    /**
     * @brief Release storage when no exported views remain.
     * @return Empty status or device_or_resource_busy if a view still pins the bytes.
     */
    [[nodiscard]] std::error_code Close() override;

private:

    /**
     * @brief Backing allocation shared only with exported views.
     */
    std::shared_ptr<Bytes> bytes_;

    /**
     * @brief Logical cursor in bytes, possibly beyond the current length.
     */
    std::int64_t position_ = 0;
};

}  // namespace XOS::IO

#endif  // NXR_IO_BYTES_IO_H
