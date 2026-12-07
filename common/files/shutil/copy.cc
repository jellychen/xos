/**
 * @file copy.cc
 * @brief Copies file content with bounded storage and applies optional metadata.
 */

#include "shutil.h"
#include "detail.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <array>
#include <exception>
#include <istream>
#include <limits>
#include <new>
#include <ostream>

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;
constexpr std::size_t kBufferSize = 64 * 1024;

/**
 * @brief Copy from open regular file positions with a reusable caller buffer.
 * @param source Readable file owner.
 * @param destination Writable file owner, known to reference a separate file.
 * @param buffer Nonempty scratch buffer.
 * @return Empty code on success or the failing native I/O error.
 */
std::error_code Transfer(File& source, File& destination, std::span<std::uint8_t> buffer) {
    for (;;) {
        const auto read = source.Read(buffer);
        if (!read) {
            return read.GetError();
        }
        if (read.GetValue() == 0) {
            return {};
        }
        const auto write = destination.WriteBestEffort(buffer.first(read.GetValue()));
        if (write.error_) {
            return write.error_;
        }
    }
}

/**
 * @brief Select the final name and apply requested metadata after copying content.
 * @param source File to copy.
 * @param destination File name or directory.
 * @param followSymlinks Whether the source link is followed.
 * @param preserveTimes Whether mode and times should both be copied.
 * @return Actual destination or an error.
 */
FileResult CopyWithMetadata(
    Path::PathView source,
    Path::PathView destination,
    bool           followSymlinks,
    bool           preserveTimes) {
    try {
        NativePath  sourceStorage;
        NativePath  targetStorage;
        const auto& from = Path::Detail::BorrowNative(source, sourceStorage);
        const auto& to   = Path::Detail::BorrowNative(destination, targetStorage);
        if (!IsValidFilePath(from) || !IsValidFilePath(to)) {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
        const auto output = Path::IsDir(to) ? to / from.filename() : to;
        auto       copied = CopyFileContents(from, output, followSymlinks);
        if (!copied) {
            return copied;
        }
        const auto error = preserveTimes ? CopyStat(from, output, followSymlinks)
                                         : CopyMode(from, output, followSymlinks);
        return error ? FileResult::Failure(error) : std::move(copied);
    } catch (const std::filesystem::filesystem_error& error) {
        return FileResult::Failure(error.code());
    }
}

}  // namespace

/**
 * @brief Copy data between two verified distinct regular file owners.
 * @param source Open input file.
 * @param destination Open output file.
 * @param buffer Scratch range used for each read.
 * @return Empty code on success or a transfer error.
 */
std::error_code CopyFileObj(File& source, File& destination, std::span<std::uint8_t> buffer) {
    if (buffer.empty()) {
        return Error(std::errc::invalid_argument);
    }
    const auto same = Path::SameOpenFile(source.GetNativeHandle(), destination.GetNativeHandle());
    if (!same) {
        return same.GetError();
    }
    if (same.GetValue()) {
        return Error(std::errc::file_exists);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    return Transfer(source, destination, buffer);
}

/**
 * @brief Supply the normal buffer for copying regular file owners.
 * @param source Open input file.
 * @param destination Open output file.
 * @return Empty code on success or a transfer error.
 */
std::error_code CopyFileObj(File& source, File& destination) {
    std::array<std::uint8_t, kBufferSize> buffer;
    return CopyFileObj(source, destination, buffer);
}

/**
 * @brief Copy stream data without flushing the destination.
 * @param source Borrowed read stream.
 * @param destination Borrowed write stream.
 * @param bufferSize Requested chunk size, or zero to choose a default.
 * @return Empty code at clean EOF or an error.
 */
std::error_code
CopyFileObj(std::istream& source, std::ostream& destination, std::size_t bufferSize) {
    if (source.rdbuf() == destination.rdbuf() ||
        bufferSize > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        return Error(std::errc::invalid_argument);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    std::vector<char>        buffer(bufferSize ? bufferSize : kBufferSize);
    for (;;) {
        try {
            source.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
            // A streambuf can rethrow its own exception when badbit is enabled.
            // A short read at clean EOF still leaves gcount() bytes to copy.
            if (!source.eof() || source.bad()) {
                return Error(std::errc::io_error);
            }
        }
        try {
            if (source.gcount() > 0 && !destination.write(buffer.data(), source.gcount())) {
                return Error(std::errc::io_error);
            }
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
            return Error(std::errc::io_error);
        }
        if (source.bad() || (source.fail() && !source.eof())) {
            return Error(std::errc::io_error);
        }
        if (source.eof()) {
            return {};
        }
    }
}

/**
 * @brief Replace destination contents after checking the identity of both open files.
 * @param source Input path.
 * @param destination Exact destination path.
 * @param followSymlinks Whether to copy a link's contents instead of the link itself.
 * @return Destination path or an error.
 */
FileResult
CopyFileContents(Path::PathView source, Path::PathView destination, bool followSymlinks) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  sourceStorage;
        NativePath  targetStorage;
        const auto& from = Path::Detail::BorrowNative(source, sourceStorage);
        const auto& to   = Path::Detail::BorrowNative(destination, targetStorage);
        if (!IsValidFilePath(from) || !IsValidFilePath(to)) {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
        if (!followSymlinks && Path::IsLink(from)) {
            std::error_code error;
            std::filesystem::copy_symlink(from, to, error);
            return error ? FileResult::Failure(error) : FileResult::Success(to);
        }

        auto input = File::Open(from);
        if (!input) {
            return FileResult::Failure(input.GetError());
        }
        const auto sameName = Path::SameFile(from, to);
        if (sameName && sameName.GetValue()) {
            return FileResult::Failure(Error(std::errc::file_exists));
        }
        auto output = File::Open(to, {FileAccess::WRITE, FileDisposition::OPEN_OR_CREATE});
        if (!output) {
            return FileResult::Failure(output.GetError());
        }
        auto& reader = input.GetValue();
        auto& writer = output.GetValue();
        // Check the handles before truncating, including when a hard link was installed after the
        // earlier pathname query.
        const auto same = Path::SameOpenFile(reader.GetNativeHandle(), writer.GetNativeHandle());
        if (!same || same.GetValue()) {
            return FileResult::Failure(same ? Error(std::errc::file_exists) : same.GetError());
        }
        if (const auto error = writer.SetLength(0)) {
            return FileResult::Failure(error);
        }
        std::array<std::uint8_t, kBufferSize> buffer;
        if (const auto error = Transfer(reader, writer, buffer)) {
            return FileResult::Failure(error);
        }
        if (const auto error = writer.Close()) {
            return FileResult::Failure(error);
        }
        return FileResult::Success(to);
    } catch (const std::filesystem::filesystem_error& error) {
        return FileResult::Failure(error.code());
    }
}

/**
 * @brief Copy file data and permission bits.
 * @param source Source path.
 * @param destination File or directory destination.
 * @param followSymlinks Whether to follow source links.
 * @return Destination or an error.
 */
FileResult Copy(Path::PathView source, Path::PathView destination, bool followSymlinks) {
    return CopyWithMetadata(source, destination, followSymlinks, false);
}

/**
 * @brief Copy file data, permission bits, and available file timestamps.
 * @param source Source path.
 * @param destination File or directory destination.
 * @param followSymlinks Whether to follow source links.
 * @return Destination or an error.
 */
FileResult Copy2(Path::PathView source, Path::PathView destination, bool followSymlinks) {
    return CopyWithMetadata(source, destination, followSymlinks, true);
}

}  // namespace XOS::Common::Shutil
