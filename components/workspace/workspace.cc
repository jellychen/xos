/**
 * @file workspace.cc
 * @brief Implements directory binding, checked file access and tree operations.
 */

#include "workspace.h"
#include "path.h"
#include "root.h"
#include "search.h"
#include "stream.h"
#include "transfer.h"
#include "platform/native.h"
#include "../../common/files/util.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <utility>

namespace XOS {
namespace {

/**
 * @brief Native path operations and directory entry kinds.
 */
namespace Fs = std::filesystem;
using Type   = Fs::file_type;

/**
 * @brief Translate a completed filesystem call into a status result.
 * @param error Empty on success or the first native error.
 * @return Success or the supplied error.
 */
[[nodiscard]] Workspace::Result<void> Finish(std::error_code error) noexcept {
    return error ? Workspace::Result<void>::Failure(error) : Workspace::Result<void>::Success();
}

/**
 * @brief Select whether file resolution may create parent directories.
 */
enum class FileTarget {
    /**
     * @brief Require a regular file at lookup time.
     */
    EXISTING,

    /**
     * @brief Accept a missing name and let the file owner validate open flags first.
     */
    OPEN,

    /**
     * @brief Create missing parents for a validated destination.
     */
    PREPARE,
};

/**
 * @brief Resolve a regular file and optionally prepare its parent for creation.
 * @param space Workspace owning the binding.
 * @param path Relative name ending in a filename.
 * @param target How to treat a missing entry.
 * @return Absolute file path or a validation or creation error.
 * @throws std::bad_alloc If path allocation fails.
 */
[[nodiscard]] Workspace::Result<Fs::path>
ResolveFile(const Workspace& space, const Fs::path& path, FileTarget target) {
    /*
     * Resolve the entire name before creating anything. An invalid suffix must
     * never leave a newly created prefix behind.
     */
    using FilePath = Workspace::Result<Fs::path>;
    auto checked   = Detail::ResolveWorkspacePath(space, path);
    if (!checked) {
        return FilePath::Failure(checked.GetError());
    }

    /*
     * A trailing separator or dot requests a directory even if the name is missing.
     */
    auto& entry = checked.GetValue();
    if (entry.type_ == Type::directory || !path.has_filename() || path.filename() == ".") {
        return FilePath::Failure(std::make_error_code(std::errc::is_a_directory));
    }
    if (entry.type_ == Type::not_found && target != FileTarget::OPEN) {
        if (target == FileTarget::EXISTING) {
            return FilePath::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
        }

        /*
         * Only a creating disposition may populate missing ancestors.
         */
        std::error_code error;
        Fs::create_directories(entry.absolute_.parent_path(), error);
        if (error) {
            return FilePath::Failure(error);
        }
    }
    return FilePath::Success(std::move(entry.absolute_));
}

/**
 * @brief Query a checked host path and discard the native sentinel on failure.
 * @tparam T Metadata value produced by the filesystem.
 * @param absolute Borrowed resolution result, including a possible path error.
 * @param query Filesystem query using the error code overload.
 * @return Owned metadata or the first error from resolution or lookup.
 * @throws std::bad_alloc If the filesystem needs additional path storage.
 */
template <class T>
[[nodiscard]] Workspace::Result<T> QueryMetadata(
    const Workspace::Result<Fs::path>& absolute,
    T (&query)(const Fs::path&, std::error_code&)) {
    if (!absolute) {
        return Workspace::Result<T>::Failure(absolute.GetError());
    }

    /*
     * A legitimate value can equal the sentinel, especially for empty files.
     */
    std::error_code error;
    auto            value = query(absolute.GetValue(), error);
    return error ? Workspace::Result<T>::Failure(error)
                 : Workspace::Result<T>::Success(std::move(value));
}

}

/**
 * @brief Retain the source binding independently of future publications.
 * @param other Instance to snapshot.
 */
Workspace::Workspace(const Workspace& other) noexcept
    : binding_(std::atomic_load(&other.binding_)) {
}

/**
 * @brief Take the current binding and atomically clear the source.
 * @param other Instance to unbind.
 */
Workspace::Workspace(Workspace&& other) noexcept
    : binding_(
          std::atomic_exchange(&other.binding_, std::shared_ptr<const Detail::WorkspaceRoot>{})) {
}

/**
 * @brief Publish a complete snapshot of another binding.
 * @param other Source instance.
 * @return This instance after the assignment.
 */
Workspace& Workspace::operator=(const Workspace& other) noexcept {
    if (this != &other) {
        std::atomic_store(&binding_, std::atomic_load(&other.binding_));
    }
    return *this;
}

/**
 * @brief Take the source binding before replacing the destination binding.
 * @param other Source instance, unchanged on self-assignment.
 * @return This instance after the assignment.
 */
Workspace& Workspace::operator=(Workspace&& other) noexcept {
    if (this != &other) {
        auto incoming =
            std::atomic_exchange(&other.binding_, std::shared_ptr<const Detail::WorkspaceRoot>{});
        std::atomic_store(&binding_, std::move(incoming));
    }
    return *this;
}

/**
 * @brief Bind to a trusted host directory, retaining the previous binding on failure.
 * @param root Absolute or process-relative host path. Root links are resolved once.
 * @param createMissing Create missing directories when true.
 * @return Success or the validation or filesystem error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::SetRoot(const Path& root, bool createMissing) {
    /*
     * Resolve a trusted host path once, without modifying the process working directory.
     */
    if (!Common::IsValidFilePath(root)) {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }
    std::error_code error;
    const auto      absolute = Fs::absolute(root, error);
    if (error) {
        return Finish(error);
    }
    if (createMissing) {
        Fs::create_directories(absolute, error);
        if (error) {
            return Finish(error);
        }
    }

    /*
     * Commit only after the final name is known to be an ordinary directory.
     */
    auto canonical = Fs::canonical(absolute, error);
    if (error) {
        return Finish(error);
    }

    /*
     * Canonicalization also succeeds for a regular file. Only a directory can be bound.
     */
    const auto type = Detail::WorkspaceNative::EntryType(canonical);
    if (!type) {
        return Finish(type.GetError());
    }
    if (type.GetValue() != Type::directory) {
        return Finish(std::make_error_code(std::errc::not_a_directory));
    }

    /*
     * A canonical path alone cannot distinguish a replacement at the same name.
     * Retain both identifiers with the binding, including when the instance is copied.
     */
    FileInfo attributes;
    Detail::WorkspaceNative::ReadAttributes(canonical, attributes);
    auto binding = std::make_shared<const Detail::WorkspaceRoot>(
        Detail::WorkspaceRoot{std::move(canonical), attributes.volume_id_, attributes.file_id_});
    std::atomic_store(&binding_, std::move(binding));
    return Result<void>::Success();
}

/**
 * @brief Forget the root without deleting data or closing previously returned handles.
 */
void Workspace::Reset() noexcept {
    std::atomic_store(&binding_, std::shared_ptr<const Detail::WorkspaceRoot>{});
}

/**
 * @brief Check the binding without accessing the filesystem.
 * @return True if a root has been set and retained.
 */
bool Workspace::HasRoot() const noexcept {
    return std::atomic_load(&binding_) != nullptr;
}

/**
 * @brief Check the canonical spelling and observed identity before accessing children.
 * @return Success for a live binding or the first validation or lookup error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::ValidateRoot() const {
    /*
     * Keep both identifiers alive even if another thread resets the workspace.
     */
    const auto binding = std::atomic_load(&binding_);
    if (!binding) {
        return Finish(std::make_error_code(std::errc::bad_file_descriptor));
    }

    /*
     * An ancestor replaced with a symbolic link can redirect an ordinary directory.
     */
    std::error_code error;
    const auto      current = Fs::canonical(binding->path_, error);
    if (error) {
        return Finish(error);
    }
    if (current != binding->path_) {
        return Finish(std::make_error_code(std::errc::permission_denied));
    }
    const auto type = Detail::WorkspaceNative::EntryType(binding->path_);
    if (!type) {
        return Finish(type.GetError());
    }
    if (type.GetValue() != Type::directory) {
        return Finish(std::make_error_code(std::errc::not_a_directory));
    }

    /*
     * Once an identity has been recorded, a failed identity lookup is also unsafe.
     * A portable backend without identifiers retains canonical path validation.
     */
    if (binding->volume_id_ && binding->file_id_) {
        FileInfo attributes;
        Detail::WorkspaceNative::ReadAttributes(binding->path_, attributes);
        if (attributes.volume_id_ != binding->volume_id_ ||
            attributes.file_id_ != binding->file_id_) {
            return Finish(std::make_error_code(std::errc::state_not_recoverable));
        }
    }
    return Result<void>::Success();
}

/**
 * @brief Copy the canonical root as recorded at binding time.
 * @return Owned absolute path or an empty path when unbound.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Workspace::Path Workspace::GetRoot() const {
    /*
     * The returned path must remain valid after the next publication.
     */
    const auto binding = std::atomic_load(&binding_);
    return binding ? binding->path_ : Path{};
}

/**
 * @brief Resolve a path for host APIs without creating missing entries.
 * @param path Relative name or a dot for the root.
 * @return Owned absolute path or an error for an invalid or unsafe path.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetAbsolutePath(const Path& path) const {
    /*
     * Move the checked spelling out of the lookup result to keep a single path buffer.
     */
    auto checked = Detail::ResolveWorkspacePath(Workspace(*this), path);
    if (!checked) {
        return Result<Path>::Failure(checked.GetError());
    }
    return Result<Path>::Success(std::move(checked.GetValue().absolute_));
}

