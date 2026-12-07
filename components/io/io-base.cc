/**
 * @file io-base.cc
 * @brief Supplies the default behavior of native stream interfaces.
 */

#include "io-base.h"

namespace XOS::IO {

/**
 * @brief Report whether a terminal close has occurred.
 * @return Closed state.
 */
bool IOBase::IsClosed() const noexcept {
    return closed_;
}

/**
 * @brief Supply the default read capability.
 * @return False for the base stream.
 */
bool IOBase::IsReadable() const noexcept {
    return false;
}

/**
 * @brief Supply the default write capability.
 * @return False for the base stream.
 */
bool IOBase::IsWritable() const noexcept {
    return false;
}

/**
 * @brief Supply the default seek capability.
 * @return False for the base stream.
 */
bool IOBase::IsSeekable() const noexcept {
    return false;
}

/**
 * @brief Report the default terminal status.
 * @return False for an open stream or a closed-stream error.
 */
Result<bool> IOBase::IsTTY() const {
    return closed_ ? Result<bool>::Failure(Unavailable()) : Result<bool>::Success(false);
}

/**
 * @brief Reject descriptor access on a stream without a descriptor.
 * @return The appropriate stream error.
 */
Result<int> IOBase::GetDescriptor() const {
    return Result<int>::Failure(Unavailable());
}

/**
 * @brief Perform the default flush for unbuffered state.
 * @return Empty status or a closed-stream error.
 */
std::error_code IOBase::Flush() {
    return closed_ ? Unavailable() : std::error_code{};
}

/**
 * @brief Flush an open stream and make close idempotent.
 * @return Empty status or the flush error.
 */
std::error_code IOBase::Close() {
    if (closed_) {
        return {};
    }
    const auto error = Flush();
    MarkClosed();
    return error;
}

/**
 * @brief Reject seeking on the base stream.
 * @param offset Unused offset.
 * @param origin Unused seek origin.
 * @return The appropriate stream error.
 */
Result<std::int64_t> IOBase::Seek(std::int64_t /*offset*/, SeekOrigin /*origin*/) {
    return Result<std::int64_t>::Failure(Unavailable());
}

/**
 * @brief Query the cursor without changing it.
 * @return Current position or a seek error.
 */
Result<std::int64_t> IOBase::Tell() {
    return Seek(0, SeekOrigin::CURRENT);
}

/**
 * @brief Reject resizing on the base stream.
 * @param size Unused target length.
 * @return The appropriate stream error.
 */
Result<std::int64_t> IOBase::Truncate(std::optional<std::int64_t> /*size*/) {
    return Result<std::int64_t>::Failure(Unavailable());
}

/**
 * @brief Distinguish a closed stream from an unsupported operation.
 * @return Portable stream error.
 */
std::error_code IOBase::Unavailable() const noexcept {
    return std::make_error_code(
        closed_ ? std::errc::bad_file_descriptor : std::errc::operation_not_supported);
}

/**
 * @brief Record the terminal stream state.
 */
void IOBase::MarkClosed() noexcept {
    closed_ = true;
}

}  // namespace XOS::IO
