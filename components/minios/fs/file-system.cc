/**
 * @file file-system.cc
 * @brief Hierarchical file storage, file descriptions and POSIX syscall handlers.
 */

#include "fs/file-system.h"

#include "abi/directory.h"
#include "abi/linux-dirent.h"
#include "abi/file.h"
#include "arch/arm64/boot-system.h"
#include "drivers/virtio-block.h"
#include "fs/disk.h"
#include "fs/node.h"
#include "fs/rom.h"
#include "kernel/console.h"
#include "kernel/text.h"
#include "process/process.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// Path traversal is bounded independently of the on-disk basename width.
constexpr unsigned kPathBytes    = 256;
constexpr unsigned kOpenFiles    = 24;
constexpr unsigned kRomDirectory = kInodeCount;
constexpr unsigned kRomFileBase  = kRomDirectory + 1;

/**
 * @brief State of an open file or directory.
 */
struct FileHandle : OpenDescription {
    /**
     * @brief Node index retained even after unlink.
     */
    unsigned inode_;
    /**
     * @brief File byte position or next directory slot cursor.
     */
    int64_t offset_;
};

// A loaded filesystem is the current in-memory tree. fsync publishes it to the block backend.
constinit Inode      g_nodes[kInodeCount]{};
constinit FileHandle g_files[kOpenFiles]{};
constinit bool       g_dirty = false;

/**
 * @brief Resolves the object type in the mutable filesystem or /bin mount.
 * @param inode Node number in the composite namespace.
 * @return Directory or regular-file kind.
 */
uint8_t NodeKind(unsigned inode) noexcept {
    return inode < kInodeCount ? g_nodes[inode].kind_
                               : (inode == kRomDirectory ? kDirectory : kRegular);
}

/**
 * @brief Gets an inode's parent, including virtual mount entries.
 * @param inode Node number in the composite namespace.
 * @return Parent directory inode.
 */
unsigned Parent(unsigned inode) noexcept {
    return inode < kInodeCount ? g_nodes[inode].parent_
                               : (inode == kRomDirectory ? 0 : kRomDirectory);
}

/**
 * @brief Returns bytes stored in an inode or in an immutable file image.
 * @param inode Regular file inode.
 * @param size Returns the readable byte count.
 * @return Borrowed file bytes.
 */
const uint8_t* FileData(unsigned inode, size_t& size) noexcept {
    if (inode < kInodeCount) {
        size = g_nodes[inode].size_;
        return g_nodes[inode].content_;
    }
    const RomFile& file = *GetRomFile(inode - kRomFileBase);
    size                = file.Size();
    return file.bytes_;
}

/**
 * @brief Copies a user pathname before doing any namespace operations.
 * @param space Caller address space.
 * @param address User string address.
 * @param output Kernel path buffer.
 * @return Zero, EFAULT for inaccessible user memory, or ENAMETOOLONG.
 */
int ReadPath(const AddressSpace& space, uintptr_t address, char (&output)[kPathBytes]) noexcept {
    for (unsigned index = 0; index < sizeof(output); ++index) {
        if (!space.Read(output + index, address + index, 1)) {
            return -kFault;
        }
        if (output[index] == '\0') {
            return 0;
        }
    }
    return -kNameTooLong;
}

/**
 * @brief Resolves one visible directory entry by its name.
 * @param directory Parent inode index.
 * @param name Borrowed basename.
 * @return Inode number or a negative error.
 */
int FindChild(unsigned directory, const char* name) noexcept {
    if (directory == 0 && MatchesText(name, "bin")) {
        return kRomDirectory;
    }
    if (directory == kRomDirectory) {
        const int index = FindRomFile(name);
        return index < 0 ? -kNoEntry : static_cast<int>(kRomFileBase) + index;
    }
    for (unsigned index = 1; index < kInodeCount; ++index) {
        const Inode& node = g_nodes[index];
        if (node.linked_ && node.parent_ == directory && MatchesText(node.name_, name)) {
            return static_cast<int>(index);
        }
    }
    return -kNoEntry;
}

/**
 * @brief Resolves a path or separates its final component for creation.
 * @param origin Starting directory inode for relative paths.
 * @param path NUL-terminated pathname.
 * @param leaf Writable basename buffer to retrieve the parent, or null to retrieve the node.
 * @return Directory or target inode number, or a negated error.
 */
int Resolve(unsigned origin, const char* path, char* leaf = nullptr) noexcept {
    if (*path == '\0') {
        return -kNoEntry;
    }
    unsigned directory = *path == '/' ? 0 : origin;
    while (*path == '/') {
        ++path;
    }
    if (*path == '\0') {
        return leaf == nullptr ? 0 : -kExists;
    }

    while (*path != '\0') {
        if (NodeKind(directory) != kDirectory) {
            return -kNotDirectory;
        }
        char     part[kNameBytes];
        unsigned length = 0;
        while (*path != '\0' && *path != '/') {
            if (length == sizeof(part) - 1) {
                return -kNameTooLong;
            }
            part[length++] = *path++;
        }
        part[length]     = '\0';
        const bool slash = *path == '/';
        while (*path == '/') {
            ++path;
        }
        if (*path == '\0' && leaf != nullptr) {
            if (MatchesText(part, ".") || MatchesText(part, "..")) {
                return -kExists;
            }
            CopyText(leaf, part);
            return static_cast<int>(directory);
        }

        if (MatchesText(part, "..")) {
            directory = Parent(directory);
        } else if (!MatchesText(part, ".")) {
            const int child = FindChild(directory, part);
            if (child < 0) {
                return child;
            }
            directory = static_cast<unsigned>(child);
        }
        if (*path == '\0' && slash && NodeKind(directory) != kDirectory) {
            return -kNotDirectory;
        }
    }
    return static_cast<int>(directory);
}