/**
 * @brief Convert a host path using the exact root spelling returned by GetRoot().
 * @param absolute Absolute name beneath the bound root, possibly missing.
 * @return Owned relative path, a dot for the root, or a validation error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetRelativePath(const Path& absolute) const {
    /*
     * Use the same root to strip the prefix and validate the resulting relative path.
     */
    const Workspace bound = *this;
    const auto      root  = bound.GetRoot();
    if (root.empty()) {
        return Result<Path>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (!absolute.is_absolute() || !Common::IsValidFilePath(absolute)) {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Compare path components before touching the host name. A sibling with the same
     * textual prefix would require a parent reference, which the resolver rejects.
     */
    const auto relative = absolute.lexically_relative(root);
    const auto checked  = bound.GetAbsolutePath(relative);
    if (!checked) {
        return Result<Path>::Failure(checked.GetError());
    }
    return Result<Path>::Success(checked.GetValue().lexically_relative(root));
}

/**
 * @brief Identify an entry without opening its target.
 * @param path Relative name to inspect.
 * @return Native kind, not_found for a missing entry, or a lookup error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::filesystem::file_type> Workspace::GetType(const Path& path) const {
    /*
     * Inspect the name itself so a dangling link still occupies its directory entry.
     */
    const auto checked =
        Detail::ResolveWorkspacePath(Workspace(*this), path, Detail::WorkspaceAccess::ENTRY);
    if (!checked) {
        return Result<Type>::Failure(checked.GetError());
    }
    return Result<Type>::Success(checked.GetValue().type_);
}

/**
 * @brief Check whether an entry exists, including dangling links.
 * @param path Relative name to inspect.
 * @return Presence flag or a lookup error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<bool> Workspace::Exists(const Path& path) const {
    /*
     * Keep lookup failures distinct from a negative answer.
     */
    const auto type = GetType(path);
    return type ? Result<bool>::Success(type.GetValue() != Type::not_found)
                : Result<bool>::Failure(type.GetError());
}

/**
 * @brief Check for a regular file without following links.
 * @param path Relative name to inspect.
 * @return False for a missing entry or another kind, or an error on lookup failure.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<bool> Workspace::IsFile(const Path& path) const {
    /*
     * Keep lookup failures distinct from a negative answer.
     */
    const auto type = GetType(path);
    return type ? Result<bool>::Success(type.GetValue() == Type::regular)
                : Result<bool>::Failure(type.GetError());
}

/**
 * @brief Check for a directory without following links.
 * @param path Relative name to inspect.
 * @return False for a missing entry or another kind, or an error on lookup failure.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<bool> Workspace::IsDirectory(const Path& path) const {
    /*
     * Keep lookup failures distinct from a negative answer.
     */
    const auto type = GetType(path);
    return type ? Result<bool>::Success(type.GetValue() == Type::directory)
                : Result<bool>::Failure(type.GetError());
}

/**
 * @brief Check a regular file for zero length or a directory for no children.
 * @param path Relative name to inspect.
 * @return Emptiness flag or a validation or filesystem error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<bool> Workspace::IsEmpty(const Path& path) const {
    return QueryMetadata<bool>(GetAbsolutePath(path), Fs::is_empty);
}

/**
 * @brief Query the logical length of a regular file.
 * @param path Relative file name.
 * @return Length in bytes or a validation or filesystem error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::uintmax_t> Workspace::GetFileSize(const Path& path) const {
    return QueryMetadata<std::uintmax_t>(
        ResolveFile(Workspace(*this), path, FileTarget::EXISTING), Fs::file_size);
}

/**
 * @brief Query a file or directory modification timestamp.
 * @param path Relative name to inspect.
 * @return Native filesystem clock time or a validation or filesystem error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::filesystem::file_time_type> Workspace::GetLastWriteTime(
    const Path& path) const {
    return QueryMetadata<Fs::file_time_type>(GetAbsolutePath(path), Fs::last_write_time);
}

/**
 * @brief Query storage on the filesystem containing the root.
 * @return Capacity, free and available bytes as reported by the host, or an error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::filesystem::space_info> Workspace::GetSpace() const {
    return QueryMetadata<Fs::space_info>(GetAbsolutePath(), Fs::space);
}

/**
 * @brief Open a file for streaming, positioned I/O, locking or metadata access.
 * @param path Relative file name. Creating dispositions also create missing parents.
 * @param options Common access and disposition. Final link refusal is always enabled.
 * @return Independent owner valid across Reset() until closed or destroyed, or an error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<Common::File> Workspace::OpenFile(
    const Path&             path,
    Common::FileOpenOptions options) const {
    /*
     * Retry creation under the same parent even if another thread publishes a new root.
     * An existing-file disposition must never create a parent.
     */
    const Workspace bound  = *this;
    const bool      create = options.disposition_ == Common::FileDisposition::CREATE_EXCLUSIVE ||
                        options.disposition_ == Common::FileDisposition::OPEN_OR_CREATE ||
                        options.disposition_ == Common::FileDisposition::CREATE_OR_TRUNCATE;
    const auto absolute = ResolveFile(bound, path, FileTarget::OPEN);
    if (!absolute) {
        return Result<Common::File>::Failure(absolute.GetError());
    }
    options.no_follow_ = true;

    /*
     * Opening first keeps Common as the authority on valid options. Invalid modes
     * and unsupported operations cannot leave newly created parent directories.
     */
    auto opened = Common::File::Open(absolute.GetValue(), options);
    if (opened || !create || opened.GetError() != std::errc::no_such_file_or_directory) {
        return opened;
    }

    /*
     * Resolve again before retrying because the failed open may have raced a creator.
     */
    const auto prepared = ResolveFile(bound, path, FileTarget::PREPARE);
    if (!prepared) {
        return Result<Common::File>::Failure(prepared.GetError());
    }
    return Common::File::Open(prepared.GetValue(), options);
}

/**
 * @brief Read an entire regular file, preserving every byte.
 * @param path Relative file name.
 * @param maxBytes Inclusive byte limit. Zero permits only an empty file.
 * @return Owned bytes, file_too_large above the limit, or another filesystem error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Bytes> Workspace::ReadFile(const Path& path, std::size_t maxBytes)
    const {
    /*
     * Common also checks for growth beyond the limit during the transfer.
     */
    const auto absolute = ResolveFile(Workspace(*this), path, FileTarget::EXISTING);
    if (!absolute) {
        return Result<Bytes>::Failure(absolute.GetError());
    }
    return Common::ReadFile(absolute.GetValue(), maxBytes);
}

/**
 * @brief Read text without encoding or newline conversion.
 * @param path Relative file name.
 * @param maxBytes Inclusive byte limit, including embedded zeros.
 * @return Owned string or the corresponding ReadFile() error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::string> Workspace::ReadText(const Path& path, std::size_t maxBytes) const {
    /*
     * Construct from a counted range to preserve embedded zeros and empty inputs.
     */
    const auto bytes = ReadFile(path, std::min(maxBytes, std::string{}.max_size()));
    if (!bytes) {
        return Result<std::string>::Failure(bytes.GetError());
    }

    /*
     * Empty vectors may have a null data pointer.
     */
    const auto& content = bytes.GetValue();
    if (content.empty()) {
        return Result<std::string>::Success(std::string{});
    }
    return Result<std::string>::Success(
        std::string(reinterpret_cast<const char*>(content.data()), content.size()));
}

/**
 * @brief Write a regular file and create missing parents.
 * @param path Relative file name.
 * @param bytes Bytes borrowed until return.
 * @param mode Replacement uses fresh metadata. Other modes may leave partial writes.
 * @return Success or the first validation, creation, transfer or publication error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void>
Workspace::WriteFile(const Path& path, std::span<const std::uint8_t> bytes, WriteMode mode) const {
    /*
     * Publish replacements only after the new contents have been written and flushed.
     */
    if (mode == WriteMode::REPLACE) {
        const auto absolute = ResolveFile(Workspace(*this), path, FileTarget::PREPARE);
        if (!absolute) {
            return Finish(absolute.GetError());
        }
        return Common::WriteFileAtomically(absolute.GetValue(), bytes);
    }

    /*
     * Exclusive creation and append use native open flags to preserve their semantics.
     */
    Common::FileOpenOptions options;
    if (mode == WriteMode::CREATE_EXCLUSIVE) {
        options.access_      = Common::FileAccess::WRITE;
        options.disposition_ = Common::FileDisposition::CREATE_EXCLUSIVE;
    } else if (mode == WriteMode::APPEND) {
        options.access_      = Common::FileAccess::APPEND;
        options.disposition_ = Common::FileDisposition::OPEN_OR_CREATE;
    } else {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Close even after a short transfer and preserve the first failure.
     */
    auto file = OpenFile(path, options);
    if (!file) {
        return Finish(file.GetError());
    }
    const auto transfer = file.GetValue().WriteBestEffort(bytes);
    const auto closed   = file.GetValue().Close();
    return Finish(transfer.error_ ? transfer.error_ : closed);
}

