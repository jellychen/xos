/**
 * @file temporary-directory.cc
 * @brief Creates private staging directories and deletes them at scope exit.
 */

#include "temporary-directory.h"
#include "tempfile/tempfile.h"
#include "temporary-path.h"
#include "util.h"
#include "../thread/scoped-blocking-call.h"

#include <new>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/stat.h>
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Result of reserving a temporary directory.
 */
using DirectoryResult = Result<TemporaryDirectory, std::error_code>;

/**
 * @brief Create a new directory without accepting any existing entry.
 * @param path Candidate path.
 * @return Native creation error or an empty error code.
 */
std::error_code ReserveDirectory(const std::filesystem::path& path) noexcept {
#ifdef _WIN32
    if (!CreateDirectoryW(path.c_str(), nullptr)) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
#else
    // Restrict access during creation rather than tightening permissions afterwards.
    if (mkdir(path.c_str(), 0700) != 0) {
        return {errno, std::generic_category()};
    }
#endif
    return {};
}

}  // namespace

/**
 * @brief Adopt the path after exclusive creation.
 * @param path Owned directory path.
 */
TemporaryDirectory::TemporaryDirectory(std::filesystem::path&& path) noexcept
    : path_(std::move(path)) {
}

/**
 * @brief Transfer removal responsibility and disarm the source.
 * @param other Existing owner to move from.
 */
TemporaryDirectory::TemporaryDirectory(TemporaryDirectory&& other) noexcept
    : path_(other.Release()),
      delete_on_destruction_(other.delete_on_destruction_),
      ignore_cleanup_errors_(other.ignore_cleanup_errors_) {
}

/**
 * @brief Clean up any remaining directory.
 */
TemporaryDirectory::~TemporaryDirectory() {
    if (delete_on_destruction_) {
        static_cast<void>(Remove());
    }
}

/**
 * @brief Locate a writable temporary root and reserve a child entry.
 * @return New owner or the host error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Result<TemporaryDirectory, std::error_code> TemporaryDirectory::Create() {
    std::error_code error;
    const auto      parent = std::filesystem::temp_directory_path(error);
    if (!error) {
        auto created = Create(parent);
        if (created) {
            return created;
        }
        error = created.GetError();
    }

    // libc++ may reject its first override before examining other writable candidates.
    const auto fallback = TempFile::GetTempDir();
    return fallback ? Create(fallback.GetValue()) : DirectoryResult::Failure(error);
}

/**
 * @brief Reserve an absolute child path using exclusive native creation.
 * @param parent Existing trusted directory.
 * @return New owner or the system error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Result<TemporaryDirectory, std::error_code> TemporaryDirectory::Create(
    const std::filesystem::path& parent) {
    return Create(parent, ".nxr-tmp-", "");
}

/**
 * @brief Reserve an absolute directory path with exclusive creation and random naming.
 * @param parent Existing trusted directory.
 * @param prefix Borrowed name prefix.
 * @param suffix Borrowed name suffix.
 * @param deleteOnDestruction Whether to clean up when destroyed.
 * @param ignoreCleanupErrors Whether to suppress explicit cleanup errors.
 * @return New owner or the system error.
 */
Result<TemporaryDirectory, std::error_code> TemporaryDirectory::Create(
    const std::filesystem::path& parent,
    std::string_view             prefix,
    std::string_view             suffix,
    bool                         deleteOnDestruction,
    bool                         ignoreCleanupErrors) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    if (!IsValidFilePath(parent)) {
        return DirectoryResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::error_code error;
    const auto      absolute = std::filesystem::absolute(parent, error);
    if (error) {
        return DirectoryResult::Failure(error);
    }

    // Only exclusive creation reserves the generated name. Retry when a competing entry exists.
    for (unsigned int attempt = 0; attempt < Detail::kTemporaryPathAttempts; ++attempt) {
        auto candidate = Detail::NextTemporaryPath(absolute, prefix, suffix);
        if (!candidate) {
            return DirectoryResult::Failure(candidate.GetError());
        }
        auto& path = candidate.GetValue();
        error      = ReserveDirectory(path);
        if (!error) {
            TemporaryDirectory directory(std::move(path));
            directory.delete_on_destruction_ = deleteOnDestruction;
            directory.ignore_cleanup_errors_ = ignoreCleanupErrors;
            return DirectoryResult::Success(std::move(directory));
        }
        if (error != std::errc::file_exists) {
            return DirectoryResult::Failure(error);
        }
    }
    return DirectoryResult::Failure(std::make_error_code(std::errc::file_exists));
}

/**
 * @brief Borrow the current path.
 * @return Absolute path or an empty path after release.
 */
const std::filesystem::path& TemporaryDirectory::Path() const noexcept {
    return path_;
}

/**
 * @brief Disarm cleanup and return the previous path.
 * @return Prior owned path.
 */
std::filesystem::path TemporaryDirectory::Release() noexcept {
    return std::exchange(path_, {});
}

/**
 * @brief Attempt recursive removal and clear ownership only after success.
 * @return Empty status or an error if cleanup could not complete.
 */
std::error_code TemporaryDirectory::Remove() noexcept {
    std::error_code error;
    if (!path_.empty()) {
        try {
            std::filesystem::remove_all(path_, error);
        } catch (const std::bad_alloc&) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        if (!error) {
            path_.clear();
        }
    }
    return ignore_cleanup_errors_ ? std::error_code{} : error;
}

}  // namespace XOS::Common
