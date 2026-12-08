/**
 * @file file.cc
 * @brief Implements regular-file ownership and portable logical cursor behavior.
 */

#include "file.h"
#include "file-native.h"
#include "util.h"
#include "../numerics/checked-math.h"
#include "../thread/scoped-blocking-call.h"

#include <limits>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Native byte count or filesystem error.
 */
using Transfer = Result<std::size_t, std::error_code>;

/**
 * @brief Returned byte position, byte length or filesystem error.
 */
using Offset = Result<std::int64_t, std::error_code>;

/**
 * @brief Validate open flags before the operating system can create or modify an entry.
 * @param options Requested access and disposition.
 * @return True when both flags and their combination are valid.
 */
bool ValidOptions(FileOpenOptions options) noexcept {
    const auto access = options.access_;
    if (options.delete_on_close_ && options.disposition_ != FileDisposition::CREATE_EXCLUSIVE) {
        return false;
    }
    if (access != FileAccess::READ && access != FileAccess::WRITE &&
        access != FileAccess::READ_WRITE && access != FileAccess::APPEND) {
        return false;
    }
    switch (options.disposition_) {
    case FileDisposition::OPEN:
    case FileDisposition::CREATE_EXCLUSIVE:
    case FileDisposition::OPEN_OR_CREATE:   return true;
    case FileDisposition::CREATE_OR_TRUNCATE:
    case FileDisposition::OPEN_TRUNCATED:
        return access == FileAccess::WRITE || access == FileAccess::READ_WRITE;
    }
    return false;
}

/**
 * @brief Ensure the whole range and its following position fit signed native offsets.
 * @param start First byte offset.
 * @param count Number of bytes requested.
 * @return Empty status for a representable nonnegative range, or a validation error.
 */
std::error_code ValidateRange(std::int64_t start, std::size_t count) noexcept {
    if (start < 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (std::cmp_greater(count, std::numeric_limits<std::int64_t>::max() - start)) {
        return std::make_error_code(std::errc::value_too_large);
    }
    return {};
}

/**
 * @brief Consume a checked range by retrying short successful transfers.
 * @tparam Byte Mutable for reads or const for writes.
 * @tparam Operation Native read or write callable.
 * @param handle Borrowed file handle.
 * @param offset Checked file offset, or -1 for native append.
 * @param buffer Borrowed input or output range.
 * @param operation Primitive that performs one transfer.
 * @param noProgress Error for a zero-byte write, or an empty status for EOF.
 * @return Leading bytes transferred and the terminal status.
 */
template <class Byte, class Operation>
FileTransfer TransferBuffer(
    File::Native    handle,
    std::int64_t    offset,
    std::span<Byte> buffer,
    Operation       operation,
    std::error_code noProgress) noexcept {
    FileTransfer progress;
    while (!buffer.empty()) {
        const auto result = operation(handle, offset, buffer);
        if (!result) {
            progress.error_ = result.GetError();
            break;
        }
        const auto count = result.GetValue();
        if (count == 0) {
            progress.error_ = noProgress;
            break;
        }
        progress.bytes_ += count;
        buffer = buffer.subspan(count);
        if (offset >= 0) {
            offset += static_cast<std::int64_t>(count);
        }
    }
    return progress;
}

}  // namespace

/**
 * @brief Adopt a verified open handle.
 * @param handle Transferred native handle.
 * @param access Access selected on open.
 * @param writeAttributes Attribute write access selected on open.
 * @param position Initial logical byte position.
 */
File::File(Native handle, FileAccess access, bool writeAttributes, std::int64_t position) noexcept
    : handle_(handle), access_(access), write_attributes_(writeAttributes), position_(position) {
}

/**
 * @brief Transfer handle ownership and its position.
 * @param other Owner to consume.
 */
File::File(File&& other) noexcept
    : handle_(other.TakeNativeHandle()),
      access_(other.access_),
      write_attributes_(other.write_attributes_),
      position_(other.position_) {
}

/**
 * @brief Replace the current ownership with another file and its position.
 * @param other Owner to consume.
 * @return This instance.
 */