/**
 * @brief Write text verbatim, including embedded zeros.
 * @param path Relative file name.
 * @param text Text borrowed until return.
 * @param mode Same publication and partial-write semantics as WriteFile().
 * @return Success or the corresponding WriteFile() error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void>
Workspace::WriteText(const Path& path, std::string_view text, WriteMode mode) const {
    /*
     * Borrow the character representation for this synchronous call only.
     */
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    return WriteFile(path, {data, text.size()}, mode);
}

/**
 * @brief Truncate or extend an existing regular file.
 * @param path Relative file name.
 * @param size Nonnegative new length in bytes.
 * @return Success or a validation, open, resize or close error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::ResizeFile(const Path& path, std::int64_t size) const {
    if (size < 0) {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Open without truncation so an unsuccessful resize preserves the old length.
     */
    auto file = OpenFile(path, {Common::FileAccess::WRITE});
    if (!file) {
        return Finish(file.GetError());
    }
    const auto resized = file.GetValue().SetLength(size);
    const auto closed  = file.GetValue().Close();
    return Finish(resized ? resized : closed);
}

/**
 * @brief Ensure a directory and all its parents exist.
 * @param path Relative directory name.
 * @return Success including existing directories, or a validation or creation error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::CreateDirectories(const Path& path) const {
    /*
     * An existing directory already satisfies the request, including the root.
     */
    const auto absolute = GetAbsolutePath(path);
    if (!absolute) {
        return Finish(absolute.GetError());
    }

    /*
     * Report the first failing component while allowing preexisting parents.
     */
    std::error_code error;
    Fs::create_directories(absolute.GetValue(), error);
    return Finish(error);
}

/**
 * @brief Change only the last component of a checked directory path.
 * @param path Relative directory below the workspace root.
 * @param newName Single unoccupied name in the same parent directory.
 * @return Success or an invalid name, lookup, collision or rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::RenameDirectory(const Path& path, const Path& newName) const {
    /*
     * Keep both the checked parent and the new name relative to the same binding.
     * Reject paths that could change the parent or refer to the parent itself.
     */
    const Workspace bound = *this;
    if (!newName.has_filename() || newName.has_parent_path() || newName.has_root_path() ||
        newName == "." || newName == "..") {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Use the resolved parent so a trailing slash or dot cannot change the destination.
     */
    const auto checked = Detail::ResolveWorkspacePath(bound, path);
    if (!checked) {
        return Finish(checked.GetError());
    }
    const auto& entry = checked.GetValue();
    if (entry.absolute_ == bound.GetRoot()) {
        return Finish(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (entry.type_ == Type::not_found) {
        return Finish(std::make_error_code(std::errc::no_such_file_or_directory));
    }
    if (entry.type_ != Type::directory) {
        return Finish(std::make_error_code(std::errc::not_a_directory));
    }
    return bound.Move(
        path, entry.absolute_.parent_path().lexically_relative(bound.GetRoot()) / newName);
}

/**
 * @brief Apply the requested deletion policy to an ordinary directory only.
 * @param path Relative directory below the workspace root.
 * @param recursive Allow removal of children before the directory itself.
 * @return Number of removed entries, zero for absence, or the first failure.
 * @throws std::bad_alloc If path or traversal storage cannot be allocated.
 */
Workspace::Result<std::uintmax_t> Workspace::DeleteDirectory(const Path& path, bool recursive)
    const {
    /*
     * Keep the type check and deletion on the same tree.
     * Inspect the target itself so a link to a directory cannot pass the type check.
     */
    const Workspace bound = *this;
    using Count           = Result<std::uintmax_t>;
    const auto type       = bound.GetType(path);
    if (!type) {
        return Count::Failure(type.GetError());
    }
    if (type.GetValue() == Type::not_found) {
        return Count::Success(0);
    }
    if (type.GetValue() != Type::directory) {
        return Count::Failure(std::make_error_code(std::errc::not_a_directory));
    }
    if (recursive) {
        return bound.RemoveAll(path);
    }

    /*
     * Let the filesystem enforce emptiness at removal time without a separate preflight.
     */
    const auto removed = bound.Remove(path);
    return removed ? Count::Success(removed.GetValue() ? 1 : 0)
                   : Count::Failure(removed.GetError());
}

/**
 * @brief List entries in native path order, excluding the starting directory.
 * @param path Relative directory name or a dot for the root.
 * @param recursive Include descendants without traversing links.
 * @return Owned entries or the first error without a partial list.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::Entry>> Workspace::List(const Path& path, bool recursive)
    const {
    /*
     * Compute child names relative to the directory binding used to start traversal.
     * Refuse a linked starting directory before opening the iterator.
     */
    const Workspace bound = *this;
    using Entries         = Result<std::vector<Entry>>;
    const auto absolute   = bound.GetAbsolutePath(path);
    if (!absolute) {
        return Entries::Failure(absolute.GetError());
    }

    /*
     * Inspect each child before incrementing. Disable descent for links, including
     * junctions, even on hosts that would otherwise treat them as ordinary directories.
     */
    const auto                             root = bound.GetRoot();
    std::vector<Entry>                     entries;
    std::error_code                        error;
    Fs::recursive_directory_iterator       cursor(absolute.GetValue(), error);
    const Fs::recursive_directory_iterator end;
    while (!error && cursor != end) {
        const auto& child = cursor->path();
        const auto  type  = Detail::WorkspaceNative::EntryType(child);
        if (!type) {
            return Entries::Failure(type.GetError());
        }
        if (!recursive || type.GetValue() != Type::directory) {
            cursor.disable_recursion_pending();
        }
        entries.push_back({child.lexically_relative(root), type.GetValue()});
        cursor.increment(error);
    }
    if (error) {
        return Entries::Failure(error);
    }

    /*
     * Path component ordering places every directory before its own descendants.
     */
    std::ranges::sort(entries, {}, &Entry::path_);
    return Entries::Success(std::move(entries));
}

/**
 * @brief Copy one regular file to a new name, creating missing parent directories.
 * @param source Existing relative file name.
 * @param destination New relative file name.
 * @return Success or a filesystem error. An interrupted copy may leave partial data.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::CopyFileTo(const Path& source, const Path& destination) const {
    /*
     * Keep both ends of the copy within one root.
     * Check the source first so an absent input cannot create destination directories.
     */
    const Workspace bound = *this;
    const auto      from  = ResolveFile(bound, source, FileTarget::EXISTING);
    if (!from) {
        return Finish(from.GetError());
    }
    const auto to = ResolveFile(bound, destination, FileTarget::PREPARE);
    if (!to) {
        return Finish(to.GetError());
    }

    /*
     * The default copy policy refuses existing destinations, including the source.
     */
    std::error_code error;
    Fs::copy_file(from.GetValue(), to.GetValue(), error);
    return Finish(error);
}

/**
 * @brief Rename a file or directory without replacing an existing entry.
 * @param source Existing relative name below the root.
 * @param destination New relative name in an existing directory on the same filesystem.
 * @return Success or a validation or rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<void> Workspace::Move(const Path& source, const Path& destination) const {
    /*
     * Resolve both names before renaming. Keep the root bound to its original location.
     */
    const Workspace bound = *this;
    const auto      from  = bound.GetAbsolutePath(source);
    if (!from) {
        return Finish(from.GetError());
    }
    if (from.GetValue() == bound.GetRoot()) {
        return Finish(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (!destination.has_filename() || destination.filename() == ".") {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Inspect the destination without creating parents or replacing an existing link.
     */
    const auto to = Detail::ResolveWorkspacePath(bound, destination);
    if (!to) {
        return Finish(to.GetError());
    }

    /*
     * Request exclusive rename when the host supports it. Fallback platforms
     * require coordination between the destination check and the rename.
     */
    if (to.GetValue().type_ != Type::not_found) {
        return Finish(std::make_error_code(std::errc::file_exists));
    }
    return Finish(Detail::WorkspaceNative::Rename(from.GetValue(), to.GetValue().absolute_, false));
}

/**
 * @brief Unlink a single file, link or empty directory. The root is protected.
 * @param path Relative entry name.
 * @return True if removed, false if absent, or a validation or removal error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<bool> Workspace::Remove(const Path& path) const {
    /*
     * Compare against the root used during resolution even if the caller rebinds.
     * Unlink the checked name itself. A missing target is an ordinary negative result.
     */
    const Workspace bound = *this;
    const auto checked = Detail::ResolveWorkspacePath(bound, path, Detail::WorkspaceAccess::ENTRY);
    if (!checked) {
        return Result<bool>::Failure(checked.GetError());
    }

    /*
     * Compare the checked spelling so redundant dots cannot bypass root protection.
     */
    const auto& entry = checked.GetValue();
    if (entry.absolute_ == bound.GetRoot()) {
        return Result<bool>::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (entry.type_ == Type::not_found) {
        return Result<bool>::Success(false);
    }

    /*
     * Let the host reject nonempty directories without touching their children.
     */
    std::error_code error;
    const bool      removed = Fs::remove(entry.absolute_, error);
    return error ? Result<bool>::Failure(error) : Result<bool>::Success(removed);
}

/**
 * @brief Remove one entry and all descendants without following links or deleting the root.
 * @param path Relative entry name below the root.
 * @return Removed entry count, zero if absent, or an error after possible partial removal.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::uintmax_t> Workspace::RemoveAll(const Path& path) const {
    /*
     * Enumerate and delete using a single root even across a long traversal.
     * Refuse the root before enumeration. A link, even to a directory, has no children
     * from the perspective of this operation.
     */
    const Workspace bound = *this;
    using Count           = Result<std::uintmax_t>;
    const auto checked = Detail::ResolveWorkspacePath(bound, path, Detail::WorkspaceAccess::ENTRY);
    if (!checked) {
        return Count::Failure(checked.GetError());
    }
    if (checked.GetValue().absolute_ == bound.GetRoot()) {
        return Count::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }

    /*
     * Collect the tree before mutation and remove in reverse path order. Revalidate
     * each name to avoid descending through a replaced parent during cleanup.
     */
    std::uintmax_t count = 0;
    if (checked.GetValue().type_ == Type::directory) {
        const auto entries = bound.List(path, true);
        if (!entries) {
            return Count::Failure(entries.GetError());
        }
        for (const auto& child : std::views::reverse(entries.GetValue())) {
            const auto removed = bound.Remove(child.path_);
            if (!removed) {
                return Count::Failure(removed.GetError());
            }
            count += removed.GetValue();
        }
    }

    /*
     * Count the requested entry too, unless it was already absent.
     */
    const auto removed = bound.Remove(path);
    return removed ? Count::Success(count + removed.GetValue())
                   : Count::Failure(removed.GetError());
}

/**
 * @brief Construct an independent workspace with a checked root.
 * @param root Trusted host directory.
 * @param createMissing Create missing parents when true.
 * @return Bound workspace or a binding error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace> Workspace::Open(const Path& root, bool createMissing) {
    /*
     * Publish only a successfully bound instance. No static root is shared.
     */
    Workspace  instance;
    const auto status = instance.SetRoot(root, createMissing);
    return status ? Result<Workspace>::Success(std::move(instance))
                  : Result<Workspace>::Failure(status.GetError());
}

