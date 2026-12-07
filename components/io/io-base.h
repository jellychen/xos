/**
 * @file io-base.h
 * @brief Declares operations shared by raw, buffered, and text streams.
 */

#ifndef NXR_IO_IO_BASE_H
#define NXR_IO_IO_BASE_H

#include "types.h"

#include <optional>

namespace XOS::IO {

/**
 * @brief Noncopyable stream owner. Coordinate concurrent use externally.
 */
class IOBase {
public:

    /**
     * @brief Construct an open stream.
     */
    IOBase() = default;

    /**
     * @brief Stream identity and cursor state are unique.
     */
    IOBase(const IOBase&) = delete;

    /**
     * @brief Stream identity and cursor state cannot be assigned.
     * @return This stream.
     */
    IOBase& operator=(const IOBase&) = delete;

    /**
     * @brief Destroy the stream. Call Close explicitly to observe errors.
     */
    virtual ~IOBase() = default;

    /**
     * @brief Check whether this stream was closed.
     * @return True after Close.
     */
    [[nodiscard]] bool IsClosed() const noexcept;

    /**
     * @brief Report whether reading is supported on the open stream.
     * @return True for readable streams.
     */
    [[nodiscard]] virtual bool IsReadable() const noexcept;

    /**
     * @brief Report whether writing is supported on the open stream.
     * @return True for writable streams.
     */
    [[nodiscard]] virtual bool IsWritable() const noexcept;

    /**
     * @brief Report whether seeking is supported on the open stream.
     * @return True for seekable streams.
     */
    [[nodiscard]] virtual bool IsSeekable() const noexcept;

    /**
     * @brief Check whether the stream refers to a terminal.
     * @return The terminal status or an error.
     */
    [[nodiscard]] virtual Result<bool> IsTTY() const;

    /**
     * @brief Borrow the stream's native descriptor.
     * @return Descriptor valid while the stream remains open, or an error.
     */
    [[nodiscard]] virtual Result<int> GetDescriptor() const;

    /**
     * @brief Flush pending writes to the next layer.
     * @return Empty status on success or a terminal error.
     */
    [[nodiscard]] virtual std::error_code Flush();

    /**
     * @brief Flush and close the stream. Closing again succeeds.
     * @return Empty status or a flush or close error.
     */
    [[nodiscard]] virtual std::error_code Close();

    /**
     * @brief Reposition the stream.
     * @param offset Signed offset or an opaque text position.
     * @param origin Base for the move.
     * @return New logical position or an error.
     */
    [[nodiscard]] virtual Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN);

    /**
     * @brief Return the current logical cursor.
     * @return Current position or an error.
     */
    [[nodiscard]] virtual Result<std::int64_t> Tell();

    /**
     * @brief Resize the stream without moving its logical cursor.
     * @param size Desired byte or character length, or the current position.
     * @return Resulting length or an error.
     */
    [[nodiscard]] virtual Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {});

protected:

    /**
     * @brief Report a closed stream or an unsupported operation.
     * @return Error suitable for an optional operation without an implementation.
     */
    [[nodiscard]] std::error_code Unavailable() const noexcept;

    /**
     * @brief Disarm the stream after a successful detach or a terminal close.
     */
    void MarkClosed() noexcept;

private:

    /**
     * @brief Set when stream operations can no longer use their backing state.
     */
    bool closed_ = false;
};

}  // namespace XOS::IO

#endif  // NXR_IO_IO_BASE_H
