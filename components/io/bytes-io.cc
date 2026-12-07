/**
 * @file bytes-io.cc
 * @brief Implements byte memory operations and pinned view lifetime.
 */

#include "bytes-io.h"
#include "position.h"

#include <algorithm>
#include <cstring>

namespace XOS::IO {

/**
 * @brief Copy the initial contents into an owned stream.
 * @param initial Borrowed bytes valid for construction.
 */
BytesIO::BytesIO(std::span<const std::byte> initial)
    : bytes_(std::make_shared<Bytes>(initial.size())) {
    std::ranges::copy(initial, bytes_->begin());
}

/**
 * @brief Check read capability.
 * @return True while open.
 */
bool BytesIO::IsReadable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Check write capability.
 * @return True while open.
 */
bool BytesIO::IsWritable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Check seek capability.
 * @return True while open.
 */
bool BytesIO::IsSeekable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Read available bytes without growing storage.
 * @param output Borrowed writable destination.
 * @return Bytes copied and terminal status.
 */
Transfer BytesIO::ReadInto(std::span<std::byte> output) {
    if (IsClosed()) {
        return {0, Unavailable()};
    }
    if (std::cmp_greater_equal(position_, bytes_->size()) || output.empty()) {
        return {};
    }
    const auto start = static_cast<std::size_t>(position_);
    const auto count = std::min(output.size(), bytes_->size() - start);
    std::memmove(output.data(), bytes_->data() + start, count);
    position_ += static_cast<std::int64_t>(count);
    return {count, {}};
}

/**
 * @brief Scan the available range once and copy the line to owned storage.
 * @param size Maximum bytes to read.
 * @return Owned line or a stream error.
 */
Result<Bytes> BytesIO::ReadLine(std::size_t size) {
    if (IsClosed()) {
        return Result<Bytes>::Failure(Unavailable());
    }
    if (std::cmp_greater_equal(position_, bytes_->size()) || size == 0) {
        return Result<Bytes>::Success(Bytes{});
    }
    const auto start   = static_cast<std::size_t>(position_);
    const auto range   = std::span(*bytes_).subspan(start, std::min(size, bytes_->size() - start));
    const auto newline = std::ranges::find(range, std::byte{'\n'});
    const auto end     = newline == range.end() ? newline : newline + 1;
    Bytes      line(range.begin(), end);
    position_ += static_cast<std::int64_t>(line.size());
    return Result<Bytes>::Success(std::move(line));
}

/**
 * @brief Extend with zero bytes as required, then write at the cursor.
 * @param input Borrowed source bytes.
 * @return Accepted byte count and terminal status.
 */
Transfer BytesIO::Write(std::span<const std::byte> input) {
    if (IsClosed()) {
        return {0, Unavailable()};
    }
    if (bytes_.use_count() > 1) {
        return {0, std::make_error_code(std::errc::device_or_resource_busy)};
    }
    if (input.empty()) {
        return {};
    }
    const auto end = Detail::ResolveWriteEnd(position_, input.size(), bytes_->max_size());
    if (!end) {
        return {0, end.GetError()};
    }
    if (end.GetValue() > bytes_->size()) {
        bytes_->resize(end.GetValue());
    }
    std::ranges::copy(input, bytes_->begin() + static_cast<std::ptrdiff_t>(position_));
    position_ = static_cast<std::int64_t>(end.GetValue());
    return {input.size(), {}};
}

/**
 * @brief Resolve and update the logical byte cursor.
 * @param offset Signed byte offset.
 * @param origin Base for the movement.
 * @return Cursor or error.
 */
Result<std::int64_t> BytesIO::Seek(std::int64_t offset, SeekOrigin origin) {
    if (IsClosed()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    const auto size = static_cast<std::int64_t>(bytes_->size());
    // Relative memory seeks clamp at the beginning, while negative absolute positions are invalid.
    if ((origin == SeekOrigin::CURRENT && offset < -position_) ||
        (origin == SeekOrigin::END && offset < -size)) {
        offset = origin == SeekOrigin::CURRENT ? -position_ : -size;
    }
    const auto resolved = Detail::ResolvePosition(offset, origin, position_, size);
    if (resolved) {
        position_ = resolved.GetValue();
    }
    return resolved;
}

/**
 * @brief Shorten the byte stream without changing its cursor.
 * @param size Requested byte length or the current cursor.
 * @return Requested length or an error.
 */
Result<std::int64_t> BytesIO::Truncate(std::optional<std::int64_t> size) {
    using Return = Result<std::int64_t>;
    if (IsClosed()) {
        return Return::Failure(Unavailable());
    }
    if (bytes_.use_count() > 1) {
        return Return::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    const auto length = size.value_or(position_);
    if (length < 0) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (std::cmp_less(length, bytes_->size())) {
        bytes_->resize(static_cast<std::size_t>(length));
    }
    return Return::Success(length);
}

/**
 * @brief Copy the backing bytes.
 * @return Copy or a closed-stream error.
 */
Result<Bytes> BytesIO::GetValue() const {
    return IsClosed() ? Result<Bytes>::Failure(Unavailable()) : Result<Bytes>::Success(*bytes_);
}

/**
 * @brief Acquire a mutable pin on the backing data.
 * @return View or a closed-stream error.
 */
Result<BufferView> BytesIO::GetBuffer() const {
    if (IsClosed()) {
        return Result<BufferView>::Failure(Unavailable());
    }
    return Result<BufferView>::Success(BufferView(bytes_));
}

/**
 * @brief Release owned storage after the last exported view is released.
 * @return Empty status or a busy error.
 */
std::error_code BytesIO::Close() {
    if (IsClosed()) {
        return {};
    }
    if (bytes_.use_count() > 1) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    bytes_.reset();
    MarkClosed();
    return {};
}

}  // namespace XOS::IO