/**
 * @brief Bind an independent workspace to a checked descendant.
 * @param path Relative workspace name.
 * @param createMissing Create missing directories when true.
 * @return New workspace unaffected by later parent rebinding, or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace> Workspace::OpenSubdirectory(const Path& path, bool createMissing)
    const {
    /*
     * Refuse file targets and links before exposing the narrower directory.
     */
    const auto absolute = GetAbsolutePath(path);
    if (!absolute) {
        return Result<Workspace>::Failure(absolute.GetError());
    }
    return Open(absolute.GetValue(), createMissing);
}

/**
 * @brief Validate and normalize a workspace name.
 * @param path Relative workspace name.
 * @return Relative spelling without redundant dots or separators, or a path error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::NormalizePath(const Path& path) const {
    /*
     * Derive the relative spelling from the same root used for validation.
     * Resolve first so lexical simplification cannot hide an invalid parent or link.
     */
    const Workspace bound    = *this;
    const auto      absolute = bound.GetAbsolutePath(path);
    if (!absolute) {
        return Result<Path>::Failure(absolute.GetError());
    }
    return Result<Path>::Success(absolute.GetValue().lexically_relative(bound.GetRoot()));
}

/**
 * @brief Combine two checked relative names.
 * @param parent Relative parent path.
 * @param child Relative suffix.
 * @return Normalized relative path or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::JoinPath(const Path& parent, const Path& child)
    const {
    if (!Common::IsValidFilePath(parent) || !Common::IsValidFilePath(child) ||
        parent.has_root_path() || child.has_root_path()) {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return NormalizePath(parent / child);
}

/**
 * @brief Get the final component of a checked name.
 * @param path Relative workspace name.
 * @return Owned path component, empty for the root, or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetFileName(const Path& path) const {
    /*
     * The root has no component within its own namespace.
     */
    const auto normalized = NormalizePath(path);
    if (!normalized) {
        return Result<Path>::Failure(normalized.GetError());
    }
    if (normalized.GetValue() == ".") {
        return Result<Path>::Success(Path{});
    }

    return Result<Path>::Success(normalized.GetValue().filename());
}

/**
 * @brief Get the stem without the final extension of a checked name.
 * @param path Relative workspace name.
 * @return Owned path component, empty for the root, or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetFileStem(const Path& path) const {
    /*
     * The root has no component within its own namespace.
     */
    const auto normalized = NormalizePath(path);
    if (!normalized) {
        return Result<Path>::Failure(normalized.GetError());
    }
    if (normalized.GetValue() == ".") {
        return Result<Path>::Success(Path{});
    }

    return Result<Path>::Success(normalized.GetValue().stem());
}

/**
 * @brief Get the extension including the dot of a checked name.
 * @param path Relative workspace name.
 * @return Owned path component, empty for the root, or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetExtension(const Path& path) const {
    /*
     * The root has no component within its own namespace.
     */
    const auto normalized = NormalizePath(path);
    if (!normalized) {
        return Result<Path>::Failure(normalized.GetError());
    }
    if (normalized.GetValue() == ".") {
        return Result<Path>::Success(Path{});
    }

    return Result<Path>::Success(normalized.GetValue().extension());
}

/**
 * @brief Get the relative parent directory of a checked name.
 * @param path Relative workspace name.
 * @return A dot for top-level children, otherwise the parent, empty for the root, or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GetParentPath(const Path& path) const {
    /*
     * The root has no component within its own namespace.
     */
    const auto normalized = NormalizePath(path);
    if (!normalized) {
        return Result<Path>::Failure(normalized.GetError());
    }
    if (normalized.GetValue() == ".") {
        return Result<Path>::Success(Path{});
    }
    if (!normalized.GetValue().has_parent_path()) {
        return Result<Path>::Success(Path("."));
    }
    return Result<Path>::Success(normalized.GetValue().parent_path());
}

/**
 * @brief Compute a new filename without changing the filesystem.
 * @param path Relative workspace name.
 * @param extension New extension with or without a dot, empty to strip.
 * @return Checked relative name or an error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::ReplaceExtension(
    const Path& path,
    const Path& extension) const {
    /*
     * Validate both names under the same root before exposing the modified path.
     */
    const Workspace bound = *this;
    if (extension.has_parent_path() || extension.has_root_path() || extension == ".." ||
        extension == ".") {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Revalidate the modified name before returning it for later use.
     */
    auto name = bound.NormalizePath(path);
    if (!name) {
        return name;
    }
    if (name.GetValue() == ".") {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Stripping an extension from "..txt" must not yield the parent directory.
     */
    auto& replaced = name.GetValue().replace_extension(extension);
    if (replaced.filename() == "." || replaced.filename() == "..") {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return bound.NormalizePath(replaced);
}

/**
 * @brief Count components below the root.
 * @param path Relative workspace name.
 * @return Zero for the root, one for a direct child, or a path error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::size_t> Workspace::GetPathDepth(const Path& path) const {
    /*
     * Count complete components, independent of native separator width.
     */
    const auto name = NormalizePath(path);
    if (!name) {
        return Result<std::size_t>::Failure(name.GetError());
    }
    const auto& value = name.GetValue();
    return Result<std::size_t>::Success(
        value == "." ? 0 : static_cast<std::size_t>(std::distance(value.begin(), value.end())));
}

/**
 * @brief Check strict ancestry using native path components.
 * @param parent Candidate parent.
 * @param child Candidate descendant.
 * @return True for a descendant, false for equality or siblings, or a lookup error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::IsSubpath(const Path& parent, const Path& child) const {
    /*
     * Resolve the parent and child against one root.
     * Compare components rather than textual prefixes such as data and database.
     */
    const Workspace bound = *this;
    const auto      base  = bound.GetAbsolutePath(parent);
    if (!base) {
        return Result<bool>::Failure(base.GetError());
    }
    const auto target = bound.GetAbsolutePath(child);
    if (!target) {
        return Result<bool>::Failure(target.GetError());
    }
    const auto relative = target.GetValue().lexically_relative(base.GetValue());
    return Result<bool>::Success(!relative.empty() && relative != "." && *relative.begin() != "..");
}

/**
 * @brief Check native identity of two existing safe names.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @return True if the names identify the same entry, or a lookup error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::IsSameFile(const Path& source, const Path& destination) const {
    /*
     * Compare identities only within the same binding.
     * Host identity accounts for case-insensitive filesystem aliases.
     */
    const Workspace bound = *this;
    const auto      from  = bound.GetAbsolutePath(source);
    if (!from) {
        return Result<bool>::Failure(from.GetError());
    }
    const auto to = bound.GetAbsolutePath(destination);
    if (!to) {
        return Result<bool>::Failure(to.GetError());
    }
    std::error_code error;
    const bool      same = Fs::equivalent(from.GetValue(), to.GetValue(), error);
    return error ? Result<bool>::Failure(error) : Result<bool>::Success(same);
}

/**
 * @brief Suggest an unused sibling with a numbered suffix if needed.
 * @param path Relative workspace name.
 * @return Normalized suggestion or an error. This call does not reserve the name.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> Workspace::GenerateUniquePath(const Path& path) const {
    /*
     * Check each candidate name against the original directory.
     * Start at the requested name. Count links as occupied without following them.
     */
    const Workspace bound = *this;
    const auto checked = Detail::ResolveWorkspacePath(bound, path, Detail::WorkspaceAccess::ENTRY);
    if (!checked) {
        return Result<Path>::Failure(checked.GetError());
    }
    const auto& entry    = checked.GetValue();
    const auto  original = entry.absolute_.lexically_relative(bound.GetRoot());
    if (original == ".") {
        return Result<Path>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (entry.type_ == Type::not_found) {
        return Result<Path>::Success(original);
    }

    /*
     * Preserve file extensions and keep dots in directory names intact.
     */
    const auto stem      = entry.type_ == Type::directory ? original.filename() : original.stem();
    const auto extension = entry.type_ == Type::directory ? Path{} : original.extension();
    for (std::uintmax_t index = 1; index != 0; ++index) {
        Path candidate = original.parent_path() / stem;
        candidate += " (" + std::to_string(index) + ")";
        candidate += extension;
        const auto occupied = bound.Exists(candidate);
        if (!occupied) {
            return Result<Path>::Failure(occupied.GetError());
        }
        if (!occupied.GetValue()) {
            return Result<Path>::Success(std::move(candidate));
        }
    }
    return Result<Path>::Failure(std::make_error_code(std::errc::file_exists));
}

