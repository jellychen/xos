/**
 * @file vfs.cc
 * @brief Component-aware mount dispatch for the resident kernel namespace.
 */

#include "fs/vfs.h"

#include "abi/file.h"
#include "abi/syscall.h"
#include "fs/rom.h"
#include "kernel/ram-fs.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/**
 * @brief Retains a zero-copy view of a validated system-image file.
 */
int OpenRom(const char* name, unsigned flags, VfsNode& node, unsigned) noexcept {
    if ((flags & kAccessMask) != kReadOnly || (flags & (kCreate | kTruncate))) {
        return -kReadOnlyFs;
    }

    const int index = FindRomFile(name);
    if (index < 0) {
        return -kNoEntry;
    }
    if (flags & kOpenDirectory) {
        return -kNotDirectory;
    }
    node = {
        GetRomFile(index),
        [](const void* object) noexcept { return static_cast<const RomFile*>(object)->Size(); },
        [](const void* object) noexcept -> const void* {
            return static_cast<const RomFile*>(object)->bytes_;
        },
        nullptr,
        nullptr};
    node.device_ = 2;
    node.inode_  = index + 2;
    node.mode_   = kModeRegular | (GetRomFile(index)->executable_ ? 0555 : 0444);
    return 0;
}

/**
 * @brief A mount owns a path component and resolves relative names underneath it.
 */
struct Mount {
    /**
     * @brief Name used to match this virtual file system.
     */
    const char* name_;

    /**
     * @brief Resolves a path into a virtual file node.
     */
    int (*open_)(const char*, unsigned, VfsNode&, unsigned) noexcept;

    /**
     * @brief Removes a name through the selected file system.
     */
    int (*unlink_)(const char*) noexcept;
};

constexpr Mount kMounts[] = {
    {"bin",     OpenRom,       nullptr},
    {   "", OpenRamNode, UnlinkRamNode}
};

/**
 * @brief Resolves flat mount roots without allowing a prefix match across components.
 */
const Mount& Resolve(const char*& path) noexcept {
    while (*path == '/') {
        ++path;
    }
    for (const auto& mount : kMounts) {
        const char* name = mount.name_;
        if (!*name) {
            return mount;
        }

        const char* cursor = path;
        while (*name && *name == *cursor) {
            ++name;
            ++cursor;
        }
        if (!*name && (!*cursor || *cursor == '/')) {
            while (*cursor == '/') {
                ++cursor;
            }
            path = cursor;
            return mount;
        }
    }
    return kMounts[1];
}

}  // namespace

int OpenVfs(const char* path, unsigned flags, VfsNode& node, unsigned mode) noexcept {
    constexpr unsigned supported = kAccessMask | kCreate | kExclusive | kTruncate | kAppend |
                                   kOpenNonblock | kOpenCloseOnExec | kOpenCloseOnFork |
                                   kOpenDirectory | kOpenNoFollow;
    if (!*path) {
        return -kNoEntry;
    }
    if ((flags & ~supported) || (flags & kAccessMask) == kAccessMask) {
        return -kInvalid;
    }

    const Mount& mount = Resolve(path);
    if (*path && !MatchesText(path, ".")) {
        return mount.open_(path, flags, node, mode);
    }
    if ((flags & kAccessMask) != kReadOnly || (flags & (kCreate | kTruncate))) {
        return -kIsDirectory;
    }
    node            = {};
    node.directory_ = mount.name_;
    node.device_    = *mount.name_ ? 2 : 1;
    node.inode_     = 1;
    node.mode_      = kModeDirectory | (*mount.name_ ? 0555 : 0755);
    return 0;
}

int UnlinkVfs(const char* path) noexcept {
    if (!*path) {
        return -kNoEntry;
    }

    const Mount& mount = Resolve(path);
    if (!*path) {
        return -kIsDirectory;
    }

    return mount.unlink_ ? mount.unlink_(path) : -kReadOnlyFs;
}

}  // namespace XOS::MiniOS::Detail
