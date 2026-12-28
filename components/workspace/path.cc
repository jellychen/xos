/**
 * @file path.cc
 * @brief Validates local names before any workspace operation can create or follow an entry.
 */

#include "path.h"
#include "../../common/files/util.h"
#include "platform/native.h"

#include <utility>

namespace XOS::Detail {
namespace {

/**
 * @brief Short names for native directory entry kinds and checked paths.
 */
using Type     = std::filesystem::file_type;
using Resolved = Workspace::Result<WorkspacePath>;

}

/**
 * @brief Walk relative names from a verified root without following child links.
 * @param space Workspace with the expected directory identity.
 * @param path Native relative input, including missing suffixes.
 * @param access Whether the last name can denote a link or special file.
 * @return Absolute path and observed kind, or the first invalid or inaccessible component.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Resolved
ResolveWorkspacePath(const Workspace& space, const Workspace::Path& path, WorkspaceAccess access) {
    /*
     * Reject drive-relative names and root-relative names before joining anything.
     */
    if (!Common::IsValidFilePath(path) || path.has_root_path()) {
        return Resolved::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto binding = space.ValidateRoot();
    if (!binding) {
        return Resolved::Failure(binding.GetError());
    }

    /*
     * Validate every component even beyond the first missing directory. A trailing
     * separator or dot requires the preceding name to be a directory.
     */
    WorkspacePath current{space.GetRoot(), Type::directory};
    for (const auto& part : path) {
        if (part == "..") {
            return Resolved::Failure(std::make_error_code(std::errc::permission_denied));
        }
        if (current.type_ == Type::symlink) {
            return Resolved::Failure(
                std::make_error_code(std::errc::too_many_symbolic_link_levels));
        }
        if (current.type_ != Type::directory && current.type_ != Type::not_found) {
            return Resolved::Failure(std::make_error_code(std::errc::not_a_directory));
        }
        if (part.empty() || part == ".") {
            continue;
        }

        if (!WorkspaceNative::IsValidComponent(part)) {
            return Resolved::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        current.absolute_ /= part;

        /*
         * A missing ancestor rules out existing descendants in a stable tree.
         */
        if (current.type_ == Type::directory) {
            const auto type = WorkspaceNative::EntryType(current.absolute_);
            if (!type) {
                return Resolved::Failure(type.GetError());
            }
            current.type_ = type.GetValue();
        }
    }

    /*
     * Entry-only operations never open a target. For content access reject devices,
     * pipes and files whose other names might lie outside this workspace.
     */
    if (access == WorkspaceAccess::CONTENT) {
        if (current.type_ == Type::symlink) {
            return Resolved::Failure(
                std::make_error_code(std::errc::too_many_symbolic_link_levels));
        }
        if (current.type_ == Type::regular) {
            std::error_code error;
            const auto      links = std::filesystem::hard_link_count(current.absolute_, error);
            if (error || links != 1) {
                return Resolved::Failure(
                    error ? error : std::make_error_code(std::errc::permission_denied));
            }
        } else if (current.type_ != Type::directory && current.type_ != Type::not_found) {
            return Resolved::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
    }
    return Resolved::Success(std::move(current));
}

}