/**
 * @brief Check whether a relative workspace path passes all resolution checks.
 * @param path Relative workspace name.
 * @return True for an accepted name, including a missing leaf. False on any lookup failure.
 * @throws std::bad_alloc If path allocation fails.
 */
bool Workspace::IsValidPath(const Path& path) const {
    return static_cast<bool>(GetAbsolutePath(path));
}

/**
 * @brief Check whether an absolute host path passes all resolution checks.
 * @param absolute Absolute host name.
 * @return True for an accepted name, including a missing leaf. False on any lookup failure.
 * @throws std::bad_alloc If path allocation fails.
 */
bool Workspace::IsInsideWorkspace(const Path& absolute) const {
    return static_cast<bool>(GetRelativePath(absolute));
}

/**
 * @brief Read names, size, permissions and timestamps for a regular file or directory.
 * @param path Relative workspace name.
 * @return Owned metadata with optional host fields, or a lookup error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::FileInfo> Workspace::GetFileInfo(const Path& path) const {
    /*
     * Keep absolute and relative metadata consistent across a concurrent rebind.
     * Resolve once before collecting metadata for the same host spelling.
     */
    const Workspace bound   = *this;
    auto            checked = Detail::ResolveWorkspacePath(bound, path);
    if (!checked) {
        return Result<FileInfo>::Failure(checked.GetError());
    }
    const auto type = checked.GetValue().type_;
    if (type == Type::not_found) {
        return Result<FileInfo>::Failure(
            std::make_error_code(std::errc::no_such_file_or_directory));
    }

    /*
     * Represent the workspace root by a dot, without exposing a parent above the root.
     */
    FileInfo info;
    info.type_          = type;
    info.absolute_path_ = std::move(checked.GetValue().absolute_);
    info.relative_path_ = info.absolute_path_.lexically_relative(bound.GetRoot());
    info.name_          = info.relative_path_.filename();
    info.stem_          = info.name_.stem();
    info.extension_     = info.name_.extension();
    info.parent_path_   = info.relative_path_.parent_path();
    if (info.relative_path_ != "." && info.parent_path_.empty()) {
        info.parent_path_ = ".";
    }
    info.hidden_ = info.name_ != "." && !info.name_.empty() && info.name_.native().front() == '.';

    /*
     * Check each status before using its sentinel value. Directories have no payload length.
     */
    std::error_code error;
    info.permissions_ = Fs::status(info.absolute_path_, error).permissions();
    if (error) {
        return Result<FileInfo>::Failure(error);
    }
    constexpr auto kWrite =
        Fs::perms::owner_write | Fs::perms::group_write | Fs::perms::others_write;
    info.read_only_ =
        info.permissions_ != Fs::perms::unknown && (info.permissions_ & kWrite) == Fs::perms::none;
    info.modified_time_ = Fs::last_write_time(info.absolute_path_, error);
    if (error) {
        return Result<FileInfo>::Failure(error);
    }
    info.link_count_ = Fs::hard_link_count(info.absolute_path_, error);
    if (error) {
        return Result<FileInfo>::Failure(error);
    }
    if (type == Type::regular) {
        info.size_ = Fs::file_size(info.absolute_path_, error);
        if (error) {
            return Result<FileInfo>::Failure(error);
        }
    }
    Detail::WorkspaceNative::ReadAttributes(info.absolute_path_, info);
    return Result<FileInfo>::Success(std::move(info));
}

/**
 * @brief Read metadata for a directory only.
 * @param path Relative directory, or a dot for the root.
 * @return Directory metadata or a lookup or type error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::FileInfo> Workspace::GetDirectoryInfo(const Path& path) const {
    auto info = GetFileInfo(path);
    if (info && info.GetValue().type_ != Type::directory) {
        return Result<FileInfo>::Failure(std::make_error_code(std::errc::not_a_directory));
    }
    return info;
}

/**
 * @brief Set permissions on a checked file or directory.
 * @param path Relative workspace name.
 * @param permissions Replacement permission bits supported by the host.
 * @return Success or a validation or host error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::SetPermissions(
    const Path&            path,
    std::filesystem::perms permissions) const {
    /*
     * Protect the root used for resolution even if the caller rebinds.
     * Reject unknown bits and avoid modifying the workspace root.
     */
    const Workspace bound = *this;
    if ((permissions & ~Fs::perms::mask) != Fs::perms::none) {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }
    const auto absolute = bound.GetAbsolutePath(path);
    if (!absolute) {
        return Finish(absolute.GetError());
    }
    if (absolute.GetValue() == bound.GetRoot()) {
        return Finish(std::make_error_code(std::errc::operation_not_permitted));
    }
    std::error_code error;
    Fs::permissions(absolute.GetValue(), permissions, error);
    return Finish(error);
}

/**
 * @brief Create exactly one directory with an existing parent.
 * @param path Relative workspace name.
 * @return Success for a new directory or an error including file_exists.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::CreateSingleDirectory(const Path& path) const {
    /*
     * Unlike recursive creation, an occupied name is a collision.
     */
    const auto absolute = GetAbsolutePath(path);
    if (!absolute) {
        return Finish(absolute.GetError());
    }
    std::error_code error;
    if (!Fs::create_directory(absolute.GetValue(), error) && !error) {
        error = std::make_error_code(std::errc::file_exists);
    }
    return Finish(error);
}

/**
 * @brief Check a directory for children.
 * @param path Relative directory, or a dot for the root.
 * @return True for an empty directory or a lookup or type error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::IsDirectoryEmpty(const Path& path) const {
    /*
     * Avoid a metadata snapshot for an emptiness check. A file must never count
     * as an empty directory merely because its length is zero.
     */
    const auto checked = Detail::ResolveWorkspacePath(Workspace(*this), path);
    if (!checked) {
        return Result<bool>::Failure(checked.GetError());
    }
    const auto& entry = checked.GetValue();
    if (entry.type_ != Type::directory) {
        return Result<bool>::Failure(std::make_error_code(
            entry.type_ == Type::not_found ? std::errc::no_such_file_or_directory
                                           : std::errc::not_a_directory));
    }
    std::error_code error;
    const bool      empty = Fs::is_empty(entry.absolute_, error);
    return error ? Result<bool>::Failure(error) : Result<bool>::Success(empty);
}

/**
 * @brief Check for any child including a link or hidden entry.
 * @param path Relative directory, or a dot for the root.
 * @return True for a nonempty directory or a lookup error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::HasChildren(const Path& path) const {
    const auto empty = IsDirectoryEmpty(path);
    return empty ? Result<bool>::Success(!empty.GetValue())
                 : Result<bool>::Failure(empty.GetError());
}

/**
 * @brief Count immediate children of all kinds.
 * @param path Relative directory, or a dot for the root.
 * @return Number of directory entries or a listing error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::size_t> Workspace::GetChildCount(const Path& path) const {
    /*
     * Counting requires neither a sorted list nor an attribute lookup per entry.
     */
    using Count         = Result<std::size_t>;
    const auto absolute = GetAbsolutePath(path);
    if (!absolute) {
        return Count::Failure(absolute.GetError());
    }
    std::error_code              error;
    Fs::directory_iterator       cursor(absolute.GetValue(), error);
    const Fs::directory_iterator end;
    std::size_t                  count = 0;
    while (!error && cursor != end) {
        ++count;
        cursor.increment(error);
    }
    return error ? Count::Failure(error) : Count::Success(count);
}

/**
 * @brief List only regular files in path order.
 * @param path Relative directory, or a dot for the root.
 * @param recursive Include descendants when true.
 * @return Owned entries or the first listing error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::Entry>> Workspace::ListFiles(
    const Path& path,
    bool        recursive) const {
    /*
     * Retain the order and storage of the original listing.
     */
    auto entries = List(path, recursive);
    if (entries) {
        std::erase_if(
            entries.GetValue(), [](const Entry& entry) { return entry.type_ != Type::regular; });
    }
    return entries;
}

/**
 * @brief List only ordinary directories in path order.
 * @param path Relative directory, or a dot for the root.
 * @param recursive Include descendants when true.
 * @return Owned entries or the first listing error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::Entry>> Workspace::ListDirectories(
    const Path& path,
    bool        recursive) const {
    /*
     * Retain the order and storage of the original listing.
     */
    auto entries = List(path, recursive);
    if (entries) {
        std::erase_if(
            entries.GetValue(), [](const Entry& entry) { return entry.type_ != Type::directory; });
    }
    return entries;
}

