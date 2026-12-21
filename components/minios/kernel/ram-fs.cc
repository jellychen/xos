/**
 * @file ram-fs.cc
 * @brief Directory and page ownership for the kernel's in-memory text files.
 */

#include "kernel/ram-fs.h"

#include "abi/file.h"
#include "abi/syscall.h"
#include "fs/vfs.h"
#include "kernel/console.h"
#include "kernel/page-pool.h"
#include "kernel/text.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/include/dirent.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Maximum name storage including the NUL terminator.
 */
constexpr size_t kNameCapacity = 32;

/**
 * @brief One directory slot, owning a page while the slot is occupied.
 */
struct File {
    /**
     * @brief Case-sensitive file name, valid while the entry owns a page.
     */
    char name_[kNameCapacity];

    /**
     * @brief Allocated page, or null when the slot is free.
     */
    Page* page_;

    /**
     * @brief Byte length independent of any embedded NULs.
     */
    size_t size_;

    /**
     * @brief Independent open file descriptions still borrowing this entry.
     */
    unsigned opens_;

    /**
     * @brief Zero for the main root, otherwise one plus the temporary mount index.
     */
    unsigned volume_;

    /**
     * @brief Permission bits and optional link or socket type, retained across renames.
     */
    unsigned mode_;

    /**
     * @brief Tests the socket type independently of the permission bits.
     * @return True when the slot holds a bound or stale socket name.
     */
    [[nodiscard]] bool IsSocket() const noexcept {
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_local_sockets
        return (mode_ & 0170000) == Abi::kModeSocket;
#else
        return false;
#endif
    }

    /**
     * @brief Distinguishes literal link bytes from writable file data.
     * @return True when this entry requires pathname substitution.
     */
    [[nodiscard]] bool IsLink() const noexcept {
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_symlinks
        return (mode_ & Abi::kModeSymbolicLink) == Abi::kModeSymbolicLink;
#else
        return false;
#endif
    }
};

/*
 * One directory slot per page, so either resource can be reused on deletion.
 */
constinit File g_files[kPageCount]{};

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_tmpfs
constinit char     g_names[kPageCount][kNameCapacity]{};
constinit bool     g_mounted[kPageCount]{};
constinit unsigned g_directoryOpens[kPageCount]{};
constinit unsigned g_directoryModes[kPageCount]{};

/**
 * @brief Matches a root-level directory and passes the remaining filename to the VFS.
 * @param name Relative path, advanced only for a mounted directory.
 * @return Volume number, zero for the root or negative errno.
 */
int SelectVolume(const char*& name) noexcept {
    for (unsigned i = 0; i < kPageCount; ++i) {
        if (!g_names[i][0]) {
            continue;
        }
        unsigned j = 0;
        while (name[j] && name[j] == g_names[i][j]) {
            ++j;
        }
        if (g_names[i][j] || (name[j] && name[j] != '/')) {
            continue;
        }
        if (!name[j] || !name[j + 1]) {
            return -Abi::kIsDirectory;
        }
        name += j + 1;
        return i + 1;
    }
    return 0;
}
#else
constexpr int SelectVolume(const char*&) noexcept {
    return 0;
}
#endif

/**
 * @brief Validates a single flat directory name.
 * @param name NUL-terminated candidate.
 * @return True for a supported, non-reserved name.
 */
