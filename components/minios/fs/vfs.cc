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

/** @brief Retains a zero-copy view of a validated system-image file. */
int OpenRom(const char* name, unsigned flags, VfsNode& node) noexcept {
    if ((flags & kAccessMask) != kReadOnly || (flags & (kCreate | kTruncate))) {
        return -kReadOnlyFs;
    }
    const int index = FindRomFile(name);
    if (index < 0) {
        return -kNoEntry;
    }
    node = {
        GetRomFile(index),
        [](const void* object) noexcept { return static_cast<const RomFile*>(object)->Size(); },
        [](const void* object) noexcept -> const void* {
            return static_cast<const RomFile*>(object)->bytes_;
        },
        nullptr,
        nullptr};
    return 0;
}

/** @brief A mount owns a path component and resolves relative names underneath it. */
struct Mount {
    const char* name_;
    int (*open_)(const char*, unsigned, VfsNode&) noexcept;
    int (*unlink_)(const char*) noexcept;
};

constexpr Mount kMounts[] = {
    {"bin",     OpenRom,       nullptr},
    {   "", OpenRamNode, UnlinkRamNode}
};

/** @brief Resolves flat mount roots without allowing a prefix match across components. */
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

int OpenVfs(const char* path, unsigned flags, VfsNode& node) noexcept {
    constexpr unsigned supported =
        kAccessMask | kCreate | kExclusive | kTruncate | kAppend | kOpenNonblock | kOpenCloseOnExec;
    if (!*path) {
        return -kNoEntry;
    }
    if ((flags & ~supported) || (flags & kAccessMask) == kAccessMask) {
        return -kInvalid;
    }
    const Mount& mount = Resolve(path);
    return *path ? mount.open_(path, flags, node) : -kIsDirectory;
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