/**
 * @brief Summarize a directory excluding the starting node.
 * @param path Relative directory, or a dot for the root.
 * @param recursive Include descendants when true.
 * @return Owned totals or a lookup or size overflow error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::DirectoryStats> Workspace::GetDirectoryStats(
    const Path& path,
    bool        recursive) const {
    /*
     * Use the same binding for listing and metadata queries.
     * All depths are relative to the requested directory, not to the workspace.
     */
    const Workspace bound = *this;
    using Summary         = Result<DirectoryStats>;
    const auto start      = bound.NormalizePath(path);
    if (!start) {
        return Summary::Failure(start.GetError());
    }
    const auto entries = bound.List(start.GetValue(), recursive);
    if (!entries) {
        return Summary::Failure(entries.GetError());
    }

    /*
     * Account for special entries separately without following them.
     */
    DirectoryStats stats;
    std::uintmax_t largest  = 0;
    constexpr auto kMaximum = (std::numeric_limits<std::uintmax_t>::max)();
    for (const auto& entry : entries.GetValue()) {
        const auto suffix = entry.path_.lexically_relative(start.GetValue());
        stats.max_depth_  = std::max(
            stats.max_depth_,
            static_cast<std::size_t>(std::distance(suffix.begin(), suffix.end())));
        if (entry.type_ != Type::regular && entry.type_ != Type::directory) {
            ++stats.other_count_;
            continue;
        }

        /*
         * Use the same metadata contract as direct queries, including optional disk usage.
         */
        const auto result = bound.GetFileInfo(entry.path_);
        if (!result) {
            return Summary::Failure(result.GetError());
        }
        const auto& info = result.GetValue();
        stats.hidden_count_ += info.hidden_;
        if (!stats.latest_modified_time_ || info.modified_time_ > *stats.latest_modified_time_) {
            stats.latest_modified_time_ = info.modified_time_;
        }
        if (entry.type_ == Type::directory) {
            ++stats.directory_count_;
            const auto empty = bound.IsEmpty(entry.path_);
            if (!empty) {
                return Summary::Failure(empty.GetError());
            }
            stats.empty_directory_count_ += empty.GetValue();
            continue;
        }

        /*
         * Reject overflow rather than reporting smaller totals for large sparse trees.
         */
        ++stats.file_count_;
        if (info.size_ > kMaximum - stats.total_size_) {
            return Summary::Failure(std::make_error_code(std::errc::value_too_large));
        }
        stats.total_size_ += info.size_;
        if (!info.allocated_size_) {
            stats.allocated_size_.reset();
        } else if (stats.allocated_size_) {
            if (*info.allocated_size_ > kMaximum - *stats.allocated_size_) {
                return Summary::Failure(std::make_error_code(std::errc::value_too_large));
            }
            *stats.allocated_size_ += *info.allocated_size_;
        }
        if (!stats.largest_file_ || info.size_ > largest) {
            largest             = info.size_;
            stats.largest_file_ = entry.path_;
        }
    }
    return Summary::Success(std::move(stats));
}

/**
 * @brief Sum the logical lengths of regular files.
 * @param path Relative directory, or a dot for the root.
 * @param recursive Include descendants when true.
 * @return Total bytes or a traversal error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::uintmax_t> Workspace::GetDirectorySize(const Path& path, bool recursive)
    const {
    const auto summary = GetDirectoryStats(path, recursive);
    return summary ? Result<std::uintmax_t>::Success(summary.GetValue().total_size_)
                   : Result<std::uintmax_t>::Failure(summary.GetError());
}

/**
 * @brief Build a nested tree without traversing links.
 * @param path Relative directory, or a dot for the root.
 * @return Owned root node and descendants or a listing error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::DirectoryTree> Workspace::GetDirectoryTree(const Path& path) const {
    /*
     * Build the tree from the same binding as the starting node.
     * Ascending path order visits parents before children. Keep pointers only to the
     * active branch and discard them before appending siblings can move their storage.
     */
    const Workspace bound = *this;
    const auto      start = bound.NormalizePath(path);
    if (!start) {
        return Result<DirectoryTree>::Failure(start.GetError());
    }
    const auto entries = bound.List(start.GetValue(), true);
    if (!entries) {
        return Result<DirectoryTree>::Failure(entries.GetError());
    }
    DirectoryTree               tree{start.GetValue(), Type::directory, {}};
    std::vector<DirectoryTree*> branch{&tree};
    for (const auto& entry : entries.GetValue()) {
        const auto suffix = entry.path_.lexically_relative(tree.path_);
        const auto depth  = static_cast<std::size_t>(std::distance(suffix.begin(), suffix.end()));
        if (!depth || depth > branch.size()) {
            return Result<DirectoryTree>::Failure(std::make_error_code(std::errc::io_error));
        }
        branch.resize(depth);
        auto& child =
            branch.back()->children_.emplace_back(DirectoryTree{entry.path_, entry.type_, {}});
        if (entry.type_ == Type::directory) {
            branch.push_back(&child);
        }
    }
    return Result<DirectoryTree>::Success(std::move(tree));
}

/**
 * @brief Delete the children of a named subdirectory but preserve the directory.
 * @param path Relative workspace name.
 * @return Removed entry count or the first error after possible partial removal.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::uintmax_t> Workspace::ClearDirectory(const Path& path) const {
    /*
     * Retain the binding across validation, enumeration and removal.
     * Keep the workspace root protected even from bulk clearing.
     */
    const Workspace bound = *this;
    using Count           = Result<std::uintmax_t>;
    const auto name       = bound.NormalizePath(path);
    if (!name) {
        return Count::Failure(name.GetError());
    }
    if (name.GetValue() == ".") {
        return Count::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    const auto children = bound.List(name.GetValue());
    if (!children) {
        return Count::Failure(children.GetError());
    }
    std::uintmax_t count = 0;
    for (const auto& child : children.GetValue()) {
        const auto removed = bound.RemoveAll(child.path_);
        if (!removed) {
            return Count::Failure(removed.GetError());
        }
        count += removed.GetValue();
    }
    return Count::Success(count);
}

/**
 * @brief Prune empty directories below the named parent in postorder.
 * @param path Relative directory, or a dot for the root.
 * @return Removed directory count or the first error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::uintmax_t> Workspace::RemoveEmptyDirectories(const Path& path) const {
    /*
     * Keep the emptiness check and removal in the tree previously enumerated.
     * Children precede their parents so an emptied branch can disappear in one pass.
     */
    const Workspace bound = *this;
    using Count           = Result<std::uintmax_t>;
    const auto entries    = bound.ListDirectories(path, true);
    if (!entries) {
        return Count::Failure(entries.GetError());
    }
    std::uintmax_t count = 0;
    for (const auto& child : std::views::reverse(entries.GetValue())) {
        const auto empty = bound.IsEmpty(child.path_);
        if (!empty) {
            return Count::Failure(empty.GetError());
        }
        if (empty.GetValue()) {
            const auto removed = bound.DeleteDirectory(child.path_);
            if (!removed) {
                return Count::Failure(removed.GetError());
            }
            count += removed.GetValue();
        }
    }
    return Count::Success(count);
}

/**
 * @brief Search regular files and directories with optional filtering and sorting.
 * @param path Relative directory, or a dot for the root.
 * @param options Borrowed traversal and filtering rules.
 * @return Owned page of matches or a validation or traversal error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::FileInfo>> Workspace::Search(
    const Path&          path,
    const SearchOptions& options) const {
    return Detail::SearchEntries(Workspace(*this), path, options);
}

/**
 * @brief Find the first match in sorted order.
 * @param path Relative workspace name.
 * @param options Borrowed selection rules. The page offset is honored.
 * @return Owned match, nullopt for none, or a search error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::optional<Workspace::FileInfo>> Workspace::FindFirst(
    const Path&          path,
    const SearchOptions& options) const {
    /*
     * Limit the returned page without mutating caller-owned settings.
     */
    auto first   = options;
    first.limit_ = 1;
    auto matches = Search(path, first);
    if (!matches) {
        return Result<std::optional<FileInfo>>::Failure(matches.GetError());
    }
    if (matches.GetValue().empty()) {
        return Result<std::optional<FileInfo>>::Success(std::nullopt);
    }
    return Result<std::optional<FileInfo>>::Success(std::move(matches.GetValue().front()));
}

/**
 * @brief Create an empty file exclusively, including missing parents.
 * @param path Relative regular file name.
 * @return Success or a creation error, including an occupied name.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::CreateEmptyFile(const Path& path) const {
    return WriteFile(path, {}, WriteMode::CREATE_EXCLUSIVE);
}

/**
 * @brief Rename a regular file within its parent.
 * @param path Relative regular file name.
 * @param newName Single unoccupied name in the current parent.
 * @return Success or a path, type or rename error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::RenameFile(const Path& path, const Path& newName) const {
    /*
     * Resolve the original file and the replacement name under one root.
     * Refuse separators, drive prefixes and navigation components.
     */
    const Workspace bound = *this;
    if (!newName.has_filename() || newName.has_parent_path() || newName.has_root_path() ||
        newName == "." || newName == "..") {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }
    const auto absolute = ResolveFile(bound, path, FileTarget::EXISTING);
    if (!absolute) {
        return Finish(absolute.GetError());
    }
    return bound.Move(
        path, absolute.GetValue().parent_path().lexically_relative(bound.GetRoot()) / newName);
}