File& File::operator=(File&& other) noexcept {
    if (this != &other) {
        static_cast<void>(Close());
        handle_           = other.TakeNativeHandle();
        access_           = other.access_;
        write_attributes_ = other.write_attributes_;
        position_         = other.position_;
    }
    return *this;
}

/**
 * @brief Release any remaining native handle.
 */
File::~File() {
    static_cast<void>(Close());
}

/**
 * @brief Validate a path and acquire its non-inheritable native handle.
 * @param path Native filesystem path.
 * @param options Access, creation and link policy.
 * @return Owned regular file or a validation or platform error.
 */
Result<File, std::error_code> File::Open(
    const std::filesystem::path& path,
    FileOpenOptions              options) noexcept {
    return OpenWithSharing(path, options, true);
}

/**
 * @brief Validate and open a file with an optional restriction on Windows write sharing.
 * @param path Native filesystem path.
 * @param options Access, creation and link policy.
 * @param shareWrite Whether Windows may grant simultaneous write access.
 * @return Owned regular file or a validation or platform error.
 */
Result<File, std::error_code> File::OpenWithSharing(
    const std::filesystem::path& path,
    FileOpenOptions              options,
    bool                         shareWrite) noexcept {
    using Opened = Result<File, std::error_code>;
    if (!IsValidFilePath(path) || !ValidOptions(options)) {
        return Opened::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifndef _WIN32
    if (options.delete_on_close_) {
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
#endif
#ifdef __ANDROID__
    if (path.native().starts_with("content://")) {
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
#endif
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const auto               opened          = Detail::OpenRegularFile(path, options, shareWrite);
    const bool               writeAttributes = options.write_attributes_ ||
                                 options.access_ == FileAccess::WRITE ||
                                 options.access_ == FileAccess::READ_WRITE;
    return opened ? Opened::Success(File(opened.GetValue(), options.access_, writeAttributes))
                  : Opened::Failure(opened.GetError());
}

/**
 * @brief Check whether the owner still has a live handle.
 * @return True when this instance owns a native file handle.
 */
File::operator bool() const noexcept {
    return handle_ != invalid_handle_;
}

/**
 * @brief Access a native handle without transferring ownership.
 * @return Borrowed handle or invalid_handle_.
 */
File::Native File::GetNativeHandle() const noexcept {
    return handle_;
}

/**
 * @brief Exchange the handle with the invalid sentinel.
 * @return Handle the caller now owns, or invalid_handle_.
 */
File::Native File::TakeNativeHandle() noexcept {
    return std::exchange(handle_, invalid_handle_);
}

/**
 * @brief Consume ownership before invoking the native close operation.
 * @return Empty status or the native close error.
 */
std::error_code File::Close() noexcept {
    if (!*this) {
        return {};
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::CloseNativeFile(TakeNativeHandle());
}

/**
 * @brief Copy an open reference and the current logical position.
 * @return Owning duplicate or a native error.
 */
Result<File, std::error_code> File::Duplicate() const noexcept {
    using Duplicated = Result<File, std::error_code>;
    if (!*this) {
        return Duplicated::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const auto               copy = Detail::DuplicateNativeFile(handle_);
    return copy ? Duplicated::Success(File(copy.GetValue(), access_, write_attributes_, position_))
                : Duplicated::Failure(copy.GetError());
}

/**
 * @brief Read at the logical position and commit successful progress.
 * @param output Caller-owned writable storage.
 * @return Bytes read, zero at EOF, or an error.
 */
Transfer File::Read(std::span<std::uint8_t> output) noexcept {
    const auto result = ReadAt(position_, output);
    if (result) {
        position_ += static_cast<std::int64_t>(result.GetValue());
    }
    return result;
}

/**
 * @brief Validate access and the requested range before reading from the open handle.
 * @param offset Nonnegative byte offset.
 * @param output Caller-owned writable storage.
 * @return Bytes read in one native operation or an error.
 */
Transfer File::ReadAt(std::int64_t offset, std::span<std::uint8_t> output) const noexcept {
    if (const auto error = ValidateRead(offset, output.size())) {
        return Transfer::Failure(error);
    }
    if (output.empty()) {
        return Transfer::Success(0);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::ReadNativeFile(handle_, offset, output);
}

/**
 * @brief Append through the kernel or write and advance the current logical position.
 * @param input Borrowed bytes to write.
 * @return Bytes written in one native operation or an error.
 */
Transfer File::Write(std::span<const std::uint8_t> input) noexcept {
    if (*this && access_ == FileAccess::APPEND) {
        if (input.empty()) {
            return Transfer::Success(0);
        }
        const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
        return Detail::WriteNativeFileAt(handle_, -1, input);
    }
    const auto result = WriteAt(position_, input);
    if (result) {
        position_ += static_cast<std::int64_t>(result.GetValue());
    }
    return result;
}

/**
 * @brief Write at a checked explicit offset on a writable, non-append handle.
 * @param offset Nonnegative byte offset.
 * @param input Borrowed bytes to write.
 * @return Bytes written in one native operation or an error.
 */
Transfer File::WriteAt(std::int64_t offset, std::span<const std::uint8_t> input) const noexcept {
    if (const auto error = ValidateWrite(offset, input.size())) {
        return Transfer::Failure(error);
    }
    if (input.empty()) {
        return Transfer::Success(0);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::WriteNativeFileAt(handle_, offset, input);
}

/**
 * @brief Require readable access and a valid byte range before submitting I/O.
 * @param offset First byte offset.
 * @param count Total requested bytes.
 * @return Empty status or the first validation error.
 */
std::error_code File::ValidateRead(std::int64_t offset, std::size_t count) const noexcept {
    if (!*this || (access_ != FileAccess::READ && access_ != FileAccess::READ_WRITE)) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    return ValidateRange(offset, count);
}

/**
 * @brief Require non-append writable access and a valid byte range before positioned I/O.
 * @param offset First byte offset.
 * @param count Total requested bytes.
 * @return Empty status or the first validation error.
 */
std::error_code File::ValidateWrite(std::int64_t offset, std::size_t count) const noexcept {
    if (!*this || access_ == FileAccess::READ) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if (access_ == FileAccess::APPEND) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return ValidateRange(offset, count);
}

/**
 * @brief Consume reads and retain successful progress at the current logical cursor.
 * @param output Borrowed writable storage.
 * @return Transferred count and any terminal read failure.
 */
FileTransfer File::ReadBestEffort(std::span<std::uint8_t> output) noexcept {
    const auto progress = ReadAtBestEffort(position_, output);
    position_ += static_cast<std::int64_t>(progress.bytes_);
    return progress;
}

/**
 * @brief Retry short reads up to the requested length without seeking.
 * @param offset Nonnegative first byte offset.
 * @param output Borrowed writable storage.
 * @return Transferred count and any terminal read failure.
 */
FileTransfer File::ReadAtBestEffort(std::int64_t offset, std::span<std::uint8_t> output)
    const noexcept {
    if (const auto error = ValidateRead(offset, output.size())) {
        return {.error_ = error};
    }
    if (output.empty()) {
        return {};
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return TransferBuffer(handle_, offset, output, Detail::ReadNativeFile, {});
}

/**
 * @brief Write the buffer or retain the prefix successfully written before a failure.
 * @param input Borrowed bytes to write.
 * @return Transferred count and any terminal write failure.
 */
FileTransfer File::WriteBestEffort(std::span<const std::uint8_t> input) noexcept {
    if (*this && access_ == FileAccess::APPEND) {
        return WriteValidatedBestEffort(-1, input);
    }
    const auto progress = WriteAtBestEffort(position_, input);
    position_ += static_cast<std::int64_t>(progress.bytes_);
    return progress;
}

/**
 * @brief Retry short writes over a checked range without changing the owner's cursor.
 * @param offset Nonnegative first byte offset.
 * @param input Borrowed bytes to write.
 * @return Transferred count and any terminal write failure.
 */
FileTransfer File::WriteAtBestEffort(std::int64_t offset, std::span<const std::uint8_t> input)
    const noexcept {
    if (const auto error = ValidateWrite(offset, input.size())) {
        return {.error_ = error};
    }
    return WriteValidatedBestEffort(offset, input);
}

/**
 * @brief Drive native writes until completion, failure or lack of forward progress.
 * @param offset Validated first byte offset, or -1 for native append.
 * @param input Borrowed bytes to write.
 * @return Transferred count and any terminal write failure.
 */
FileTransfer File::WriteValidatedBestEffort(
    std::int64_t                  offset,
    std::span<const std::uint8_t> input) const noexcept {
    if (input.empty()) {
        return {};
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return TransferBuffer(
        handle_,
        offset,
        input,
        Detail::WriteNativeFileAt,
        std::make_error_code(std::errc::io_error));
}

/**
 * @brief Resolve a signed relative offset and commit it only when representable.
 * @param origin Base from which to apply the displacement.
 * @param distance Signed byte displacement.
 * @return Updated logical position or an error.
 */
Offset File::Seek(Origin origin, std::int64_t distance) noexcept {
    if (!*this) {
        return Offset::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (access_ == FileAccess::APPEND) {
        return Offset::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    std::int64_t base = 0;
    switch (origin) {
    case Origin::BEGIN:   break;
    case Origin::CURRENT: base = position_; break;
    case Origin::END:     {
        const auto length = GetLength();
        if (!length) {
            return length;
        }
        base = length.GetValue();
        break;
    }
    default: return Offset::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto next = CheckedAdd(base, distance);
    if (!next) {
        return Offset::Failure(std::make_error_code(std::errc::value_too_large));
    }
    if (*next < 0) {
        return Offset::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    position_ = *next;
    return Offset::Success(position_);
}

/**
 * @brief Query the length through the open file handle.
 * @return Current nonnegative file length or the native error.
 */
Offset File::GetLength() const noexcept {
    if (!*this) {
        return Offset::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::GetNativeFileLength(handle_);
}

/**
 * @brief Query metadata for the same file even after its name changes.
 * @return Snapshot of size and available timestamps or an error.
 */
Result<FileInfo, std::error_code> File::GetInfo() const noexcept {
    if (!*this) {
        return Result<FileInfo, std::error_code>::Failure(
            std::make_error_code(std::errc::bad_file_descriptor));
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::GetNativeFileInfo(handle_);
}

/**
 * @brief Set the file's access and modification times without seeking.
 * @param lastAccessed Wall-clock access time.
 * @param lastModified Wall-clock content modification time.
 * @return Empty status, a time range error, or a native error.
 */
std::error_code File::SetTimes(FileTime lastAccessed, FileTime lastModified) const noexcept {
    if (!*this || !write_attributes_) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::SetNativeFileTimes(handle_, lastAccessed, lastModified);
}

/**
 * @brief Change the end of file without changing the logical cursor.
 * @param length Nonnegative byte length.
 * @return Empty status or the native error.
 */
std::error_code File::SetLength(std::int64_t length) const noexcept {
    if (!*this || access_ == FileAccess::READ) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if (access_ == FileAccess::APPEND) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (length < 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::SetNativeFileLength(handle_, length);
}

/**
 * @brief Synchronize writes through the native handle.
 * @return Empty status or the native error.
 */
std::error_code File::Flush() const noexcept {
    if (!*this || access_ == FileAccess::READ) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::FlushNativeFile(handle_);
}

/**
 * @brief Try to acquire a native lock without waiting on conflicting owners.
 * @param mode Requested lock mode.
 * @return Empty status, contention, or a native error.
 */
std::error_code File::Lock(LockMode mode) const noexcept {
    if (!*this) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if (mode != LockMode::SHARED && mode != LockMode::EXCLUSIVE) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::SetNativeFileLock(handle_, mode);
}

/**
 * @brief Release the lock through the same native file API used to acquire it.
 * @return Empty status or a native error.
 */
std::error_code File::Unlock() const noexcept {
    if (!*this) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Detail::SetNativeFileLock(handle_, std::nullopt);
}

}  // namespace XOS::Common
