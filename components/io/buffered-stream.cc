/**
 * @file buffered-stream.cc
 * @brief Implements read-ahead, write buffering, and logical cursor reconciliation.
 */

#include "buffered-stream.h"

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace XOS::IO {

/**
 * @brief Check requested capabilities before allocating buffers.
 * @param raw Owned underlying stream.
 * @param capacity Buffer capacity in bytes.
 * @param readable Whether the wrapper supports reads.
 * @param writable Whether the wrapper supports writes.
 * @throws std::invalid_argument On incompatible capabilities or capacity.
 */
BufferedStream::BufferedStream(
    std::unique_ptr<BinaryIOBase> raw,
    std::size_t                   capacity,
    bool                          readable,
    bool                          writable)
    : raw_(std::move(raw)), capacity_(capacity), readable_(readable), writable_(writable) {
    if (!raw_ || raw_->IsClosed() || capacity == 0 || (readable && !raw_->IsReadable()) ||
        (writable && !raw_->IsWritable()) || (readable && writable && !raw_->IsSeekable())) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::invalid_argument("incompatible binary stream or buffer capacity");
#else
        std::terminate();
#endif
    }
    if (readable_) {
        read_buffer_.resize(capacity_);
    }
    if (writable_) {
        write_buffer_.reserve(capacity_);
    }
}

/**
 * @brief Flush and close an open wrapper.
 */
BufferedStream::~BufferedStream() {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    // User-defined raw streams may throw during shutdown. Their owners still unwind normally.
    try {
        static_cast<void>(Close());
    } catch (...) {
    }
#else
    static_cast<void>(Close());
#endif
}

/**
 * @brief Query the open read capability.
 * @return True for a reader that is still open.
 */
bool BufferedStream::IsReadable() const noexcept {
    return !IsClosed() && readable_;
}

/**
 * @brief Query the open write capability.
 * @return True for a writer that is still open.
 */
bool BufferedStream::IsWritable() const noexcept {
    return !IsClosed() && writable_;
}

/**
 * @brief Query the wrapped cursor capability.
 * @return True if seeking is supported.
 */
bool BufferedStream::IsSeekable() const noexcept {
    return !IsClosed() && raw_->IsSeekable();
}

/**
 * @brief Forward the terminal query.
 * @return Terminal status or the stream error.
 */
Result<bool> BufferedStream::IsTTY() const {
    return IsClosed() ? Result<bool>::Failure(Unavailable()) : raw_->IsTTY();
}

/**
 * @brief Forward the descriptor query.
 * @return Borrowed descriptor or the stream error.
 */
Result<int> BufferedStream::GetDescriptor() const {
    return IsClosed() ? Result<int>::Failure(Unavailable()) : raw_->GetDescriptor();
}

/**
 * @brief Give the caller borrowed access to the underlying stream.
 * @return Underlying stream or null.
 */
BinaryIOBase* BufferedStream::GetRaw() noexcept {
    return raw_.get();
}

/**
 * @brief Transfer raw ownership after successfully flushing.
 * @return Owned raw stream or an error.
 */
Result<std::unique_ptr<BinaryIOBase>> BufferedStream::Detach() {
    using Return = Result<std::unique_ptr<BinaryIOBase>>;
    if (const auto error = Flush()) {
        return Return::Failure(error);
    }
    ClearRead();
    MarkClosed();
    return Return::Success(std::move(raw_));
}

/**
 * @brief Fill an empty window and inspect the available bytes.
 * @return Copy of the pending bytes or an error.
 */
Result<Bytes> BufferedStream::Peek() {
    if (!IsReadable()) {
        return Result<Bytes>::Failure(Unavailable());
    }
    if (!write_buffer_.empty()) {
        if (const auto error = Drain()) {
            return Result<Bytes>::Failure(error);
        }
    }
    FillRead();
    if (read_start_ == read_end_) {
        const auto error = std::exchange(read_error_, {});
        if (error && !WouldBlock(error)) {
            return Result<Bytes>::Failure(error);
        }
    }
    const auto available = std::span(read_buffer_).subspan(read_start_, read_end_ - read_start_);
    return Result<Bytes>::Success(Bytes(available.begin(), available.end()));
}

