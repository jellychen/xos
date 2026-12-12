/**
 * @file tempfile.cc
 * @brief Creates and cleans up exclusive temporary entries using native file ownership.
 */

#include "tempfile.h"
#include "../posix-support.h"
#include "../temporary-path.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <cerrno>

#ifdef _WIN32
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <unistd.h>
#endif

namespace XOS::Common::TempFile {
namespace {

using NativePath = std::filesystem::path;
using PathResult = Result<NativePath, std::error_code>;
using FileResult = Result<CreatedFile, std::error_code>;

/**
 * @brief Remove a file directory entry without deleting a substituted directory.
 * @param path Native file name.
 * @return Empty status for success or a missing entry, or the deletion error.
 */
std::error_code Unlink(const NativePath& path) noexcept {
#ifdef _WIN32
    if (!DeleteFileW(path.c_str())) {
        const auto error = Path::Detail::WinError(GetLastError());
        return error == std::errc::no_such_file_or_directory ? std::error_code{} : error;
    }
#elif defined(COMMON_HAS_POSIX_FILES)
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) {
        return {errno, std::generic_category()};
    }
#else
    static_cast<void>(path);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
    return {};
}

/**
 * @brief Claim a unique read-write file within the specified parent.
 * @param parent Existing absolute directory.
 * @param prefix Borrowed name prefix.
 * @param suffix Borrowed name suffix.
 * @param deleteOnClose Whether Windows should remove the entry on last close.
 * @return Owned file and name, or an exclusive creation error.
 */
FileResult Reserve(
    const NativePath& parent,
    std::string_view  prefix,
    std::string_view  suffix,
    bool              deleteOnClose) {
    for (unsigned attempt = 0; attempt < Detail::kTemporaryPathAttempts; ++attempt) {
        auto name = Detail::NextTemporaryPath(parent, prefix, suffix);
        if (!name) {
            return FileResult::Failure(name.GetError());
        }
        auto opened = File::Open(
            name.GetValue(),
            {FileAccess::READ_WRITE,
             FileDisposition::CREATE_EXCLUSIVE,
             true,
             false,
             deleteOnClose});
        if (opened) {
            return FileResult::Success(
                CreatedFile{std::move(opened).GetValue(), std::move(name).GetValue()});
        }
        if (opened.GetError() != std::errc::file_exists) {
            return FileResult::Failure(opened.GetError());
        }
    }
    return FileResult::Failure(std::make_error_code(std::errc::file_exists));
}

/**
 * @brief Return an existing absolute temporary parent or an error.
 * @param dir Explicit path or empty to select a default.
 * @return Temporary parent path.
 */
PathResult Parent(const NativePath& dir) {
    if (dir.empty()) {
        return GetTempDir();
    }
    if (!IsValidFilePath(dir)) {
        return PathResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef __ANDROID__
    if (dir.native().starts_with("content://")) {
        return PathResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
#endif
    std::error_code error;
    auto            absolute = std::filesystem::absolute(dir, error);
    return error ? PathResult::Failure(error) : PathResult::Success(std::move(absolute));
}

/**
 * @brief Verify that a directory accepts private file creation and cleanup.
 * @param dir Candidate temporary parent.
 * @return Absolute writable parent or the verification error.
 */
PathResult Probe(const NativePath& dir) {
    auto parent = Parent(dir);
    if (!parent) {
        return parent;
    }
    auto probe = Reserve(parent.GetValue(), ".nxr-tmp-", "", false);
    if (!probe) {
        return PathResult::Failure(probe.GetError());
    }
    const auto close  = probe.GetValue().file_.Close();
    const auto remove = Unlink(probe.GetValue().path_);
    if (close || remove) {
        return PathResult::Failure(close ? close : remove);
    }
    return parent;
}

/**
 * @brief Reserve a configured temporary file, selecting a default parent if needed.
 * @param options Borrowed naming options.
 * @param deleteOnClose Native Windows deletion policy.
 * @return Created file or a system error.
 */
FileResult ReserveConfigured(const NameOptions& options, bool deleteOnClose) {
    const auto parent = Parent(options.dir_);
    return parent ? Reserve(parent.GetValue(), options.prefix_, options.suffix_, deleteOnClose)
                  : FileResult::Failure(parent.GetError());
}

}  // namespace

/**
 * @brief Adopt a validated temporary entry.
 * @param file Transferred regular file.
 * @param path Original name.
 * @param mode Deletion policy.
 * @param ownsName Whether a pathname must be removed explicitly.
 */
NamedFile::NamedFile(File&& file, NativePath&& path, DeleteMode mode, bool ownsName) noexcept
    : file_(std::move(file)), path_(std::move(path)), mode_(mode), owns_name_(ownsName) {
}

/**
 * @brief Move the file and its deletion obligation.
 * @param other Owner to disarm.
 */
NamedFile::NamedFile(NamedFile&& other) noexcept
    : file_(std::move(other.file_)),
      path_(std::move(other.path_)),
      mode_(other.mode_),
      owns_name_(std::exchange(other.owns_name_, false)) {
}

/**
 * @brief Finalize pending cleanup.
 */
NamedFile::~NamedFile() {
    static_cast<void>(Cleanup());
}

/**
 * @brief Borrow the underlying regular-file handle.
 * @return File owner stored in this object.
 */
File& NamedFile::GetFile() noexcept {
    return file_;
}

/**
 * @brief Borrow the underlying file for read-only queries.
 * @return File reference stored in this object.
 */
const File& NamedFile::GetFile() const noexcept {
    return file_;
}

/**
 * @brief Borrow the original directory entry, if any.
 * @return Owned path borrowed as a reference.
 */
const NativePath& NamedFile::Path() const noexcept {
    return path_;
}

/**
 * @brief Remove a managed path and clear the cleanup obligation after success.
 * @return Empty code or the deletion failure.
 */
std::error_code NamedFile::RemoveName() noexcept {
    if (!owns_name_) {
        return {};
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const auto               error = Unlink(path_);
    if (!error) {
        owns_name_ = false;
    }
    return error;
}

/**
 * @brief Close and apply the configured close policy.
 * @return Empty code or the first close or removal error.
 */
std::error_code NamedFile::Close() noexcept {
    const auto close  = file_.Close();
    const auto remove = mode_ == DeleteMode::ON_CLOSE ? RemoveName() : std::error_code{};
    return close ? close : remove;
}

/**
 * @brief Close, then remove the path when managed by this owner.
 * @return Empty code or the first cleanup error.
 */
std::error_code NamedFile::Cleanup() noexcept {
    const auto close  = file_.Close();
    const auto remove = RemoveName();
    return close ? close : remove;
}

/**
 * @brief Create an exclusive name and install the chosen cleanup policy.
 * @param options Borrowed file naming options.
 * @param mode Cleanup policy.
 * @return Owned named temporary file or a system error.
 */
Result<NamedFile, std::error_code> NamedTemporaryFile(const NameOptions& options, DeleteMode mode) {
    using Return = Result<NamedFile, std::error_code>;
#ifdef _WIN32
    const bool kernelDelete = mode == DeleteMode::ON_CLOSE;
#else
    const bool kernelDelete = false;
#endif
    auto temporary = ReserveConfigured(options, kernelDelete);
    if (!temporary) {
        return Return::Failure(temporary.GetError());
    }
    auto& entry = temporary.GetValue();
    return Return::Success(NamedFile(
        std::move(entry.file_),
        std::move(entry.path_),
        mode,
        !kernelDelete && mode != DeleteMode::KEEP));
}

/**
 * @brief Unlink a newly created POSIX file or use native Windows delete-on-close.
 * @param options Borrowed file naming options.
 * @return Owned temporary file or an error.
 */
Result<NamedFile, std::error_code> TemporaryFile(const NameOptions& options) {
#ifdef _WIN32
    return NamedTemporaryFile(options);
#else
    using Return   = Result<NamedFile, std::error_code>;
    auto temporary = NamedTemporaryFile(options, DeleteMode::ON_CLOSE);
    if (!temporary) {
        return temporary;
    }
    auto& file = temporary.GetValue();
    if (const auto error = file.RemoveName()) {
        return Return::Failure(error);
    }
    file.path_.clear();
    return temporary;
#endif
}

/**
 * @brief Create a private file and transfer name cleanup to the caller.
 * @param options Borrowed file naming options.
 * @return File owner, absolute path or a system error.
 */
FileResult MkSTemp(const NameOptions& options) {
    return ReserveConfigured(options, false);
}

/**
 * @brief Reserve a directory and transfer cleanup to the caller.
 * @param options Borrowed directory naming options.
 * @return Absolute directory name or a system error.
 */
PathResult MkDTemp(const NameOptions& options) {
    auto directory = TemporaryDirectory(options);
    return directory ? PathResult::Success(directory.GetValue().Release())
                     : PathResult::Failure(directory.GetError());
}

/**
 * @brief Create an exclusive temporary directory under the selected parent.
 * @param options Borrowed directory naming options.
 * @param ignoreCleanupErrors Suppress explicit cleanup errors.
 * @param deleteOnDestruction Enable automatic cleanup.
 * @return Owned directory or a filesystem error.
 */
Result<XOS::Common::TemporaryDirectory, std::error_code>
TemporaryDirectory(const NameOptions& options, bool ignoreCleanupErrors, bool deleteOnDestruction) {
    const auto parent = Parent(options.dir_);
    return parent ? XOS::Common::TemporaryDirectory::Create(
                        parent.GetValue(),
                        options.prefix_,
                        options.suffix_,
                        deleteOnDestruction,
                        ignoreCleanupErrors)
                  : Result<XOS::Common::TemporaryDirectory, std::error_code>::Failure(
                        parent.GetError());
}

/**
 * @brief Probe the environment and filesystem defaults for a writable temporary root.
 * @return Verified temporary directory or a filesystem error.
 */
PathResult GetTempDir() {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    std::error_code          error = std::make_error_code(std::errc::no_such_file_or_directory);
    for (const std::string_view key : {"TMPDIR", "TEMP", "TMP"}) {
        const auto value = Path::Detail::ReadEnvironment(key);
        if (value && !value->empty()) {
            try {
                auto candidate = Probe(Path::Detail::MakeNative(*value));
                if (candidate) {
                    return candidate;
                }
                error = candidate.GetError();
            } catch (const std::filesystem::filesystem_error& failure) {
                error = failure.code();
            }
        }
    }
    std::error_code nativeError;
    const auto      native = std::filesystem::temp_directory_path(nativeError);
    if (!nativeError && !native.empty()) {
        auto candidate = Probe(native);
        if (candidate) {
            return candidate;
        }
        error = candidate.GetError();
    }
#ifndef _WIN32
    for (const char* fallback : {"/tmp", "/var/tmp", "/usr/tmp"}) {
        auto candidate = Probe(fallback);
        if (candidate) {
            return candidate;
        }
    }
#endif
    auto current = Probe(".");
    return current ? std::move(current) : PathResult::Failure(error);
}

/**
 * @brief Convert the verified temporary root to its public byte representation.
 * @return Directory spelling or a system error.
 */
Result<std::string, std::error_code> GetTempDirB() {
    using Return    = Result<std::string, std::error_code>;
    const auto root = GetTempDir();
    try {
        return root ? Return::Success(Path::Detail::EncodeNative(root.GetValue()))
                    : Return::Failure(root.GetError());
    } catch (const std::filesystem::filesystem_error& error) {
        return Return::Failure(error.code());
    }
}

/**
 * @brief Provide the default temporary filename prefix.
 * @return Static ASCII view.
 */
std::string_view GetTempPrefix() noexcept {
    return "tmp";
}

/**
 * @brief Provide the byte representation of the default prefix.
 * @return Static ASCII view.
 */
std::string_view GetTempPrefixB() noexcept {
    return GetTempPrefix();
}

/**
 * @brief Reject the unsafe unreserved-name operation.
 * @param options Ignored naming options.
 * @return operation_not_supported.
 */
PathResult MkTemp(const NameOptions& options) {
    static_cast<void>(options);
    return PathResult::Failure(std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::Common::TempFile
