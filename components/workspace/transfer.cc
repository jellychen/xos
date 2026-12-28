/**
 * @file transfer.cc
 * @brief Checks source and destination trees before performing a transfer.
 */

#include "transfer.h"
#include "path.h"
#include "platform/native.h"

namespace XOS::Detail {

namespace {
/**
 * @brief Short names for transfer inputs and outputs.
 */
namespace Fs   = std::filesystem;
using Type     = Fs::file_type;
using Transfer = Workspace::Result<Workspace::Path>;
using Status   = Workspace::Result<void>;
using Policy   = WorkspaceConflict;

/**
 * @brief Report a portable transfer failure.
 * @param reason Validation or collision error.
 * @return Failed transfer.
 */
[[nodiscard]] Transfer Fail(std::errc reason) noexcept {
    return Transfer::Failure(std::make_error_code(reason));
}

/**
 * @brief Check whether an existing directory appears along a candidate path.
 * @param root Workspace boundary shared by both checked paths.
 * @param directory Existing absolute directory.
 * @param candidate Absolute path, possibly with missing components.
 * @return Invalid argument for an overlap, a lookup failure or an empty status.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] std::error_code
CheckAncestor(const Fs::path& root, const Fs::path& directory, const Fs::path& candidate) {
    /*
     * Compare filesystem identities at each existing level to account for aliases.
     * Stop at the workspace boundary without probing the surrounding host directories.
     */
    std::error_code error;
    for (auto current = candidate; !current.empty(); current = current.parent_path()) {
        if (Fs::exists(current, error)) {
            if (Fs::equivalent(directory, current, error)) {
                return std::make_error_code(std::errc::invalid_argument);
            }
        }
        if (error) {
            return error;
        }
        if (current == root || current == current.root_path()) {
            break;
        }
    }
    return {};
}

/**
 * @brief Reject copying a directory into itself or merging it into an ancestor.
 * @param root Workspace boundary shared by both checked paths.
 * @param source Existing checked absolute source directory.
 * @param destination Checked absolute target directory.
 * @return Empty status for disjoint trees or the first error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] std::error_code
CheckOverlap(const Fs::path& root, const Fs::path& source, const Fs::path& destination) {
    if (const auto error = CheckAncestor(root, source, destination)) {
        return error;
    }
    std::error_code error;
    if (Fs::exists(destination, error)) {
        return CheckAncestor(root, destination, source);
    }
    return error;
}

/**
 * @brief Stage a file copy beside the destination and publish it by rename.
 * @param space Bound workspace, stable for this operation.
 * @param source Checked absolute source file.
 * @param destination Checked absolute destination file.
 * @return Empty status or the first staging or rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
[[nodiscard]] std::error_code
ReplaceFileContents(const Workspace& space, const Fs::path& source, const Fs::path& destination) {
#if !defined(COMMON_PORTABLE) || defined(__EMSCRIPTEN__)
    /*
     * An exclusive directory owns the staging name and cleans up failed copies.
     */
    const auto parent  = destination.parent_path().lexically_relative(space.GetRoot());
    auto       staging = space.CreateTemporaryDirectory(parent);
    if (!staging) {
        return staging.GetError();
    }
    const auto      file = staging.GetValue().Path() / "content";
    std::error_code error;
    Fs::copy_file(source, file, error);
    return error ? error : WorkspaceNative::Rename(file, destination, true);
#else
    static_cast<void>(space);
    static_cast<void>(source);
    static_cast<void>(destination);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

/**
 * @brief Copy a checked disjoint tree after validating all child names.
 * @param space Bound workspace for both trees.
 * @param source Normalized relative source directory.
 * @param destination Normalized relative output directory.
 * @param merge Allow existing directories but never existing file targets.
 * @return Success or the first error, with partial output possible after validation.
 * @throws std::bad_alloc If traversal or path allocation fails.
 */
[[nodiscard]] Status
CopyTree(const Workspace& space, const Fs::path& source, const Fs::path& destination, bool merge) {
    /*
     * Refuse links and special entries. Preflight collisions before creating any output.
     */
    const auto listing = space.List(source, true);
    if (!listing) {
        return Status::Failure(listing.GetError());
    }
    for (const auto& child : listing.GetValue()) {
        if (child.type_ != Type::regular && child.type_ != Type::directory) {
            return Status::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
        const auto safe = space.GetAbsolutePath(child.path_);
        if (!safe) {
            return Status::Failure(safe.GetError());
        }
        const auto target = destination / child.path_.lexically_relative(source);
        const auto type   = space.GetType(target);
        if (!type) {
            return Status::Failure(type.GetError());
        }
        if (type.GetValue() != Type::not_found &&
            !(merge && child.type_ == Type::directory && type.GetValue() == Type::directory)) {
            return Status::Failure(std::make_error_code(std::errc::file_exists));
        }
    }

    /*
     * Reserve the top-level name exclusively unless a merge was requested. Parent-first
     * listing creates even empty directories and avoids recursive calls to the copier.
     */
    const auto parent   = destination.has_parent_path() ? destination.parent_path() : Fs::path(".");
    const auto prepared = space.CreateDirectories(parent);
    if (!prepared) {
        return prepared;
    }
    const auto created =
        merge ? space.CreateDirectories(destination) : space.CreateSingleDirectory(destination);
    if (!created) {
        return created;
    }
    for (const auto& child : listing.GetValue()) {
        const auto target = destination / child.path_.lexically_relative(source);
        const auto status = child.type_ == Type::directory ? space.CreateDirectories(target)
                                                           : space.CopyFileTo(child.path_, target);
        if (!status) {
            return status;
        }
    }
    return Status::Success();
}

}

/**
 * @brief Apply a collision policy to a checked transfer.
 * @param space Workspace holding both names.
 * @param request File or directory copy or move operation.
 * @param required Required source kind, or none to allow either.
 * @return Final relative path, an empty path for a skip, or the first error.
 * @throws std::bad_alloc If storage allocation fails.
 */
Workspace::Result<Workspace::Path> TransferEntry(
    const Workspace&             space,
    const WorkspaceBatchRequest& request,
    std::filesystem::file_type   required) {
    /*
     * Reject malformed requests before any directory can be created.
     */
    const auto& source = request.source_;
    const auto& target = request.destination_;
    const auto  policy = request.conflict_;
    const bool  moving = request.operation_ == WorkspaceOperation::MOVE;
    if ((!moving && request.operation_ != WorkspaceOperation::COPY) || !target.has_filename() ||
        target.filename() == "." || policy < Policy::FAIL || policy > Policy::MERGE) {
        return Fail(std::errc::invalid_argument);
    }
    const auto from = ResolveWorkspacePath(space, source);
    if (!from) {
        return Transfer::Failure(from.GetError());
    }
    const auto& original = from.GetValue();
    if (original.type_ == Type::not_found) {
        return Fail(std::errc::no_such_file_or_directory);
    }
    if (original.absolute_ == space.GetRoot()) {
        return Fail(std::errc::operation_not_permitted);
    }
    const bool directory = original.type_ == Type::directory;
    if (required != Type::none && original.type_ != required) {
        return Fail(directory ? std::errc::is_a_directory : std::errc::not_a_directory);
    }
    if ((policy == Policy::MERGE && (!directory || moving)) ||
        (directory && policy == Policy::OVERWRITE)) {
        return Fail(std::errc::invalid_argument);
    }

    /*
     * Auto-renaming only suggests a name. The final filesystem operation must still
     * refuse a collision if another caller reserves the name first.
     */
    auto chosen = policy == Policy::AUTO_RENAME ? space.GenerateUniquePath(target)
                                                : space.NormalizePath(target);
    if (!chosen) {
        return chosen;
    }
    const auto& destination = chosen.GetValue();
    const auto  to          = ResolveWorkspacePath(space, destination);
    if (!to) {
        return Transfer::Failure(to.GetError());
    }
    const auto& output = to.GetValue();
    if (output.type_ != Type::not_found) {
        if (policy == Policy::SKIP) {
            return Transfer::Success(Fs::path{});
        }
        if (policy != Policy::OVERWRITE && policy != Policy::MERGE) {
            return Fail(std::errc::file_exists);
        }
        if (output.type_ != original.type_) {
            return Fail(std::errc::file_exists);
        }
        const auto same = space.IsSameFile(source, destination);
        if (!same) {
            return Transfer::Failure(same.GetError());
        }
        if (same.GetValue()) {
            return Fail(std::errc::invalid_argument);
        }
    }

    /*
     * Reject overlapping directory trees before traversal, including case aliases.
     */
    if (directory) {
        const auto error = CheckOverlap(space.GetRoot(), original.absolute_, output.absolute_);
        if (error) {
            return Transfer::Failure(error);
        }
    }
    if (moving) {
        const auto error = WorkspaceNative::Rename(
            original.absolute_, output.absolute_, policy == Policy::OVERWRITE);
        if (error) {
            return Transfer::Failure(error);
        }
    } else if (directory) {
        const auto status = CopyTree(
            space,
            original.absolute_.lexically_relative(space.GetRoot()),
            destination,
            policy == Policy::MERGE);
        if (!status) {
            return Transfer::Failure(status.GetError());
        }
    } else if (output.type_ == Type::regular && policy == Policy::OVERWRITE) {
        /*
         * Use a private sibling for replacement so a failed copy preserves the old file.
         */
        const auto error = ReplaceFileContents(space, original.absolute_, output.absolute_);
        if (error) {
            return Transfer::Failure(error);
        }
    } else {
        const auto status = space.CopyFileTo(source, destination);
        if (!status) {
            return Transfer::Failure(status.GetError());
        }
    }
    return chosen;
}

}