/**
 * @brief Repeatedly use cached and raw reads until the request is satisfied.
 * @param output Borrowed destination.
 * @return Progress and status.
 */
Transfer BufferedStream::ReadInto(std::span<std::byte> output) {
    if (!IsReadable()) {
        return {0, Unavailable()};
    }
    Transfer total;
    while (total.count_ < output.size()) {
        const auto step = Read1Into(output.subspan(total.count_));
        total.count_ += step.count_;
        if (step.error_ || step.count_ == 0) {
            total.error_ = step.error_;
            break;
        }
    }
    return total;
}

/**
 * @brief Consume buffered input or issue one raw read.
 * @param output Borrowed writable storage.
 * @return Progress and status.
 */
Transfer BufferedStream::Read1Into(std::span<std::byte> output) {
    if (!IsReadable()) {
        return {0, Unavailable()};
    }
    if (output.empty()) {
        return {};
    }
    if (!write_buffer_.empty()) {
        if (const auto error = Drain()) {
            return {0, error};
        }
    }
    // Large reads bypass the read-ahead copy when there is no pending window.
    if (read_start_ == read_end_ && !read_error_ && output.size() >= capacity_) {
        return raw_->Read1Into(output);
    }
    FillRead();
    return ConsumeRead(output);
}

/**
 * @brief Search buffered byte ranges for a line ending.
 * @param size Maximum bytes to consume.
 * @return Line contents or a terminal error.
 */
Result<Bytes> BufferedStream::ReadLine(std::size_t size) {
    if (!IsReadable()) {
        return Result<Bytes>::Failure(Unavailable());
    }
    if (!write_buffer_.empty()) {
        if (const auto error = Drain()) {
            return Result<Bytes>::Failure(error);
        }
    }
    Bytes line;
    while (line.size() < size) {
        FillRead();
        const auto window =
            std::span(read_buffer_)
                .subspan(read_start_, std::min(read_end_ - read_start_, size - line.size()));
        const auto newline  = std::ranges::find(window, std::byte{'\n'});
        const bool complete = newline != window.end();
        const auto last     = complete ? newline + 1 : window.end();
        line.insert(line.end(), window.begin(), last);
        read_start_ += static_cast<std::size_t>(last - window.begin());
        if (read_start_ == read_end_) {
            const auto error = std::exchange(read_error_, {});
            if (error && (!WouldBlock(error) || line.empty())) {
                return Result<Bytes>::Failure(error);
            }
            if (error) {
                break;
            }
        }
        if (complete || window.empty()) {
            break;
        }
    }
    return Result<Bytes>::Success(std::move(line));
}

/**
 * @brief Buffer new input, keeping unwritten bytes after a partial flush.
 * @param input Borrowed bytes.
 * @return Total accepted bytes and the first terminal error.
 */
Transfer BufferedStream::Write(std::span<const std::byte> input) {
    if (!IsWritable()) {
        return {0, Unavailable()};
    }
    if (input.empty()) {
        return {};
    }
    if (const auto error = RewindRead()) {
        return {0, error};
    }
    Transfer total;
    while (!input.empty()) {
        if (write_buffer_.size() == capacity_) {
            total.error_ = Drain();
        }
        const auto count = std::min(input.size(), capacity_ - write_buffer_.size());
        if (!total.error_ || WouldBlock(total.error_)) {
            write_buffer_.insert(write_buffer_.end(), input.begin(), input.begin() + count);
            total.count_ += count;
        }
        if (total.error_) {
            break;
        }
        input = input.subspan(count);
    }
    return total;
}

/**
 * @brief Drain pending bytes and forward flush.
 * @return First error or an empty status.
 */
std::error_code BufferedStream::Flush() {
    if (IsClosed()) {
        return Unavailable();
    }
    if (const auto error = Drain()) {
        return error;
    }
    return raw_->Flush();
}

/**
 * @brief Flush the buffer and finish the raw stream.
 * @return First flush or close error.
 */
std::error_code BufferedStream::Close() {
    if (IsClosed()) {
        return {};
    }
    const auto flushError = Flush();
    const auto closeError = raw_->Close();
    MarkClosed();
    return flushError ? flushError : closeError;
}

/**
 * @brief Seek using the logical current cursor for relative offsets.
 * @param offset Signed byte offset.
 * @param origin Seek origin.
 * @return Updated position or an error.
 */
