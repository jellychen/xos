/**
 * @file named-file.h
 * @brief Creates private temporary files and directories with Python-style name options.
 */

#ifndef COMMON_FILES_TEMPFILE_NAMED_FILE_H
#define COMMON_FILES_TEMPFILE_NAMED_FILE_H

#include "created-file.h"
#include "../temporary-directory.h"

#include <string>

namespace XOS::Common::TempFile {

/**
 * @brief Borrowed naming options shared by temporary file and directory operations.
 */
struct NameOptions {
    /**
     * @brief Explicit parent directory. An empty path chooses the system temporary location.
     */
    std::filesystem::path dir_;

    /**
     * @brief Borrowed name prefix placed before the generated random component.
     */
    std::string_view prefix_ = "tmp";

    /**
     * @brief Borrowed name suffix appended after the generated random component.
     */
    std::string_view suffix_{};
};

/**
 * @brief Controls when the named temporary file is removed.
 */
enum class DeleteMode {
    /**
     * @brief Close or destruction removes the entry.
     */
    ON_CLOSE,
    /**
     * @brief Close retains the entry for reopening. Cleanup or destruction removes it.
     */
    ON_DESTRUCTION,
    /**
     * @brief The caller owns removal after successful creation.
     */
    KEEP,
};

/**
 * @brief Move-only owner of a temporary file and its selected cleanup policy.
 */
class NamedFile final {
public:

    /**
     * @brief Acquire another owner's file, name and cleanup responsibility.
     * @param other Owner to consume.
     */
    NamedFile(NamedFile&& other) noexcept;

    /**
     * @brief Attempt to close and remove according to the configured policy.
     */
    ~NamedFile();

    /**
     * @brief Borrow the underlying regular file.
     * @return File owner valid while this object is alive.
     */
    [[nodiscard]] File& GetFile() noexcept;

    /**
     * @brief Borrow the underlying regular file for read-only queries.
     * @return Const reference valid while this object is alive.
     */
    [[nodiscard]] const File& GetFile() const noexcept;

    /**
     * @brief Borrow the original name, even after explicit close.
     * @return Absolute path or an empty path for an anonymous file.
     */
    [[nodiscard]] const std::filesystem::path& Path() const noexcept;

    /**
     * @brief Close the handle and remove the entry for ON_CLOSE mode.
     * @return Empty code on success or the first cleanup error.
     */
    [[nodiscard]] std::error_code Close() noexcept;

    /**
     * @brief Close and remove an owned name even when deletion was deferred.
     * @return Empty code on success or a cleanup error.
     */
    [[nodiscard]] std::error_code Cleanup() noexcept;

private:

    friend Result<NamedFile, std::error_code> NamedTemporaryFile(const NameOptions&, DeleteMode);
    friend Result<NamedFile, std::error_code> TemporaryFile(const NameOptions&);

    /**
     * @brief Adopt a verified temporary file and its cleanup state.
     * @param file Transferred file owner.
     * @param path Transferred original path.
     * @param mode Deletion policy.
     * @param ownsName Whether explicit path removal is required.
     */
    NamedFile(File&& file, std::filesystem::path&& path, DeleteMode mode, bool ownsName) noexcept;

    /**
     * @brief Delete the original directory entry where cleanup owns the name.
     * @return Empty code on success or a filesystem error.
     */
    [[nodiscard]] std::error_code RemoveName() noexcept;

    /**
     * @brief Owned native file handle used for reads and writes.
     */
    File file_;

    /**
     * @brief Original directory entry, empty once the file has no retained name.
     */
    std::filesystem::path path_;

    /**
     * @brief Policy controlling when cleanup removes the directory entry.
     */
    DeleteMode mode_;

    /**
     * @brief Whether cleanup still needs to unlink the original name explicitly.
     */
    bool owns_name_;
};

/**
 * @brief Securely create a named temporary file with caller-directed cleanup.
 * @param options Borrowed naming options.
 * @param mode When the name should be deleted.
 * @return Temporary file owner or a system error.
 */
[[nodiscard]] Result<NamedFile, std::error_code> NamedTemporaryFile(
    const NameOptions& options = {},
    DeleteMode         mode    = DeleteMode::ON_CLOSE);

/**
 * @brief Create a temporary file without retaining a POSIX directory entry.
 * @param options Borrowed naming options.
 * @return Unlinked POSIX file, delete-on-close Windows file or a system error.
 */
[[nodiscard]] Result<NamedFile, std::error_code> TemporaryFile(const NameOptions& options = {});

/**
 * @brief Exclusively create a private file whose name is retained after close.
 * @param options Borrowed naming options.
 * @return Open file and absolute name, or a system error.
 */
[[nodiscard]] Result<CreatedFile, std::error_code> MkSTemp(const NameOptions& options = {});

/**
 * @brief Exclusively create a private directory for manual cleanup.
 * @param options Borrowed naming options.
 * @return Absolute directory path or a system error.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> MkDTemp(
    const NameOptions& options = {});

/**
 * @brief Create a private directory with optional RAII cleanup.
 * @param options Borrowed naming options.
 * @param ignoreCleanupErrors Whether to suppress explicit cleanup errors.
 * @param deleteOnDestruction Whether destruction removes the directory.
 * @return Directory owner or a system error.
 */
[[nodiscard]] Result<XOS::Common::TemporaryDirectory, std::error_code> TemporaryDirectory(
    const NameOptions& options             = {},
    bool               ignoreCleanupErrors = false,
    bool               deleteOnDestruction = true);

/**
 * @brief Locate a writable temporary parent using platform and environment defaults.
 * @return Absolute path or the first relevant filesystem error.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> GetTempDir();

/**
 * @brief Report the temporary directory as POSIX filesystem bytes or Windows UTF-8.
 * @return Owned text or a system error.
 */
[[nodiscard]] Result<std::string, std::error_code> GetTempDirB();

/**
 * @brief Get the default prefix for temporary entries.
 * @return Static prefix text.
 */
[[nodiscard]] std::string_view GetTempPrefix() noexcept;

/**
 * @brief Get the byte spelling of the default prefix.
 * @return Static ASCII prefix.
 */
[[nodiscard]] std::string_view GetTempPrefixB() noexcept;

/**
 * @brief Report that an unreserved temporary name cannot provide an exclusive claim.
 * @param options Naming options retained for compatibility with the deprecated Python function.
 * @return operation_not_supported. Use MkSTemp() or MkDTemp() to reserve an entry.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> MkTemp(
    const NameOptions& options = {});

}  // namespace XOS::Common::TempFile

#endif  // COMMON_FILES_TEMPFILE_NAMED_FILE_H