/**
 * @brief Delete a regular file without accepting directories or links.
 * @param path Relative regular file name.
 * @return True if removed, false if absent, or a type or deletion error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::DeleteRegularFile(const Path& path) const {
    /*
     * Keep the type check and removal on the same directory entry.
     * Check the entry itself, allowing a hard link name to be safely unlinked.
     */
    const Workspace bound = *this;
    const auto      type  = bound.GetType(path);
    if (!type) {
        return Result<bool>::Failure(type.GetError());
    }
    if (type.GetValue() == Type::not_found) {
        return Result<bool>::Success(false);
    }
    if (type.GetValue() != Type::regular) {
        return Result<bool>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return bound.Remove(path);
}

/**
 * @brief Truncate an existing regular file to zero bytes.
 * @param path Relative regular file name.
 * @return Success or a resize error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::ClearFile(const Path& path) const {
    return ResizeFile(path, 0);
}

/**
 * @brief Append text verbatim, creating the file if missing.
 * @param path Relative regular file name.
 * @param text Text borrowed for this call.
 * @return Success or a write error after possible partial progress.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::AppendText(const Path& path, std::string_view text) const {
    return WriteText(path, text, WriteMode::APPEND);
}

/**
 * @brief Append bytes, creating the file if missing.
 * @param path Relative regular file name.
 * @param bytes Bytes borrowed for this call.
 * @return Success or a write error after possible partial progress.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::AppendFile(const Path& path, std::span<const std::uint8_t> bytes)
    const {
    return WriteFile(path, bytes, WriteMode::APPEND);
}

/**
 * @brief Create a missing file or update its modification time without truncation.
 * @param path Relative regular file name.
 * @return Success or a validation or filesystem error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::Touch(const Path& path) const {
    /*
     * Create a missing name under the root where the timestamp update was attempted.
     * An existing file retains all bytes and its current permissions.
     */
    const Workspace bound    = *this;
    const auto      absolute = ResolveFile(bound, path, FileTarget::PREPARE);
    if (!absolute) {
        return Finish(absolute.GetError());
    }
    std::error_code error;
    Fs::last_write_time(absolute.GetValue(), Fs::file_time_type::clock::now(), error);
    if (error == std::errc::no_such_file_or_directory) {
        return bound.CreateEmptyFile(path);
    }
    return Finish(error);
}

/**
 * @brief Read a bounded file range without loading the entire file.
 * @param path Relative regular file name.
 * @param offset Nonnegative byte offset.
 * @param length Maximum number of bytes.
 * @return Bytes through the requested end or EOF, or a transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Bytes>
Workspace::ReadRange(const Path& path, std::int64_t offset, std::size_t length) const {
    if (offset < 0) {
        return Result<Bytes>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Cap allocation at the observed remaining length even for very large requests.
     */
    const auto file = OpenFile(path);
    if (!file) {
        return Result<Bytes>::Failure(file.GetError());
    }
    const auto size = file.GetValue().GetLength();
    if (!size) {
        return Result<Bytes>::Failure(size.GetError());
    }
    const auto available = std::max<std::int64_t>(0, size.GetValue() - offset);
    const auto count     = std::min<std::uintmax_t>(length, available);
    if (count > Bytes{}.max_size()) {
        return Result<Bytes>::Failure(std::make_error_code(std::errc::file_too_large));
    }
    Bytes      buffer(static_cast<std::size_t>(count));
    const auto read = file.GetValue().ReadAtBestEffort(offset, buffer);
    if (read.error_) {
        return Result<Bytes>::Failure(read.error_);
    }
    buffer.resize(read.bytes_);
    return Result<Bytes>::Success(std::move(buffer));
}

/**
 * @brief Update or extend an existing file without truncating its remaining contents.
 * @param path Relative regular file name.
 * @param offset Nonnegative byte offset.
 * @param bytes Bytes borrowed for this call.
 * @return Success or a transfer error after possible partial progress.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void> Workspace::WriteRange(
    const Path&                   path,
    std::int64_t                  offset,
    std::span<const std::uint8_t> bytes) const {
    if (offset < 0) {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Write through the checked handle without disturbing other readers' positions.
     */
    auto file = OpenFile(path, {Common::FileAccess::WRITE});
    if (!file) {
        return Finish(file.GetError());
    }
    const auto transfer = file.GetValue().WriteAtBestEffort(offset, bytes);
    const auto closed   = file.GetValue().Close();
    return Finish(transfer.error_ ? transfer.error_ : closed);
}

/**
 * @brief Stream a file using a single reusable buffer.
 * @param path Relative regular file name.
 * @param reader Synchronous callback. Return false to stop reading.
 * @param chunkSize Positive buffer capacity in bytes.
 * @return Success at EOF, operation_canceled on request, or an I/O error.
 * @throws std::bad_alloc On buffer allocation failure. Callback exceptions propagate.
 */
Workspace::Result<void>
Workspace::ReadChunks(const Path& path, const ChunkReader& reader, std::size_t chunkSize) const {
    if (!reader || !chunkSize || chunkSize > Bytes{}.max_size()) {
        return Finish(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * The callback borrows the transferred prefix until the next read.
     */
    auto file = OpenFile(path);
    if (!file) {
        return Finish(file.GetError());
    }
    Bytes buffer(chunkSize);
    for (;;) {
        const auto read = file.GetValue().Read(buffer);
        if (!read) {
            return Finish(read.GetError());
        }
        if (read.GetValue() == 0) {
            return Finish(file.GetValue().Close());
        }
        if (!reader(std::span(buffer).first(read.GetValue()))) {
            return Finish(std::make_error_code(std::errc::operation_canceled));
        }
    }
}

/**
 * @brief Read all LF or CRLF lines, retaining empty lines without their terminators.
 * @param path Relative regular file name.
 * @return Owned lines or a read error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<std::string>> Workspace::ReadLines(const Path& path) const {
    return ReadFirstLines(path, (std::numeric_limits<std::size_t>::max)());
}

/**
 * @brief Read a prefix of lines, stopping once enough have been collected.
 * @param path Relative regular file name.
 * @param count Maximum number of lines to return.
 * @return Owned lines or the first transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<std::string>> Workspace::ReadFirstLines(
    const Path& path,
    std::size_t count) const {
    return Detail::ReadSelectedLines(Workspace(*this), path, count, false);
}

/**
 * @brief Read the last lines, scanning backwards in blocks when the file reports a length.
 * @param path Relative regular file name.
 * @param count Maximum number of lines to return.
 * @return Owned lines or the first transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<std::string>> Workspace::ReadLastLines(
    const Path& path,
    std::size_t count) const {
    return Detail::ReadSelectedLines(Workspace(*this), path, count, true);
}

/**
 * @brief Write a sequence of lines with a final LF per line.
 * @param path Relative regular file name.
 * @param lines Strings borrowed until return, each followed by LF.
 * @param mode Publication policy.
 * @return Success or a size or publication error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<void>
Workspace::WriteLines(const Path& path, std::span<const std::string> lines, WriteMode mode) const {
    /*
     * Check for overflow before appending the separator or writing to disk.
     */
    std::string content;
    for (const auto& line : lines) {
        if (line.size() >= content.max_size() - content.size()) {
            return Finish(std::make_error_code(std::errc::file_too_large));
        }
        content.append(line);
        content.push_back('\n');
    }
    return WriteText(path, content, mode);
}

/**
 * @brief Compare exact file contents with bounded memory.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @return True for byte equality or an open or transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::CompareFiles(const Path& source, const Path& destination) const {
    /*
     * Open both handles against the same binding before comparing their contents.
     * Fill equally sized buffers to distinguish short native reads from actual EOF.
     */
    const Workspace bound = *this;
    auto            first = bound.OpenFile(source);
    if (!first) {
        return Result<bool>::Failure(first.GetError());
    }
    auto second = bound.OpenFile(destination);
    if (!second) {
        return Result<bool>::Failure(second.GetError());
    }
    Bytes left(64 * 1024), right(left.size());
    for (;;) {
        const auto a = first.GetValue().ReadBestEffort(left);
        const auto b = second.GetValue().ReadBestEffort(right);
        if (a.error_ || b.error_) {
            return Result<bool>::Failure(a.error_ ? a.error_ : b.error_);
        }
        if (a.bytes_ != b.bytes_ ||
            !std::equal(left.begin(), left.begin() + a.bytes_, right.begin())) {
            return Result<bool>::Success(false);
        }
        if (a.bytes_ < left.size()) {
            return Result<bool>::Success(true);
        }
    }
}

/**
 * @brief Calculate a streaming CRC32C checksum for accidental corruption detection.
 * @param path Relative regular file name.
 * @return Unsigned CRC32C or a read error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::uint32_t> Workspace::CalculateChecksum(const Path& path) const {
    /*
     * Extend a single checksum in file order without retaining previous chunks.
     */
    std::uint32_t checksum = 0;
    const auto    status   = ReadChunks(path, [&checksum](std::span<const std::uint8_t> chunk) {
        checksum = Detail::ExtendChecksum(checksum, chunk);
        return true;
    });
    return status ? Result<std::uint32_t>::Success(checksum)
                  : Result<std::uint32_t>::Failure(status.GetError());
}