bool IsValidName(const char* name) noexcept {
    if (*name == '\0' || MatchesText(name, ".") || MatchesText(name, "..")) {
        return false;
    }

    /*
     * The fixed directory has room for at most kNameCapacity - 1 name bytes.
     */
    for (size_t index = 0; name[index] != '\0'; ++index) {
        if (index >= kNameCapacity - 1 || name[index] == '/') {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds the occupied slot that matches a name.
 * @param name NUL-terminated name to find.
 * @return Borrowed directory entry, or null when there is no match.
 */
File* FindEntry(const char* name, unsigned volume = 0) noexcept {
    for (File& file : g_files) {
        if (file.volume_ == volume && file.page_ != nullptr && file.name_[0] &&
            MatchesText(file.name_, name)) {
            return &file;
        }
    }
    return nullptr;
}

/**
 * @brief Claims an empty directory entry and allocates its storage.
 * @param name Validated NUL-terminated name that fits the entry.
 * @return Newly occupied directory entry, or null when the filesystem is full.
 */
File* CreateEntry(const char* name, unsigned volume = 0) noexcept {
    for (File& file : g_files) {
        if (file.page_ == nullptr) {
            /*
             * An allocation failure must leave the directory slot unoccupied.
             */
            file.page_ = AllocatePage();
            if (file.page_ == nullptr) {
                return nullptr;
            }
            file.volume_ = volume;
            file.mode_   = 0644;
            CopyText(file.name_, name);
            return &file;
        }
    }
    return nullptr;
}

}  // namespace

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Finds a visible child using stable table slots as directory positions.
 * @param directory Pinned root or RAM directory node.
 * @param cursor Candidate position advanced past a returned child.
 * @param entry Native output record filled only for a visible child.
 * @return True for a child or false at end of directory.
 */
bool NextRamChild(const VfsNode& directory, size_t& cursor, dirent& entry) noexcept {
    /*
     * Positions zero and one are dot entries. The root also reserves position
     * two for the system image before the mutable directory slots.
     */
    unsigned volume = 0;
    size_t   base   = *directory.directory_ ? 2 : 3;
#if MINIOS_MODULE_tmpfs
    if (*directory.directory_) {
        /*
         * The open description pins the name slot until its final close.
         */
        for (unsigned i = 0; i < kPageCount; ++i) {
            if (directory.directory_ == g_names[i]) {
                volume = i + 1;
                break;
            }
        }
        if (!volume) {
            return false;
        }
    } else {
        while (cursor < base + kPageCount) {
            const size_t index = cursor++ - base;
            if (g_names[index][0]) {
                entry.d_ino  = g_mounted[index] ? 1 : kPageCount + index + 2;
                entry.d_type = DT_DIR;
                CopyText(entry.d_name, g_names[index]);
                return true;
            }
        }
        base += kPageCount;
    }
#endif

    /*
     * An unlinked file can still own its page through an open description.
     */
    while (cursor < base + kPageCount) {
        const size_t index = cursor++ - base;
        const auto&  file  = g_files[index];
        if (file.volume_ == volume && file.page_ && file.name_[0]) {
            entry.d_ino  = index + 2;
            entry.d_type = file.IsSocket() ? DT_SOCK : file.IsLink() ? DT_LNK : DT_REG;
            CopyText(entry.d_name, file.name_);
            return true;
        }
    }
    return false;
}
#endif

/**
 * @brief Validates input before allocating or changing a file.
 * @param name NUL-terminated file name.
 * @param text NUL-terminated replacement content.
 * @return Write result, including the reason for a rejected write.
 */
FileWriteResult WriteFile(const char* name, const char* text) noexcept {
    if (!IsValidName(name) || SelectVolume(name)) {
        return FileWriteResult::INVALID_NAME;
    }

    /*
     * Limit the scan to one page before attempting to copy.
     */
    size_t length = 0;
    while (length < kPageSize && text[length] != '\0') {
        ++length;
    }
    if (length == kPageSize) {
        return FileWriteResult::TOO_LARGE;
    }

    /*
     * Overwriting a file keeps its existing page, even when storage is full.
     */
    File* file = FindEntry(name);
    if (file == nullptr) {
        file = CreateEntry(name);
    }
    if (file == nullptr) {
        return FileWriteResult::FULL;
    }
    /*
     * Console writes bypass the user path walker. Never turn a bounded
     * link target into mutable file data through this shortcut.
     */
    if (file->IsLink() || file->IsSocket()) {
        return FileWriteResult::INVALID_NAME;
    }
    CopyText(file->page_->bytes_, text);
    file->size_ = length;
    return FileWriteResult::WRITTEN;
}

/**
 * @brief Resolves a file name to its current text.
 * @param name NUL-terminated lookup key.
 * @return Borrowed content, or null if the file is absent.
 */
const char* FindFile(const char* name) noexcept {
    const File* file = FindEntry(name);
    return file && !file->IsSocket() ? file->page_->bytes_ : nullptr;
}

/**
 * @brief Removes a directory entry and releases its page.
 * @param name NUL-terminated file name.
 * @return True when a live entry was found and removed.
 */
static bool RemoveEntry(const char* name, unsigned volume) noexcept {
    File* file = FindEntry(name, volume);
    if (file == nullptr) {
        return false;
    }
    file->name_[0] = 0;
    if (!file->opens_) {
        ReleasePage(*file->page_);
        *file = {};
    }
    return true;
}

#if defined(MINIOS_FOREGROUND_USER)
namespace {

/**
 * @brief Finds a root directory without acquiring an open reference.
 * @param name Checked root-relative pathname.
 * @return One-based child namespace or zero for a non-directory.
 */
unsigned DirectorySlot(const char* name) noexcept {
#if MINIOS_MODULE_tmpfs
    for (unsigned i = 0; i < kPageCount; ++i) {
        if (*g_names[i] && MatchesText(g_names[i], name)) {
            return i + 1;
        }
    }
#else
    static_cast<void>(name);
#endif
    return 0;
}

/**
 * @brief Distinguishes ordinary subdirectories from separate mounted devices.
 * @param slot One-based parent slot, zero for root.
 * @return Mount identifier or zero for the resident device.
 */
unsigned MountId(unsigned slot) noexcept {
#if MINIOS_MODULE_tmpfs
    return slot && g_mounted[slot - 1] ? slot : 0;
#else
    static_cast<void>(slot);
    return 0;
#endif
}

/**
 * @brief Recognizes immutable or externally managed namespace components.
 * @param name Root-relative path.
 * @return True for a reserved mount or one of its children.
 */
bool ReservedPath(const char* name) noexcept {
    constexpr const char* kReservedRoots[] = {"bin", "media"};
    for (const char* prefix : kReservedRoots) {
        unsigned i = 0;
        while (prefix[i] && name[i] == prefix[i]) {
            ++i;
        }
        if (!prefix[i] && (!name[i] || name[i] == '/')) {
            return true;
        }
    }
    return false;
}

}  // namespace

#if MINIOS_MODULE_symlinks
/**
 * @brief Borrows the target of a resident link without following it.
 * @param name Canonical root-relative name.
 * @param node Optional metadata valid under the foreground syscall gate.
 * @return Literal NUL-terminated bytes or null for any other node.
 */
const char* RamLinkTarget(const char* name, VfsNode* node) noexcept {
    const int   volume = SelectVolume(name);
    const File* file   = volume < 0 ? nullptr : FindEntry(name, volume);
    if (!file || !file->IsLink()) {
        return nullptr;
    }

    /*
     * An lstat snapshot does not acquire an open description. The caller
     * must finish copying the result before dropping the syscall gate.
     */
    if (node) {
        *node         = {};
        node->object_ = file;
        node->size_   = [](const void* object) noexcept {
            return static_cast<const File*>(object)->size_;
        };
        node->mode_   = file->mode_;
        node->inode_  = static_cast<unsigned>(file - g_files) + 2;
        node->device_ = MountId(volume) ? volume + 2 : 1;
    }
    return file->page_->bytes_;
}

/**
 * @brief Creates a resident symbolic link without opening its target.
 * @param name Canonical root-relative name with a resolved parent.
 * @param target Literal NUL-terminated text shorter than one page.
 * @return Zero on publication or negative errno without a new directory entry.
 */
int CreateRamLink(const char* name, const char* target) noexcept {
    using namespace Abi;
    if (!*name || DirectorySlot(name) || MatchesText(name, "bin") || MatchesText(name, "media")) {
        return -kExists;
    }
    if (ReservedPath(name)) {
        return -kReadOnlyFs;
    }
    const int volume = SelectVolume(name);
    if (volume < 0 || !IsValidName(name)) {
        return -kInvalid;
    }
    if (FindEntry(name, volume)) {
        return -kExists;
    }

    /*
     * Finish validation before claiming either resource. A zero-length
     * target is stored verbatim and fails only when it is followed.
     */
    size_t length = 0;
    while (length < kPageSize && target[length]) {
        ++length;
    }
    if (length == kPageSize) {
        return -kNameTooLong;
    }
    File* file = CreateEntry(name, volume);
    if (!file) {
        return -kNoSpace;
    }
    __builtin_memcpy(file->page_->bytes_, target, length + 1);
    file->size_ = length;
    file->mode_ = kModeSymbolicLink | 0777;
    return 0;
}
#endif

/**
 * @brief Moves a resident name under the foreground syscall gate.
 * @param source Canonical path relative to the root.
 * @param target Canonical replacement path relative to the root.
 * @param require_directory True for a destination with a trailing slash.
 * @return Zero or negative errno with both names preserved on failure.
 */
int RenameRamNode(const char* source, const char* target, bool require_directory) noexcept {
    using namespace Abi;
    if (!*source || !*target) {
        return -kBusy;
    }
    if (ReservedPath(source)) {
        return -kReadOnlyFs;
    }

    /*
     * Directory names are stable buffers. Keep the source slot so open
     * directory descriptors, children and working directories follow it.
     */
    const unsigned directory = DirectorySlot(source);
    const int      from      = directory ? 0 : SelectVolume(source);
    if (from < 0) {
        return from;
    }
    File* file = directory ? nullptr : FindEntry(source, from);
    if (!directory && !file) {
        return -kNoEntry;
    }
    if (MountId(directory)) {
        return -kBusy;
    }
    if (ReservedPath(target)) {
        return -kCrossDevice;
    }

    const unsigned replaced = DirectorySlot(target);
    const int      to       = replaced ? 0 : SelectVolume(target);
    if (to < 0) {
        return to;
    }
    if (MountId(replaced)) {
        return -kBusy;
    }
    if (MountId(from) != MountId(to)) {
        return -kCrossDevice;
    }
    if (!IsValidName(target)) {
        return -kInvalid;
    }

#if MINIOS_MODULE_tmpfs
    if (directory) {
        if (directory == replaced) {
            return 0;
        }
        if (FindEntry(target, to)) {
            return -kNotDirectory;
        }
        if (to) {
            return directory == static_cast<unsigned>(to) ? -kInvalid : -kUnsupported;
        }
        if (replaced) {
            /*
             * Removal checks emptiness, mount ownership and live references.
             * No allocation or fallible operation follows a successful removal.
             */
            if (const int error = TemporaryDirectory(Syscall::RMDIR, target, 0)) {
                return error;
            }
        }
        CopyText(g_names[directory - 1], target);
        return 0;
    }
#endif

    if (require_directory) {
        return -kNotDirectory;
    }
    if (replaced) {
        return -kIsDirectory;
    }
    if (from == to && MatchesText(source, target)) {
        return 0;
    }

    /*
     * Detach the destination only after validation. Its open descriptions
     * retain the old page until the last close, even at full capacity.
     */
    static_cast<void>(RemoveEntry(target, to));
    file->volume_ = to;
    CopyText(file->name_, target);
    return 0;
}
#endif

/**
 * @brief Removes only a name in the kernel shell root.
 * @param name Flat root file name.
 * @return True when a file was detached.
 */
bool RemoveFile(const char* name) noexcept {
    return RemoveEntry(name, 0);
}

#if MINIOS_MODULE_cp || MINIOS_MODULE_mv
const char* CopyRamFile(const char* source, const char* target, bool move) noexcept {
    File* file = FindEntry(source);
    if (!file) {
        return "file not found\n";
    }
    if (!IsValidName(target) || SelectVolume(target)) {
        return "invalid name\n";
    }
    auto* dest = FindEntry(target);
    if (file == dest) {
        return "same file\n";
    }
#if MINIOS_MODULE_mv
    if (move) {
        if (dest) {
            static_cast<void>(RemoveFile(target));
        }
        CopyText(file->name_, target);
        return "ok\n";
    }
#else
    static_cast<void>(move);
#endif
#if MINIOS_MODULE_cp
    if (file->IsSocket() || (dest && (dest->IsLink() || dest->IsSocket()))) {
        return "invalid name\n";
    }
    if (!dest) {
        dest = CreateEntry(target);
    }
    if (!dest) {
        return "filesystem full\n";
    }
    __builtin_memcpy(dest->page_->bytes_, file->page_->bytes_, file->size_);
    if (file->size_ < kPageSize) {
        dest->page_->bytes_[file->size_] = 0;
    }
    dest->size_ = file->size_;
    return "ok\n";
#else
    return "unknown command\n";
#endif
}
#endif

#if MINIOS_MODULE_wc
int RamFileSize(const char* name) noexcept {
    const File* file = FindEntry(name);
    return file ? static_cast<int>(file->size_) : -1;
}
#endif

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_tmpfs
/**
 * @brief Reclaims a complete mount only after every open description closes.
 * @param call Mount or directory operation.
 * @param path Root directory name.
 * @param mode Creation permissions for a new mount point.
 * @return Zero or negative errno with the previous mount intact.
 */
int TemporaryDirectory(Abi::Syscall call, const char* path, unsigned mode) noexcept {
    using namespace Abi;
    while (*path == '/') {
        ++path;
    }
    if (!IsValidName(path) || MatchesText(path, "bin") || MatchesText(path, "media")) {
        return -kInvalid;
    }
    if (FindEntry(path)) {
        return call == Syscall::MKDIR ? -kExists : -kNotDirectory;
    }

    unsigned free = kPageCount;
    for (unsigned i = 0; i < kPageCount; ++i) {
        if (!g_names[i][0]) {
            free = i;
            continue;
        }
        if (!MatchesText(path, g_names[i])) {
            continue;
        }
        if (call == Syscall::MKDIR) {
            return -kExists;
        }
        if (!g_mounted[i] && call != Syscall::UMOUNT) {
            for (const auto& file : g_files) {
                if (file.volume_ == i + 1) {
                    return call == Syscall::RMDIR && file.name_[0] ? -kNotEmpty : -kBusy;
                }
            }
        }
        if (g_directoryOpens[i]) {
            return -kBusy;
        }
        if (call == Syscall::UMOUNT) {
            if (!g_mounted[i]) {
                return -kInvalid;
            }
            for (const auto& file : g_files) {
                if (file.volume_ == i + 1 && file.opens_) {
                    return -kBusy;
                }
            }
            for (auto& file : g_files) {
                if (file.volume_ == i + 1) {
                    ReleasePage(*file.page_);
                    file = {};
                }
            }
            g_mounted[i] = false;
            return 0;
        }
        if (g_mounted[i]) {
            return -kBusy;
        }
        if (call == Syscall::RMDIR) {
            g_names[i][0] = 0;
        } else {
            g_mounted[i] = true;
        }
        return 0;
    }
    if (call != Syscall::MKDIR) {
        return -kNoEntry;
    }
    if (free == kPageCount) {
        return -kNoSpace;
    }
    g_directoryModes[free] = mode & 0777;
    CopyText(g_names[free], path);
    return 0;
}
#endif

/**
 * @brief Resizes a page-backed file, reserving its trailing text terminator.
 * @param object File retained by the opened VFS node.
 * @param length New logical size in bytes.
 * @return Zero or a size error before changing any bytes.
 */
static int ResizeRamFile(const void* object, size_t length) noexcept {
    if (length >= kPageSize) {
        return -Abi::kFileTooLarge;
    }

    auto& file = *static_cast<File*>(const_cast<void*>(object));
    if (length > file.size_) {
        __builtin_memset(file.page_->bytes_ + file.size_, 0, length - file.size_);
    }
    file.size_                 = length;
    file.page_->bytes_[length] = 0;
    return 0;
}

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_local_sockets
/**
 * @brief Publishes a new socket inode or looks up a live pathname.
 * @param name Validated root-relative path.
 * @param bind Create a new pinned socket node when true.
 * @return Slot plus two or negative errno.
 */
int RamSocketNode(const char* name, bool bind) noexcept {
    using namespace Abi;
    if (DirectorySlot(name)) {
        return bind ? -kAddressInUse : -kConnectionRefused;
    }
    const int volume = SelectVolume(name);
    if (volume < 0) {
        return volume;
    }
    if (!IsValidName(name)) {
        return -kNameTooLong;
    }
    auto* file = FindEntry(name, volume);
    if (!bind) {
        if (!file) {
            return -kNoEntry;
        }
        return file->IsSocket() ? static_cast<int>(file - g_files) + 2 : -kConnectionRefused;
    }

    if (file) {
        return -kAddressInUse;
    }
    file = CreateEntry(name, volume);
    if (!file) {
        return -kNoSpace;
    }
    file->mode_ = kModeSocket | 0777;
    ++file->opens_;
    return static_cast<int>(file - g_files) + 2;
}

/**
 * @brief Drops a binding pin while leaving the pathname until explicit unlink.
 * @param inode Slot identity returned to the binding endpoint.
 */
void ReleaseSocketNode(unsigned inode) noexcept {
    auto& file = g_files[inode - 2];
    if (!--file.opens_ && !file.name_[0]) {
        ReleasePage(*file.page_);
        file = {};
    }
}
#endif

/**
 * @brief Prints names in directory slot order, skipping unused entries.
 */
void ListFiles() noexcept {
    for (const File& file : g_files) {
        if (!file.volume_ && file.page_ != nullptr && file.name_[0]) {
            WriteText(file.name_);
            WriteCharacter('\n');
        }
    }
}

int OpenRamNode(const char* name, unsigned flags, VfsNode& node, unsigned mode) noexcept {
    using namespace Abi;
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_tmpfs
    for (unsigned i = 0; i < kPageCount; ++i) {
        if (!*g_names[i] || !MatchesText(name, g_names[i])) {
            continue;
        }
        if ((flags & kAccessMask) != kReadOnly || (flags & (kCreate | kTruncate))) {
            return -kIsDirectory;
        }

        ++g_directoryOpens[i];
        node         = {};
        node.object_ = &g_directoryOpens[i];
        node.close_  = [](const void* object) noexcept {
            --*static_cast<unsigned*>(const_cast<void*>(object));
        };
        node.directory_ = g_names[i];
        node.device_    = g_mounted[i] ? i + 3 : 1;
        node.inode_     = g_mounted[i] ? 1 : kPageCount + i + 2;
        node.mode_      = kModeDirectory | g_directoryModes[i];
        return 0;
    }
#endif
    const int volume = SelectVolume(name);
    if (volume < 0) {
        return volume;
    }
    if (!IsValidName(name) || ((flags & kTruncate) && (flags & kAccessMask) == kReadOnly)) {
        return -kInvalid;
    }
    File* file = FindEntry(name, volume);
    if (file && file->IsLink()) {
        return (flags & kCreate) && (flags & kExclusive) ? -kExists : -kLinkLoop;
    }
    if (flags & kOpenDirectory) {
        return file ? -kNotDirectory : -kNoEntry;
    }
    if (file && (flags & kCreate) && (flags & kExclusive)) {
        return -kExists;
    }
    if (!file) {
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        file = CreateEntry(name, volume);
        if (!file) {
            return -kNoSpace;
        }
        file->mode_ = mode & 0777;
    }
    if (file->IsSocket() && (flags & (kAccessMask | kTruncate))) {
        return -kInvalid;
    }
    if (flags & kTruncate) {
        static_cast<void>(ResizeRamFile(file, 0));
    }
    ++file->opens_;
    node = {
        file,
        [](const void* object) noexcept { return static_cast<const File*>(object)->size_; },
        [](const void* object) noexcept -> const void* {
            return static_cast<const File*>(object)->page_->bytes_;
        },
        [](const void* object, size_t offset, const void* data, size_t length) noexcept
            -> intptr_t {
            auto& file = *static_cast<File*>(const_cast<void*>(object));
            if (!length) {
                return 0;
            }
            if (offset >= kPageSize - 1) {
                return -kFileTooLarge;
            }

            const size_t room  = kPageSize - 1 - offset;
            const size_t count = length < room ? length : room;
            char*        bytes = file.page_->bytes_;
            if (offset > file.size_) {
                __builtin_memset(bytes + file.size_, 0, offset - file.size_);
            }
            __builtin_memcpy(bytes + offset, data, count);
            if (file.size_ < offset + count) {
                file.size_        = offset + count;
                bytes[file.size_] = 0;
            }
            return count;
        },
        [](const void* object) noexcept {
            auto& file = *static_cast<File*>(const_cast<void*>(object));
            if (!--file.opens_ && !file.name_[0]) {
                ReleasePage(*file.page_);
                file = {};
            }
        },
        ResizeRamFile};
    node.link_ = file->name_;
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_tmpfs
    node.device_ = volume && g_mounted[volume - 1] ? volume + 2 : 1;
#endif
    node.inode_ = static_cast<unsigned>(file - g_files) + 2;
    node.mode_  = file->IsSocket() ? file->mode_ : kModeRegular | file->mode_;
    return 0;
}

int UnlinkRamNode(const char* name) noexcept {
    const int volume = SelectVolume(name);
    if (volume < 0) {
        return volume;
    }
    return RemoveEntry(name, volume) ? 0 : -Abi::kNoEntry;
}

}  // namespace XOS::MiniOS::Detail
