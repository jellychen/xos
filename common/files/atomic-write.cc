/**
 * @file atomic-write.cc
 * @brief Writes a fully synchronized staging file before replacing the destination.
 */

#include "util.h"
#include "atomic-file-writer.h"
#include "file-native.h"

#include <cerrno>
#include <utility>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace XOS::Common {

/**
 * @brief Adopt the private staging resources.
 * @param destination Owned destination path.
 * @param directory Unique temporary directory containing the file.
 * @param staging Owned path used for the final rename.
 * @param file Open staging file.
 */
AtomicFileWriter::AtomicFileWriter(
    std::filesystem::path destination,
    TemporaryDirectory    directory,
    std::filesystem::path staging,
    File                  file) noexcept
    : destination_(std::move(destination)),
      directory_(std::move(directory)),
      staging_(std::move(staging)),
      file_(std::move(file)) {
}

/**
 * @brief Create a new regular staging file in an exclusive temporary directory.
 * @param destination Absolute path in an existing, trusted parent directory.
 * @return Owning staging writer or an error.
 */
Result<AtomicFileWriter, std::error_code> AtomicFileWriter::Open(
    const std::filesystem::path& destination) {
    using OpenResult = Result<AtomicFileWriter, std::error_code>;
    auto directory   = TemporaryDirectory::Create(destination.parent_path());
    if (!directory) {
        return OpenResult::Failure(directory.GetError());
    }
    auto staging = directory.GetValue().Path() / "contents";
    auto file = File::Open(staging, {FileAccess::WRITE, FileDisposition::CREATE_EXCLUSIVE, true});
    if (!file) {
        return OpenResult::Failure(file.GetError());
    }
    return OpenResult::Success(AtomicFileWriter(
        destination,
        std::move(directory).GetValue(),
        std::move(staging),
        std::move(file).GetValue()));
}

/**
 * @brief Consume short successful writes and retain the first staging write failure.
 * @param bytes Borrowed staging bytes.
 * @return Empty status or the recorded error.
 */
std::error_code AtomicFileWriter::Write(std::span<const std::uint8_t> bytes) noexcept {
    if (write_error_) {
        return write_error_;
    }
    if (!file_) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    write_error_ = file_.WriteBestEffort(bytes).error_;
    return write_error_;
}

/**
 * @brief Flush all written data before disarming the open staging file.
 * @return Empty status, or the write, synchronization or close error.
 */
std::error_code AtomicFileWriter::Flush() noexcept {
    if (write_error_) {
        return write_error_;
    }
    if (!file_) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
#ifndef _WIN32
    // Keep the replacement's private mode independent of the process umask.
    const auto descriptor = static_cast<int>(file_.GetNativeHandle());
    int        changed;
    do {
        changed = fchmod(descriptor, 0600);
    } while (changed < 0 && errno == EINTR);
    if (changed != 0) {
        return {errno, std::generic_category()};
    }
#endif
    if (const auto error = file_.Flush()) {
        return error;
    }
    if (const auto error = file_.Close()) {
        return error;
    }
    flushed_ = true;
    return {};
}

/**
 * @brief Rename a fully flushed staging file into place.
 * @return Empty status or a precondition or filesystem error.
 */
std::error_code AtomicFileWriter::Publish() {
    if (!flushed_) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
#ifdef _WIN32
    return Detail::ReplaceFileByRename(staging_, destination_);
#else
    std::error_code error;
    std::filesystem::rename(staging_, destination_, error);
    return error;
#endif
}

/**
 * @brief Write a private replacement file on the destination filesystem and publish by rename.
 * @param path Destination entry to replace.
 * @param bytes Borrowed replacement byte range.
 * @return Success or error with automatic cleanup of any uncommitted file.
 * @throws std::bad_alloc If internal path storage cannot be allocated.
 */
Result<void, std::error_code> WriteFileAtomically(
    const std::filesystem::path&  path,
    std::span<const std::uint8_t> bytes) {
    using WriteResult = Result<void, std::error_code>;
    if (!IsValidFilePath(path) || path.filename().empty()) {
        return WriteResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::error_code error;
    const auto      absolute = std::filesystem::absolute(path, error);
    if (error) {
        return WriteResult::Failure(error);
    }
    auto writer = AtomicFileWriter::Open(absolute);
    if (!writer) {
        return WriteResult::Failure(writer.GetError());
    }
    error = writer.GetValue().Write(bytes);
    if (!error) {
        error = writer.GetValue().Flush();
    }
    if (error) {
        return WriteResult::Failure(error);
    }
    error = writer.GetValue().Publish();
    return error ? WriteResult::Failure(error) : WriteResult::Success();
}

}  // namespace XOS::Common