/**
 * @brief Compare the current file checksum with a stored value.
 * @param path Relative regular file name.
 * @param expected Expected CRC32C value.
 * @return True for a match, false for a mismatch, or a read error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<bool> Workspace::VerifyChecksum(const Path& path, std::uint32_t expected) const {
    const auto value = CalculateChecksum(path);
    return value ? Result<bool>::Success(value.GetValue() == expected)
                 : Result<bool>::Failure(value.GetError());
}

#if !defined(COMMON_PORTABLE) || defined(__EMSCRIPTEN__)
/**
 * @brief Create a private temporary directory inside an existing workspace directory.
 * @param path Relative directory, or a dot for the root.
 * @return Move-only owner that attempts cleanup on destruction, or a creation error.
 * @throws std::bad_alloc If storage allocation fails.
 * @details Keep the parent tree stable until cleanup. Resetting the workspace leaves the owner
 * live.
 */
Workspace::Result<Common::TemporaryDirectory> Workspace::CreateTemporaryDirectory(
    const Path& path) const {
    /*
     * Always supply an explicit checked parent to prevent fallback to the system temporary root.
     */
    auto parent = GetDirectoryInfo(path);
    if (!parent) {
        return Result<Common::TemporaryDirectory>::Failure(parent.GetError());
    }
    return Common::TemporaryDirectory::Create(parent.GetValue().absolute_path_);
}

/**
 * @brief Create a private temporary file inside an existing workspace directory.
 * @param path Relative directory, or a dot for the root.
 * @return Move-only owner that attempts cleanup on destruction, or a creation error.
 * @throws std::bad_alloc If storage allocation fails.
 * @details Keep the parent tree stable until cleanup. Resetting the workspace leaves the owner
 * live.
 */
Workspace::Result<Common::TempFile::NamedFile> Workspace::CreateTemporaryFile(
    const Path& path) const {
    /*
     * Always supply an explicit checked parent to prevent fallback to the system temporary root.
     */
    auto parent = GetDirectoryInfo(path);
    if (!parent) {
        return Result<Common::TempFile::NamedFile>::Failure(parent.GetError());
    }
    return Common::TempFile::NamedTemporaryFile(
        {std::move(parent.GetValue().absolute_path_)},
        Common::TempFile::DeleteMode::ON_DESTRUCTION);
}
#endif

/**
 * @brief Copy a disjoint directory tree without following links.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @param policy Collision policy for the destination.
 * @return Actual relative target, empty on an intentional skip, or a transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path>
Workspace::CopyDirectory(const Path& source, const Path& destination, ConflictPolicy policy) const {
    return Detail::TransferEntry(
        Workspace(*this), {Operation::COPY, source, destination, policy}, Type::directory);
}

/**
 * @brief Move a directory into an existing parent.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @param policy Collision policy for the destination.
 * @return Actual relative target, empty on an intentional skip, or a transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path>
Workspace::MoveDirectory(const Path& source, const Path& destination, ConflictPolicy policy) const {
    return Detail::TransferEntry(
        Workspace(*this), {Operation::MOVE, source, destination, policy}, Type::directory);
}

/**
 * @brief Copy a regular file with an explicit collision policy.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @param policy Collision policy for the destination.
 * @return Actual relative target, empty on an intentional skip, or a transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path>
Workspace::CopyFileTo(const Path& source, const Path& destination, ConflictPolicy policy) const {
    return Detail::TransferEntry(
        Workspace(*this), {Operation::COPY, source, destination, policy}, Type::regular);
}

/**
 * @brief Rename or move an entry with an explicit collision policy.
 * @param source Source relative to the workspace.
 * @param destination Target relative to the workspace.
 * @param policy Collision policy for the destination.
 * @return Actual relative target, empty on an intentional skip, or a transfer error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path>
Workspace::Move(const Path& source, const Path& destination, ConflictPolicy policy) const {
    return Detail::TransferEntry(
        Workspace(*this), {Operation::MOVE, source, destination, policy}, Type::none);
}

/**
 * @brief Apply an ordered batch with item-level progress and cancellation.
 * @param requests Ordered requests borrowed through this call.
 * @param progress Optional callback before each item. Return false to stop.
 * @param stopOnError Stop at the first failed item when true.
 * @return Report with per-item errors, or a root error before processing begins.
 * @throws std::bad_alloc On allocation failure. Callback exceptions propagate.
 * @details Use one binding for all items. Keep the requests stable during
 *          callbacks.
 */
Workspace::Result<Workspace::BatchReport> Workspace::RunBatch(
    std::span<const BatchRequest> requests,
    const Progress&               progress,
    bool                          stopOnError) const {
    /*
     * Snapshot the binding before invoking user code. A callback can rebind the caller
     * without redirecting the remaining operations to another directory.
     */
    const Workspace bound = *this;
    const auto      root  = bound.ValidateRoot();
    if (!root) {
        return Result<BatchReport>::Failure(root.GetError());
    }
    BatchReport report;
    report.items_.reserve(requests.size());
    for (const auto& request : requests) {
        if (progress && !progress(report.items_.size(), requests.size())) {
            report.cancelled_ = true;
            break;
        }

        /*
         * Destructive recursion must be explicitly requested on each removal.
         */
        auto& item = report.items_.emplace_back();
        if (request.operation_ == Operation::REMOVE) {
            item.path_ = request.source_;
            if (!request.destination_.empty()) {
                item.error_ = std::make_error_code(std::errc::invalid_argument);
            } else if (request.recursive_) {
                const auto result = bound.RemoveAll(request.source_);
                if (!result) {
                    item.error_ = result.GetError();
                } else {
                    item.skipped_ = result.GetValue() == 0;
                }
            } else {
                const auto result = bound.Remove(request.source_);
                if (!result) {
                    item.error_ = result.GetError();
                } else {
                    item.skipped_ = !result.GetValue();
                }
            }
        } else {
            auto result = Detail::TransferEntry(bound, request, Type::none);
            if (!result) {
                item.path_  = request.destination_;
                item.error_ = result.GetError();
            } else {
                item.skipped_ = result.GetValue().empty();
                item.path_    = item.skipped_ ? request.destination_ : std::move(result.GetValue());
            }
        }
        if (item.error_) {
            ++report.failed_;
            if (stopOnError) {
                break;
            }
        }
    }
    return Result<BatchReport>::Success(std::move(report));
}

/**
 * @brief Search by final name or filename glob.
 * @param path Relative directory, or a dot for the root.
 * @param pattern Filename glob applied to files and directories.
 * @param recursive Include descendants when true.
 * @return Owned matching entries or a traversal error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::FileInfo>>
Workspace::FindByName(const Path& path, const Path& pattern, bool recursive) const {
    /*
     * Leave other filters at their defaults.
     */
    SearchOptions options;
    options.pattern_   = pattern;
    options.recursive_ = recursive;
    return Search(path, options);
}

/**
 * @brief Select regular files by literal extension.
 * @param path Relative directory, or a dot for the root.
 * @param extension One file extension including its leading dot.
 * @param recursive Include descendants when true.
 * @return Owned matching files or a traversal error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::FileInfo>>
Workspace::FindByExtension(const Path& path, const Path& extension, bool recursive) const {
    /*
     * An empty extension selects files without an extension.
     */
    SearchOptions options;
    options.extensions_.push_back(extension);
    options.recursive_           = recursive;
    options.include_directories_ = false;
    return Search(path, options);
}

/**
 * @brief Search ordinary file contents for a literal, including across chunk boundaries.
 * @param path Relative directory, or a dot for the root.
 * @param text Nonempty literal byte sequence, borrowed through the call.
 * @param recursive Include descendants when true.
 * @return Owned matching files or the first traversal or read error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<std::vector<Workspace::FileInfo>>
Workspace::SearchText(const Path& path, std::string_view text, bool recursive) const {
    /*
     * Open the files under the same binding used to enumerate them.
     */
    const Workspace bound = *this;
    using Matches         = Result<std::vector<FileInfo>>;
    if (text.empty()) {
        return Matches::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    SearchOptions options;
    options.include_directories_ = false;
    options.recursive_           = recursive;
    auto files                   = bound.Search(path, options);
    if (!files) {
        return files;
    }
    /*
     * Build one Knuth-Morris-Pratt prefix table for all candidate files. A mismatch
     * resumes at the longest matching proper prefix without rescanning earlier bytes.
     */
    std::vector<std::size_t> prefix;
    const auto advance = [&](std::size_t matched, char unit) {
        while (matched && text[matched] != unit) {
            matched = prefix[matched - 1];
        }
        return matched + (text[matched] == unit);
    };
    std::vector<FileInfo> matches;
    for (auto& info : files.GetValue()) {
        if (info.size_ < text.size()) {
            continue;
        }
        if (prefix.empty()) {
            if (text.size() > prefix.max_size()) {
                return Matches::Failure(std::make_error_code(std::errc::value_too_large));
            }
            prefix.resize(text.size());
            for (std::size_t i = 1; i < text.size(); ++i) {
                prefix[i] = advance(prefix[i - 1], text[i]);
            }
        }

        /*
         * Only the matched length crosses block boundaries. Reset it for each file
         * and stop at the first complete match, including embedded zero bytes.
         */
        std::size_t matched = 0;
        const auto status =
            bound.ReadChunks(info.relative_path_, [&](std::span<const std::uint8_t> bytes) {
                for (const auto unit : bytes) {
                    matched = advance(matched, static_cast<char>(unit));
                    if (matched == text.size()) {
                        return false;
                    }
                }
                return true;
            });
        if (!status) {
            if (matched != text.size() || status.GetError() != std::errc::operation_canceled) {
                return Matches::Failure(status.GetError());
            }
            matches.push_back(std::move(info));
        }
    }
    return Matches::Success(std::move(matches));
}

}