Result<std::int64_t> BufferedStream::Seek(std::int64_t offset, SeekOrigin origin) {
    if (!IsSeekable()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    if (const auto error = Drain()) {
        return Result<std::int64_t>::Failure(error);
    }
    if (origin == SeekOrigin::CURRENT) {
        const auto unread = static_cast<std::int64_t>(read_end_ - read_start_);
        if (offset < std::numeric_limits<std::int64_t>::min() + unread) {
            return Result<std::int64_t>::Failure(std::make_error_code(std::errc::value_too_large));
        }
        offset -= unread;
    }
    const auto position = raw_->Seek(offset, origin);
    if (position) {
        ClearRead();
    }
    return position;
}

/**
 * @brief Account for prefetched and pending bytes when reporting the cursor.
 * @return Logical byte position or an error.
 */
Result<std::int64_t> BufferedStream::Tell() {
    if (IsClosed()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    const auto rawPosition = raw_->Tell();
    if (!rawPosition) {
        return rawPosition;
    }
    const auto position =
        rawPosition.GetValue() - static_cast<std::int64_t>(read_end_ - read_start_);
    if (position < 0 ||
        std::cmp_greater(
            write_buffer_.size(), std::numeric_limits<std::int64_t>::max() - position)) {
        return Result<std::int64_t>::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Result<std::int64_t>::Success(
        position + static_cast<std::int64_t>(write_buffer_.size()));
}

/**
 * @brief Synchronize all buffered positions before resizing.
 * @param size New byte length or the current logical cursor.
 * @return Resulting length or an error.
 */
Result<std::int64_t> BufferedStream::Truncate(std::optional<std::int64_t> size) {
    if (!IsWritable()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    if (const auto error = Drain()) {
        return Result<std::int64_t>::Failure(error);
    }
    if (const auto error = RewindRead()) {
        return Result<std::int64_t>::Failure(error);
    }
    return raw_->Truncate(size);
}

/**
 * @brief Submit pending output and retain the unwritten suffix if an operation fails.
 * @return Terminal status or success.
 */
std::error_code BufferedStream::Drain() {
    std::size_t     sent = 0;
    std::error_code error;
    while (sent < write_buffer_.size()) {
        const auto step = raw_->Write(std::span<const std::byte>(write_buffer_).subspan(sent));
        sent += step.count_;
        if (step.error_ || step.count_ == 0) {
            error = step.error_ ? step.error_ : std::make_error_code(std::errc::io_error);
            break;
        }
    }
    write_buffer_.erase(write_buffer_.begin(), write_buffer_.begin() + sent);
    return error;
}

/**
 * @brief Rewind the physical cursor for an upcoming write or truncate.
 * @return Empty status or a seek error.
 */
std::error_code BufferedStream::RewindRead() {
    if (read_start_ != read_end_) {
        const auto distance = static_cast<std::int64_t>(read_end_ - read_start_);
        const auto position = raw_->Seek(-distance, SeekOrigin::CURRENT);
        if (!position) {
            return position.GetError();
        }
    }
    ClearRead();
    return {};
}

/**
 * @brief Invalidate read-ahead after a successful cursor change.
 */
void BufferedStream::ClearRead() noexcept {
    read_start_ = 0;
    read_end_   = 0;
    read_error_.clear();
}

/**
 * @brief Load an empty read buffer and retain any terminal status behind the new bytes.
 */
void BufferedStream::FillRead() {
    if (read_start_ == read_end_ && !read_error_) {
        const auto step = raw_->Read1Into(read_buffer_);
        read_start_     = 0;
        read_end_       = step.count_;
        read_error_     = step.error_;
    }
}

/**
 * @brief Copy the unread prefix and report any error whose bytes have been consumed.
 * @param output Borrowed writable destination.
 * @return Bytes copied and deferred status.
 */
Transfer BufferedStream::ConsumeRead(std::span<std::byte> output) {
    const auto count = std::min(output.size(), read_end_ - read_start_);
    const auto bytes = std::span(read_buffer_).subspan(read_start_, count);
    std::ranges::copy(bytes, output.begin());
    read_start_ += count;
    return {count, read_start_ == read_end_ ? std::exchange(read_error_, {}) : std::error_code{}};
}

}  // namespace XOS::IO