/**
 * @brief Creates an empty inode under a resolved directory.
 * @param origin Starting directory for relative paths.
 * @param path Desired pathname.
 * @param kind Regular file or directory.
 * @param mode POSIX permission bits, masked to 0777.
 * @return New inode index or a negated error.
 */
int Create(unsigned origin, const char* path, uint8_t kind, unsigned mode) noexcept {
    char      name[kNameBytes];
    const int parent = Resolve(origin, path, name);
    if (parent < 0) {
        return parent;
    }
    if (static_cast<unsigned>(parent) >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (FindChild(parent, name) >= 0) {
        return -kExists;
    }

    if (kind == kRegular) {
        const char* end = path;
        while (*end != '\0') {
            ++end;
        }
        if (end[-1] == '/') {
            return -kNoEntry;
        }
    }
    for (unsigned index = 1; index < kInodeCount; ++index) {
        Inode& node = g_nodes[index];
        if (node.kind_ == 0) {
            node         = {};
            node.kind_   = kind;
            node.linked_ = 1;
            node.parent_ = static_cast<uint16_t>(parent);
            node.mode_   = static_cast<uint16_t>(mode & 0777);
            CopyText(node.name_, name);
            g_dirty = true;
            return static_cast<int>(index);
        }
    }
    return -kNoSpace;
}

/**
 * @brief Determines whether an inode must be retained for an open descriptor.
 * @param inode Inode index to check.
 * @return True if an open file description holds the inode.
 */
bool IsOpen(unsigned inode) noexcept {
    for (const FileHandle& handle : g_files) {
        if (handle.references_ != 0 && handle.inode_ == inode) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Frees an unlinked inode once its last descriptor is closed.
 * @param inode Node index.
 */
void Reap(unsigned inode) noexcept {
    if (inode < kInodeCount && !g_nodes[inode].linked_ && !IsOpen(inode)) {
        g_nodes[inode] = {};
    }
}

/**
 * @brief Ends the last open reference and reaps the inode when it has been unlinked.
 * @param description File description whose reference count reached zero.
 */
void ReleaseFile(OpenDescription& description) noexcept {
    Reap(static_cast<FileHandle&>(description).inode_);
}

/**
 * @brief Resizes a regular inode, discarding truncated bytes and zero-filling new space.
 * @param inode Existing inode.
 * @param length Requested file size.
 * @return Zero or a negated ABI error.
 */
int SetFileLength(unsigned inode, int64_t length) noexcept {
    if (length < 0) {
        return -kInvalid;
    }
    if (NodeKind(inode) != kRegular) {
        return -kIsDirectory;
    }
    if (inode >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (length > kFileBytes) {
        return -kFileTooLarge;
    }

    Inode&         node  = g_nodes[inode];
    const uint32_t size  = static_cast<uint32_t>(length);
    const uint32_t begin = size < node.size_ ? size : node.size_;
    const uint32_t end   = size > node.size_ ? size : node.size_;
    for (uint32_t index = begin; index < end; ++index) {
        node.content_[index] = 0;
    }
    g_dirty |= size != node.size_;
    node.size_ = size;
    return 0;
}

/**
 * @brief Opens an existing or newly created regular file or directory.
 * @param process Descriptor owner.
 * @param origin Starting directory for relative paths.
 * @param path Checked pathname.
 * @param flags POSIX open flags.
 * @param mode Permissions used for O_CREAT.
 * @return Open descriptor or a negated error.
 */
int Open(
    Process&    process,
    unsigned    origin,
    const char* path,
    unsigned    flags,
    unsigned    mode) noexcept {
    constexpr unsigned allowed = kAccessMask | kCreate | kExclusive | kTruncate | kAppend |
                                 kOpenDirectory | kOpenCloseOnExec | kOpenNonblock;
    const unsigned access = flags & kAccessMask;
    if ((flags & ~allowed) || access == kAccessMask ||
        (access == kReadOnly && (flags & kTruncate)) ||
        ((flags & kCreate) && (flags & kOpenDirectory))) {
        return -kInvalid;
    }

    int inode = Resolve(origin, path);
    if (inode >= 0) {
        if ((flags & (kCreate | kExclusive)) == (kCreate | kExclusive)) {
            return -kExists;
        }
        if (static_cast<unsigned>(inode) >= kInodeCount &&
            (access != kReadOnly || (flags & (kCreate | kTruncate)) != 0)) {
            return -kReadOnlyFs;
        }
        if (NodeKind(inode) == kDirectory && (access != kReadOnly || (flags & kCreate) != 0)) {
            return -kIsDirectory;
        }
        if ((flags & kOpenDirectory) && NodeKind(inode) != kDirectory) {
            return -kNotDirectory;
        }
    } else if (inode != -kNoEntry || (flags & kCreate) == 0) {
        return inode;
    }

    for (FileHandle& handle : g_files) {
        if (handle.references_ != 0) {
            continue;
        }
        static_cast<OpenDescription&>(handle) = {DescriptorKind::FILE, 0, ReleaseFile};
        const int fd =
            ClaimDescriptor(process, handle, (flags & kOpenCloseOnExec) != 0 ? kCloseOnExec : 0);
        if (fd < 0) {
            return -kFileLimit;
        }
        if (inode < 0) {
            inode = Create(origin, path, kRegular, mode);
            if (inode < 0) {
                handle.release_ = nullptr;
                process.descriptors_[fd].Reset();
                return inode;
            }
        }

        if (flags & kTruncate) {
            // The lookup above has already verified a writable regular inode.
            static_cast<void>(SetFileLength(inode, 0));
        }
        handle.inode_  = static_cast<unsigned>(inode);
        handle.status_ = flags & (kAccessMask | kMutableStatus | kOpenDirectory);
        handle.offset_ = 0;
        return fd;
    }
    return -kFileLimit;
}

/**
 * @brief Determines if a directory can be detached from its parent.
 * @param inode Mutable directory inode whose identity would otherwise be lost.
 * @return Zero or an error for a nonempty or in-use directory.
 */
int CheckEmptyDirectory(unsigned inode) noexcept {
    for (unsigned index = 1; index < kInodeCount; ++index) {
        if (g_nodes[index].linked_ && g_nodes[index].parent_ == inode) {
            return -kNotEmpty;
        }
    }
    return IsOpen(inode) || IsWorkingDirectory(inode) ? -kBusy : 0;
}

/**
 * @brief Unlinks a file or removes an empty directory without invalidating open files.
 * @param origin Starting directory for relative paths.
 * @param path Checked pathname.
 * @param directory True for rmdir, false for unlink.
 * @return Zero or a negated error.
 */
int Remove(unsigned origin, const char* path, bool directory) noexcept {
    const int inode = Resolve(origin, path);
    if (inode < 0) {
        return inode;
    }
    if (inode == 0) {
        return -kInvalid;
    }
    if (static_cast<unsigned>(inode) >= kInodeCount) {
        return -kReadOnlyFs;
    }
    Inode& node = g_nodes[inode];
    if ((node.kind_ == kDirectory) != directory) {
        return directory ? -kNotDirectory : -kIsDirectory;
    }

    if (directory) {
        char leaf[kNameBytes];
        if (Resolve(origin, path, leaf) < 0) {
            return -kInvalid;
        }
        const int status = CheckEmptyDirectory(inode);
        if (status != 0) {
            return status;
        }
    }
    node.linked_ = 0;
    Reap(inode);
    g_dirty = true;
    return 0;
}

/**
 * @brief Moves a directory entry without changing the source inode or open file references.
 * @param oldOrigin Starting directory for a relative source.
 * @param oldPath Existing name to move.
 * @param newOrigin Starting directory for a relative destination.
 * @param newPath Destination name, optionally replacing an existing compatible object.
 * @return Zero or a negated error. Validation failures leave the namespace unchanged.
 */
int Rename(
    unsigned    oldOrigin,
    const char* oldPath,
    unsigned    newOrigin,
    const char* newPath) noexcept {
    const int inode = Resolve(oldOrigin, oldPath);
    if (inode < 0) {
        return inode;
    }

    char oldName[kNameBytes];
    if (inode == 0 || Resolve(oldOrigin, oldPath, oldName) < 0) {
        return -kInvalid;
    }
    if (static_cast<unsigned>(inode) >= kInodeCount) {
        return -kReadOnlyFs;
    }

    char      newName[kNameBytes];
    const int newParent = Resolve(newOrigin, newPath, newName);
    if (newParent < 0) {
        return newParent == -kExists ? -kInvalid : newParent;
    }
    if (static_cast<unsigned>(newParent) >= kInodeCount) {
        return -kCrossDevice;
    }

    Inode&     node      = g_nodes[inode];
    const bool directory = node.kind_ == kDirectory;
    if (directory) {
        // Root is its own parent. No source directory can become one of its descendants.
        for (unsigned ancestor = newParent; ancestor != 0; ancestor = Parent(ancestor)) {
            if (ancestor == static_cast<unsigned>(inode)) {
                return -kInvalid;
            }
        }
    } else {
        const char* end = newPath;
        while (*end != '\0') {
            ++end;
        }
        if (end[-1] == '/') {
            return -kNotDirectory;
        }
    }

    const int destination = FindChild(newParent, newName);
    if (destination == inode) {
        return 0;
    }
    if (destination >= 0) {
        if (static_cast<unsigned>(destination) >= kInodeCount) {
            return -kBusy;
        }
        Inode& replaced = g_nodes[destination];
        if (directory != (replaced.kind_ == kDirectory)) {
            return directory ? -kNotDirectory : -kIsDirectory;
        }
        if (directory) {
            const int status = CheckEmptyDirectory(destination);
            if (status != 0) {
                return status;
            }
        }
        // An open description of the old destination still owns its original inode.
        replaced.linked_ = 0;
        Reap(destination);
    }

    node.parent_ = static_cast<uint16_t>(newParent);
    CopyText(node.name_, newName);
    g_dirty = true;
    return 0;
}

/**
 * @brief Looks up a node's metadata independently of the caller's user ABI.
 * @param inode Node to inspect.
 * @return Filesystem metadata in internal form.
 */
FileInfo InspectInode(unsigned inode) noexcept {
    if (inode >= kInodeCount) {
        const bool     directory = inode == kRomDirectory;
        const RomFile* file      = directory ? nullptr : GetRomFile(inode - kRomFileBase);
        const size_t   size      = file == nullptr ? 0 : file->Size();
        const unsigned mode =
            directory ? kModeDirectory | 0555u : kModeRegular | (file->executable_ ? 0555u : 0444u);
        return {
            inode + 1,
            size,
            mode,
            directory ? 2u : 1u,
            2,
            0,
            0,
            0,
            kFileBytes,
            static_cast<int64_t>((size + 511) / 512),
            {}};
    }
    const Inode&   node  = g_nodes[inode];
    const unsigned type  = node.kind_ == kDirectory ? kModeDirectory : kModeRegular;
    unsigned       links = node.linked_;
    if (node.kind_ == kDirectory) {
        links = inode == 0 ? 3 : 2;
        for (unsigned index = 1; index < kInodeCount; ++index) {
            if (g_nodes[index].linked_ && g_nodes[index].kind_ == kDirectory &&
                g_nodes[index].parent_ == inode &&
                (inode != 0 || !MatchesText(g_nodes[index].name_, "bin"))) {
                ++links;
            }
        }
    }
    return {
        inode + 1,
        node.size_,
        node.mode_ | type,
        links,
        1,
        0,
        0,
        0,
        kFileBytes,
        (node.size_ + 511) / 512,
        {}};
}

/**
 * @brief Writes metadata in the native MiniOS user ABI.
 * @param space Caller address space.
 * @param inode Node to inspect.
 * @param output Writable user destination.
 * @return Zero or EFAULT.
 */
int Stat(AddressSpace& space, unsigned inode, uintptr_t output) noexcept {
    const FileInfo info = InspectInode(inode);
    return space.Write(output, &info, sizeof(info)) ? 0 : -kFault;
}

/**
 * @brief Resolves a file descriptor that refers to an open directory.
 * @param process Calling process.
 * @param fd Candidate open directory descriptor.
 * @return Directory inode or a negative descriptor/type error.
 */
int DirectoryFromDescriptor(const Process& process, uint64_t fd) noexcept {
    const DescriptorKind kind = GetDescriptor(process, fd);
    if (kind == DescriptorKind::FREE) {
        return -kBadDescriptor;
    }
    if (kind != DescriptorKind::FILE) {
        return -kNotDirectory;
    }
    const auto& handle = *static_cast<const FileHandle*>(process.descriptors_[fd].Get());
    return NodeKind(handle.inode_) == kDirectory ? static_cast<int>(handle.inode_) : -kNotDirectory;
}

/**
 * @brief Selects a starting directory for a POSIX directory-relative path.
 * @param process Calling process.
 * @param fd Directory descriptor or AT_FDCWD.
 * @param path Copied path, which can also be absolute.
 * @return Directory inode or a negative error.
 */
int PathOrigin(const Process& process, uint64_t fd, const char* path) noexcept {
    if (*path == '/') {
        return 0;
    }
    return fd == static_cast<uint64_t>(kAtCurrentDirectory)
               ? static_cast<int>(process.working_directory_)
               : DirectoryFromDescriptor(process, fd);
}

/**
 * @brief Uses the resolved directory as the caller's working directory.
 * @param process Process changing directories.
 * @param inode Resolved inode or negative path error.
 * @return Zero or a negative error.
 */
int SetWorkingDirectory(Process& process, int inode) noexcept {
    if (inode < 0) {
        return inode;
    }
    if (NodeKind(inode) != kDirectory) {
        return -kNotDirectory;
    }
    process.working_directory_ = static_cast<unsigned>(inode);
    return 0;
}

/**
 * @brief Reconstructs a physical absolute path using the directory's current ancestry.
 * @param process Caller whose directory and memory are used.
 * @param output User address of the result buffer.
 * @param capacity Available bytes including the final NUL.
 * @return Bytes including the terminator, or a negative error. A short buffer is unchanged.
 */
int GetWorkingDirectory(Process& process, uintptr_t output, size_t capacity) noexcept {
    char        path[kInodeCount * kNameBytes + 1];
    char* const end  = path + sizeof(path);
    char*       next = end - 1;
    *next            = '\0';

    // A renamed ancestor changes the displayed path without changing the process's inode.
    for (unsigned inode = process.working_directory_; inode != 0; inode = Parent(inode)) {
        const char* name = inode == kRomDirectory ? "bin" : g_nodes[inode].name_;
        const char* last = name;
        while (*last != '\0') {
            ++last;
        }
        while (last != name) {
            *--next = *--last;
        }
        *--next = '/';
    }
    if (next == end - 1) {
        *--next = '/';
    }
    const size_t bytes = end - next;
    if (capacity == 0) {
        return -kInvalid;
    }
    if (capacity < bytes) {
        return -kRange;
    }
    return process.space_.Write(output, next, bytes) ? static_cast<int>(bytes) : -kFault;
}

/**
 * @brief Copies both names and resolves both origins before changing any entry.
 * @param process Caller owning the user pointers and directory descriptors.
 * @param args Renameat descriptor and pathname arguments.
 * @return Zero or a negative error.
 */
int DispatchRename(Process& process, const uint64_t* args) noexcept {
    char oldPath[kPathBytes];
    char newPath[kPathBytes];
    int  status = ReadPath(process.space_, args[1], oldPath);
    if (status == 0) {
        status = ReadPath(process.space_, args[3], newPath);
    }
    if (status != 0) {
        return status;
    }
    const int oldOrigin = PathOrigin(process, args[0], oldPath);
    if (oldOrigin < 0) {
        return oldOrigin;
    }
    const int newOrigin = PathOrigin(process, args[2], newPath);
    return newOrigin < 0 ? newOrigin : Rename(oldOrigin, oldPath, newOrigin, newPath);
}

/**
 * @brief Handles filesystem syscalls that address an object by one pathname.
 * @param process Calling process.
 * @param call Path operation.
 * @param args Saved operation arguments.
 * @return Signed operation result.
 */
int64_t DispatchPath(Process& process, Syscall call, const uint64_t* args) noexcept {
    const bool at = call == Syscall::OPENAT || call == Syscall::MKDIRAT ||
                    call == Syscall::UNLINKAT || call == Syscall::FSTATAT;
    const uint64_t dir = at ? *args++ : static_cast<uint64_t>(kAtCurrentDirectory);
    char           path[kPathBytes];
    const int      status = ReadPath(process.space_, args[0], path);
    if (status != 0) {
        return status;
    }
    const int origin = PathOrigin(process, dir, path);
    if (origin < 0) {
        return origin;
    }

    switch (call) {
    case Syscall::OPEN:
    case Syscall::OPENAT:  return Open(process, origin, path, args[1], args[2]);
    case Syscall::MKDIR:
    case Syscall::MKDIRAT: {
        const int result = Create(origin, path, kDirectory, args[1]);
        return result < 0 ? result : 0;
    }
    case Syscall::UNLINK: return Remove(origin, path, false);
    case Syscall::RMDIR:  return Remove(origin, path, true);
    case Syscall::UNLINKAT:
        if (args[1] != 0 && args[1] != kAtRemoveDirectory) {
            return -kInvalid;
        }
        return Remove(origin, path, args[1] == kAtRemoveDirectory);
    case Syscall::STAT:
    case Syscall::FSTATAT: {
        if (call == Syscall::FSTATAT && args[2] != 0 && args[2] != kAtNoFollow) {
            return -kInvalid;
        }
        const int inode = Resolve(origin, path);
        return inode < 0 ? inode : Stat(process.space_, inode, args[1]);
    }
    case Syscall::CHDIR:    return SetWorkingDirectory(process, Resolve(origin, path));
    case Syscall::TRUNCATE: {
        const int inode = Resolve(origin, path);
        return inode < 0 ? inode : SetFileLength(inode, args[1]);
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Copies regular-file bytes without changing the open description's offset.
 * @param process Caller owning the destination.
 * @param handle Open file description.
 * @param output Writable user buffer.
 * @param length Byte count requested.
 * @param offset First file byte.
 * @return Copied bytes, zero at EOF, or a negated error.
 */
int64_t ReadAt(
    Process&          process,
    const FileHandle& handle,
    uintptr_t         output,
    size_t            length,
    int64_t           offset) noexcept {
    if ((handle.status_ & kAccessMask) == kWriteOnly) {
        return -kBadDescriptor;
    }
    if (offset < 0) {
        return -kInvalid;
    }
    if (NodeKind(handle.inode_) == kDirectory) {
        return -kIsDirectory;
    }

    size_t         size;
    const uint8_t* data = FileData(handle.inode_, size);
    if (static_cast<uint64_t>(offset) >= size || length == 0) {
        return 0;
    }
    const size_t available = size - offset;
    const size_t count     = available < length ? available : length;
    return process.space_.Write(output, data + offset, count) ? static_cast<int64_t>(count)
                                                              : -kFault;
}

/**
 * @brief Writes regular-file bytes while leaving the open description's offset unchanged.
 * @param process Caller owning the source bytes.
 * @param handle Writable open description.
 * @param input Readable user buffer.
 * @param length Byte count requested.
 * @param offset Explicit byte offset.
 * @return Actual bytes written or a negated error.
 */
int64_t WriteAt(
    Process&          process,
    const FileHandle& handle,
    uintptr_t         input,
    size_t            length,
    int64_t           offset) noexcept {
    if ((handle.status_ & kAccessMask) == kReadOnly) {
        return -kBadDescriptor;
    }
    if (offset < 0) {
        return -kInvalid;
    }
    if (handle.inode_ >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (length == 0) {
        return 0;
    }

    if (offset >= kFileBytes) {
        return -kFileTooLarge;
    }
    Inode&       node     = g_nodes[handle.inode_];
    const size_t capacity = kFileBytes - offset;
    const size_t count    = capacity < length ? capacity : length;
    if (!process.space_.Read(node.content_ + offset, input, count)) {
        return -kFault;
    }
    for (size_t index = node.size_; index < static_cast<size_t>(offset); ++index) {
        node.content_[index] = 0;
    }
    if (offset + count > node.size_) {
        node.size_ = static_cast<uint32_t>(offset + count);
    }
    g_dirty = true;
    return count;
}

/**
 * @brief Reads from the shared open offset and advances it after a successful copy.
 * @param process Caller owning the destination.
 * @param handle Open file description.
 * @param output Writable user buffer.
 * @param length Requested count in bytes.
 * @return Bytes read, zero at EOF, or a negated error.
 */
int64_t Read(Process& process, FileHandle& handle, uintptr_t output, size_t length) noexcept {
    const int64_t result = ReadAt(process, handle, output, length, handle.offset_);
    if (result > 0) {
        handle.offset_ += result;
    }
    return result;
}

/**
 * @brief Writes at the shared offset or EOF and advances that offset after success.
 * @param process Caller owning the source bytes.
 * @param handle Open file description.
 * @param input Readable user buffer.
 * @param length Requested count in bytes.
 * @return Bytes written or a negated error.
 */
int64_t Write(Process& process, FileHandle& handle, uintptr_t input, size_t length) noexcept {
    int64_t offset = handle.offset_;
    if ((handle.status_ & kAppend) != 0 && handle.inode_ < kInodeCount) {
        offset = g_nodes[handle.inode_].size_;
    }
    const int64_t result = WriteAt(process, handle, input, length, offset);
    if (result > 0) {
        handle.offset_ = offset + result;
    }
    return result;
}

/**
 * @brief Changes a regular file position while safely adding signed offsets.
 * @param handle Open file description.
 * @param delta File position change.
 * @param origin Zero for start, one for position, two for end.
 * @return New byte position or a negated error.
 */
int64_t Seek(FileHandle& handle, int64_t delta, unsigned origin) noexcept {
    if (origin > 2 || NodeKind(handle.inode_) != kRegular) {
        return -kInvalid;
    }
    size_t size;
    static_cast<void>(FileData(handle.inode_, size));
    const int64_t base =
        origin == 0 ? 0 : (origin == 1 ? handle.offset_ : static_cast<int64_t>(size));
    int64_t next;
    if (__builtin_add_overflow(base, delta, &next) || next < 0) {
        return -kInvalid;
    }
    handle.offset_ = next;
    return next;
}

/**
 * @brief Finds a directory entry without committing the cursor.
 * @param handle Directory description.
 * @param info Kernel output record.
 * @param after Cursor to commit when the record is copied.
 * @return One entry, zero at end, or negative error.
 */
int NextDirectory(const FileHandle& handle, DirectoryInfo& info, int64_t& after) noexcept {
    const unsigned directory = handle.inode_;
    if (NodeKind(directory) != kDirectory) {
        return -kNotDirectory;
    }
    for (int64_t next = handle.offset_;; ++next) {
        unsigned    index = directory;
        const char* name  = ".";
        if (next == 1) {
            index = Parent(directory);
            name  = "..";
        } else if (next >= 2 && directory == kRomDirectory) {
            const auto     entry = static_cast<unsigned>(next - 2);
            const RomFile* file  = GetRomFile(entry);
            if (file == nullptr) {
                return 0;
            }
            index = kRomFileBase + entry;
            name  = file->name_;
        } else if (next == 2 && directory == 0) {
            index = kRomDirectory;
            name  = "bin";
        } else if (next >= 2) {
            index = static_cast<unsigned>(next - 2 - (directory == 0 ? 1 : 0));
            if (index >= kInodeCount) {
                return 0;
            }
            const Inode& candidate = g_nodes[index];
            if (index == 0 || !candidate.linked_ || candidate.parent_ != directory ||
                (directory == 0 && MatchesText(candidate.name_, "bin"))) {
                continue;
            }
            name = candidate.name_;
        }
        info.inode_ = index + 1;
        info.type_  = NodeKind(index) == kDirectory ? 4 : 8;
        CopyText(info.name_, name);
        after = next + 1;
        return 1;
    }
}

/**
 * @brief Copies the next record for a caller using the native MiniOS directory ABI.
 * @param space Directory reader's userspace.
 * @param handle Open directory description.
 * @param output User output record.
 * @return One, EOF, or a negative error.
 */
int ReadDirectory(AddressSpace& space, FileHandle& handle, uintptr_t output) noexcept {
    DirectoryInfo info{};
    int64_t       after;
    const int     status = NextDirectory(handle, info, after);
    if (status <= 0) {
        return status;
    }
    if (!space.Write(output, &info, sizeof(info))) {
        return -kFault;
    }
    handle.offset_ = after;
    return 1;
}

}  // namespace

/**
 * @brief Establishes an empty root and mounts a durable snapshot when present.
 */
void InitializeFileSystem() noexcept {
    g_nodes[0].kind_       = kDirectory;
    g_nodes[0].linked_     = 1;
    g_nodes[0].mode_       = 0755;
    const auto* bootSystem = reinterpret_cast<const unsigned char*>(kBootSystemBase);
    if (!MountRomFiles(bootSystem, kBootSystemCapacity)) {
        WriteText("MiniOS: invalid /bin system image\n");
    }
    InitializeBlockDevice();
    MountSnapshot(g_nodes);
}

/**
 * @brief Resolves a user pathname and returns status in a kernel record.
 * @param process Caller and working-directory owner.
 * @param directory Open directory descriptor or AT_FDCWD.
 * @param address User pathname pointer.
 * @param flags Supported AT_* flags.
 * @param output Metadata on success.
 * @return Zero or a negative ABI error.
 */
int InspectPath(
    Process&       process,
    uint64_t       directory,
    uintptr_t      address,
    unsigned       flags,
    Abi::FileInfo& output) noexcept {
    constexpr unsigned emptyPath = 0x1000;
    if ((flags & ~(kAtNoFollow | emptyPath)) != 0) {
        return -kInvalid;
    }
    char path[kPathBytes];
    if (address == 0 && (flags & emptyPath) != 0) {
        path[0] = '\0';
    } else if (const int status = ReadPath(process.space_, address, path); status != 0) {
        return status;
    }
    if (path[0] == '\0' && (flags & emptyPath) != 0) {
        if (directory == static_cast<uint64_t>(kAtCurrentDirectory)) {
            output = InspectInode(process.working_directory_);
            return 0;
        }
        return InspectDescriptor(process, directory, output);
    }
    const int origin = PathOrigin(process, directory, path);
    if (origin < 0) {
        return origin;
    }
    const int inode = Resolve(origin, path);
    if (inode < 0) {
        return inode;
    }
    output = InspectInode(inode);
    return 0;
}

/**
 * @brief Produces descriptor metadata for regular files, directories and special open handles.
 * @param process Descriptor owner.
 * @param fd Open descriptor number.
 * @param output Metadata on success.
 * @return Zero or a negative ABI error.
 */
int InspectDescriptor(Process& process, uint64_t fd, Abi::FileInfo& output) noexcept {
    const Descriptor* descriptor = ResolveDescriptor(process, fd);
    if (descriptor == nullptr) {
        return -kBadDescriptor;
    }
    const OpenDescription& description = *descriptor->Get();
    unsigned               mode;
    switch (description.kind_) {
    case DescriptorKind::FILE:
        output = InspectInode(static_cast<const FileHandle&>(description).inode_);
        return 0;
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::CONSOLE_OUT: mode = 0020000; break;
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE:  mode = 0010000; break;
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:      mode = 0140000; break;
    default:                          return -kBadDescriptor;
    }
    output             = {};
    output.mode_       = mode | 0666u;
    output.links_      = 1;
    output.block_size_ = kFileBytes;
    return 0;
}

/**
 * @brief Writes aligned Linux getdents64 records into a bounded user buffer.
 * @param process Current descriptor and output owner.
 * @param fd Open directory descriptor.
 * @param address User output buffer.
 * @param capacity Number of writable bytes supplied by the caller.
 * @return Bytes copied, zero at EOF, or a negative ABI error.
 */
int64_t
ReadLinuxDirectory(Process& process, uint64_t fd, uintptr_t address, size_t capacity) noexcept {
    Descriptor* slot = ResolveDescriptor(process, fd);
    if (slot == nullptr) {
        return -kBadDescriptor;
    }
    if (slot->Get()->kind_ != DescriptorKind::FILE) {
        return -kNotDirectory;
    }
    auto&  handle  = static_cast<FileHandle&>(*slot->Get());
    size_t written = 0;
    for (;;) {
        DirectoryInfo info{};
        int64_t       after;
        const int     status = NextDirectory(handle, info, after);
        if (status <= 0) {
            return written != 0 ? static_cast<int64_t>(written) : status;
        }

        LinuxDirent record{};
        record.inode_     = info.inode_;
        record.next_      = after;
        record.type_      = info.type_;
        size_t nameLength = 0;
        while (info.name_[nameLength] != '\0') {
            record.name_[nameLength] = info.name_[nameLength];
            ++nameLength;
        }
        const size_t bytes = (offsetof(LinuxDirent, name_) + nameLength + 1 + 7) & ~size_t{7};
        if (bytes > capacity - written) {
            return written != 0 ? static_cast<int64_t>(written) : -kInvalid;
        }
        record.size_ = static_cast<uint16_t>(bytes);
        if (address > UINTPTR_MAX - written ||
            !process.space_.Write(address + written, &record, bytes)) {
            return written != 0 ? static_cast<int64_t>(written) : -kFault;
        }
        handle.offset_ = after;
        written += bytes;
    }
}

/**
 * @brief Gets bytes for a regular executable via filesystem path resolution.
 * @param origin Starting directory for relative paths.
 * @param path NUL-terminated pathname in kernel memory.
 * @param executable Borrowed view of the selected executable file.
 * @return Zero or a negative error.
 */
int FindExecutable(unsigned origin, const char* path, RomFile& executable) noexcept {
    const int inode = Resolve(origin, path);
    if (inode < 0) {
        return inode;
    }
    if (NodeKind(inode) != kRegular) {
        return -kAccess;
    }
    if (static_cast<unsigned>(inode) >= kRomFileBase) {
        const RomFile& file = *GetRomFile(inode - kRomFileBase);
        if (!file.executable_) {
            return -kAccess;
        }
        executable = file;
        return 0;
    }
    const Inode& node = g_nodes[inode];
    if ((node.mode_ & 0111) == 0) {
        return -kAccess;
    }
    executable = {
        node.name_, node.content_, node.content_ + node.size_, Program::EXTERNAL, true, false};
    return 0;
}

/**
 * @brief Borrows readable file bytes independently of the open description's current position.
 * @param process Descriptor owner.
 * @param fd Descriptor number.
 * @param bytes Beginning of the regular file on success.
 * @param size Current file length on success.
 * @return Zero or a negated ABI error.
 */
int GetFileMapping(
    const Process&  process,
    uint64_t        fd,
    const uint8_t*& bytes,
    size_t&         size) noexcept {
    const DescriptorKind kind = GetDescriptor(process, fd);
    if (kind == DescriptorKind::FREE) {
        return -kBadDescriptor;
    }
    if (kind != DescriptorKind::FILE) {
        return -kNoDevice;
    }
    const auto& handle = *static_cast<const FileHandle*>(process.descriptors_[fd].Get());
    if (NodeKind(handle.inode_) != kRegular) {
        return -kNoDevice;
    }
    if ((handle.status_ & kAccessMask) == kWriteOnly) {
        return -kAccess;
    }
    bytes = FileData(handle.inode_, size);
    return 0;
}

/**
 * @brief Opens a kernel pathname in the supplied process context.
 * @param process Owner of the new descriptor.
 * @param path NUL-terminated path.
 * @param flags POSIX open flags.
 * @param mode Mode for a created file.
 * @return Open descriptor or a negative error.
 */
int OpenForProcess(Process& process, const char* path, unsigned flags, unsigned mode) noexcept {
    return Open(process, process.working_directory_, path, flags, mode);
}

/**
 * @brief Maps POSIX calls to path or open file operations after descriptor validation.
 * @param process Calling process.
 * @param call Requested filesystem syscall.
 * @param args Saved syscall argument registers.
 * @return Signed syscall result.
 */
int64_t DispatchFile(Process& process, Syscall call, const uint64_t* args) noexcept {
    switch (call) {
    case Syscall::OPEN:
    case Syscall::MKDIR:
    case Syscall::UNLINK:
    case Syscall::RMDIR:
    case Syscall::STAT:
    case Syscall::OPENAT:
    case Syscall::MKDIRAT:
    case Syscall::UNLINKAT:
    case Syscall::FSTATAT:
    case Syscall::TRUNCATE:
    case Syscall::CHDIR:    return DispatchPath(process, call, args);
    case Syscall::FCHDIR:
        return SetWorkingDirectory(process, DirectoryFromDescriptor(process, args[0]));
    case Syscall::GETCWD: {
        const int result = GetWorkingDirectory(process, args[0], args[1]);
        return result < 0 || process.compat_abi_ ? result : 0;
    }
    case Syscall::RENAMEAT: return DispatchRename(process, args);
    default:                break;
    }

    const DescriptorKind kind = GetDescriptor(process, args[0]);
    if (kind != DescriptorKind::FILE) {
        if (kind != DescriptorKind::FREE &&
            (call == Syscall::LSEEK || call == Syscall::PREAD || call == Syscall::PWRITE)) {
            return -kIllegalSeek;
        }
        if (kind != DescriptorKind::FREE && call == Syscall::FTRUNCATE) {
            return -kInvalid;
        }
        return -kBadDescriptor;
    }
    auto* file = static_cast<FileHandle*>(process.descriptors_[args[0]].Get());
    switch (call) {
    case Syscall::PREAD:  return ReadAt(process, *file, args[1], args[2], args[3]);
    case Syscall::PWRITE: return WriteAt(process, *file, args[1], args[2], args[3]);
    case Syscall::FTRUNCATE:
        return (file->status_ & kAccessMask) == kReadOnly ? -kInvalid
                                                          : SetFileLength(file->inode_, args[1]);
    case Syscall::READ:    return Read(process, *file, args[1], args[2]);
    case Syscall::WRITE:   return Write(process, *file, args[1], args[2]);
    case Syscall::LSEEK:   return Seek(*file, args[1], args[2]);
    case Syscall::FSTAT:   return Stat(process.space_, file->inode_, args[1]);
    case Syscall::READDIR: return ReadDirectory(process.space_, *file, args[1]);
    case Syscall::FSYNC:
        if (g_dirty && !CommitSnapshot(g_nodes)) {
            return -kIo;
        }
        g_dirty = false;
        return 0;
    default: return -kNotImplemented;
    }
}

}  // namespace XOS::MiniOS::Detail
