/**
 * @file file-unsupported.cc
 * @brief Reports an unavailable file backend on targets without supported native I/O.
 */

#include "file-native.h"
#include "posix-support.h"

#if defined(COMMON_PORTABLE) || (!defined(_WIN32) && !defined(COMMON_HAS_POSIX_FILES))

#ifdef COMMON_PORTABLE
#include "util.h"

namespace XOS::Common {

/**
 * @brief Reject atomic replacement when no native file backend is available.
 * @param path Unused destination.
 * @param bytes Unused replacement contents.
 * @return An unsupported-operation error without touching the destination.
 */
Result<void, std::error_code> WriteFileAtomically(
    const std::filesystem::path& /*path*/,
    std::span<const std::uint8_t> /*bytes*/) {
    return Result<void, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::Common
#endif

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Construct the shared unavailable-backend status.
 * @return operation_not_supported.
 */
std::error_code Unsupported() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Reject opening a file when the platform has no backend.
 * @return operation_not_supported.
 */
Result<File::Native, std::error_code>
OpenRegularFile(const std::filesystem::path&, FileOpenOptions, bool) noexcept {
    return Result<File::Native, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that native file handles are unavailable.
 * @return operation_not_supported.
 */
std::error_code CloseNativeFile(File::Native) noexcept {
    return Unsupported();
}

/**
 * @brief Report that handle duplication is unavailable.
 * @return operation_not_supported.
 */
Result<File::Native, std::error_code> DuplicateNativeFile(File::Native) noexcept {
    return Result<File::Native, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that positioned native reads are unavailable.
 * @return operation_not_supported.
 */
Result<std::size_t, std::error_code>
ReadNativeFile(File::Native, std::int64_t, std::span<std::uint8_t>) noexcept {
    return Result<std::size_t, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that native writes are unavailable.
 * @return operation_not_supported.
 */
Result<std::size_t, std::error_code>
WriteNativeFileAt(File::Native, std::int64_t, std::span<const std::uint8_t>) noexcept {
    return Result<std::size_t, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that native file metadata is unavailable.
 * @return operation_not_supported.
 */
Result<std::int64_t, std::error_code> GetNativeFileLength(File::Native) noexcept {
    return Result<std::int64_t, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that native metadata lookup is unavailable.
 * @return operation_not_supported.
 */
Result<FileInfo, std::error_code> GetNativeFileInfo(File::Native) noexcept {
    return Result<FileInfo, std::error_code>::Failure(Unsupported());
}

/**
 * @brief Report that native timestamp updates are unavailable.
 * @return operation_not_supported.
 */
std::error_code SetNativeFileTimes(File::Native, FileTime, FileTime) noexcept {
    return Unsupported();
}

/**
 * @brief Report that changing a native file's length is unavailable.
 * @return operation_not_supported.
 */
std::error_code SetNativeFileLength(File::Native, std::int64_t) noexcept {
    return Unsupported();
}

/**
 * @brief Report that synchronizing a native file is unavailable.
 * @return operation_not_supported.
 */
std::error_code FlushNativeFile(File::Native) noexcept {
    return Unsupported();
}

/**
 * @brief Report that native file locking is unavailable.
 * @return operation_not_supported.
 */
std::error_code SetNativeFileLock(File::Native, std::optional<File::LockMode>) noexcept {
    return Unsupported();
}

}  // namespace XOS::Common::Detail

#endif
