/**
 * @file file-system.cc
 * @brief Hierarchical file storage, file descriptions and POSIX syscall handlers.
 */

#include "fs/file-system.h"

#include "fs/shared-name.h"

#include "kernel/frame-allocator.h"
#include "abi/directory.h"
#include "abi/compat-dirent.h"
#include "abi/file.h"
#include "abi/memory-sync.h"
#include "fs/media.h"
#include "arch/arm64/boot-system.h"
#include "drivers/virtio-block.h"
#include "fs/disk.h"
#include "fs/node.h"
#include "fs/volume.h"
#include "fs/file-page.h"
#include "arch/arm64/physical-pages.h"
#include "fs/rom.h"
#include "kernel/console.h"
#include "kernel/text.h"
#include "net/ipv4-config.h"
#include "process/process.h"
#include "process/terminal.h"
#include "process/pty.h"
#include "process/kqueue.h"
#include "user/include/sys/event.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Path traversal is bounded independently of the on-disk basename width.
 */
constexpr unsigned kPathBytes     = kLinkBytes;
constexpr unsigned kRomDirectory  = kInodeCount;
constexpr unsigned kEtcDirectory  = kRomDirectory + 1;
constexpr unsigned kResolverInode = kEtcDirectory + 1;
constexpr unsigned kNetworkInode  = kEtcDirectory + 2;
constexpr unsigned kRomFileBase   = kNetworkInode + 1;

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

/*
 * A loaded filesystem is the current in-memory tree. fsync publishes it to the block backend.
 */
alignas(kSectorBytes) constinit FileArena g_file_data{};

constinit Inode                        g_nodes[kInodeCount]{};
constinit unsigned                     g_data_used = 0;
constinit KernelObjectPool<FileHandle> g_files;

/*
 * Count independent opens and shared memory names, excluding dup and fork aliases.
 */
constinit KernelObjectPool<SharedName> g_sharedNames;
constinit SharedName*                  g_sharedHead = nullptr;
constinit unsigned                     g_open_counts[kInodeCount]{};
constinit bool                         g_dirty = false;

/*
 * All mounted file data belongs to one snapshot domain. CPU 0 coalesces
 * asynchronous requests until the next scheduling boundary.
 */
constinit bool g_mappingWriteback = false;

/*
 * Path walks are serialized by the boot CPU. Worker pread uses an already
 * resolved immutable ROM handle and does not inspect this state.
 */
constinit unsigned g_root = 0;

/**
 * @brief Mount point to backing inode map. Zero is unused and 255 is volatile.
 */
constexpr uint8_t  kTemporary = UINT8_MAX;
constinit uint8_t  g_mounts[kInodeCount]{};
constinit uint64_t g_sources = 0;

/**
 * @brief Identifies a file reserved as a mounted volume.
 * @param inode Mutable inode number.
 * @return True while the backing extent is exclusively owned by a mount.
 */
bool IsSource(unsigned inode) noexcept {
    return (g_sources & (uint64_t{1} << inode)) != 0;
}

/**
 * @brief Resolves the volume for lookups and creation below a mutable directory.
 * @param inode Mutable directory or file.
 * @return Owning root index, zero for the primary filesystem.
 */
unsigned Volume(unsigned inode) noexcept {
    return g_mounts[inode] ? inode : g_nodes[inode].reserved_;
}

/**
 * @brief Borrows an inode's current bytes until the next arena resize.
 * @param node Inode owning the bytes.
 * @return Start of the payload, including a valid address for an empty inode.
 */
uint8_t* InodeData(const Inode& node) noexcept {
    return g_file_data + node.data_offset_;
}

constexpr unsigned                   kFrameBuckets = 64;
constinit KernelObjectPool<FilePage> g_pages;
constinit KernelObjectPool<FileView> g_views;
constinit unsigned                   g_viewCounts[kInodeCount]{};
constinit FilePage*                  g_mapped[kInodeCount]{};
constinit FilePage*                  g_byFrame[kFrameBuckets]{};
static_assert(kInodeCount <= 64);
constinit uint64_t g_cachedInodes = 0;

/**
 * @brief Copies changed bytes back into the packed snapshot image, excluding the EOF tail.
 * @param page Cache record holding an inode alive.
 */
void WriteBack(FilePage& page) noexcept {
    auto& node = g_nodes[page.inode_];
    if (page.offset_ >= node.size_) {
        return;
    }

    const size_t left  = node.size_ - page.offset_;
    const auto   count = left < kPageSize ? left : kPageSize;
    auto*        dst   = InodeData(node) + page.offset_;
    const auto*  src   = reinterpret_cast<const uint8_t*>(page.frame_);

    /*
     * Snapshot payloads may begin at odd offsets. On aligned files compare
     * four words at a time and copy only the groups that actually changed.
     */
    size_t first = count;
    size_t end   = 0;
    size_t i     = 0;
    if (!(reinterpret_cast<uintptr_t>(dst) & 7)) {
        const auto* source = static_cast<const uint8_t*>(__builtin_assume_aligned(src, 8));
        auto*       target = static_cast<uint8_t*>(__builtin_assume_aligned(dst, 8));
        for (; i + 32 <= count; i += 32) {
            uint64_t a[4], b[4];
            __builtin_memcpy(a, source + i, sizeof(a));
            __builtin_memcpy(b, target + i, sizeof(b));
            if ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3])) {
                __builtin_memcpy(target + i, a, sizeof(a));
                first = first < i ? first : i;
                end   = i + sizeof(a);
            }
        }
    }
    for (; i < count; ++i) {
        if (src[i] != dst[i]) {
            dst[i] = src[i];
            first  = first < i ? first : i;
            end    = i + 1;
        }
    }
    if (end) {
        MarkSnapshotWrite(g_nodes, page.inode_, page.offset_ + first, end - first);
        g_dirty = true;
        NotifyVnode(page.inode_, NOTE_WRITE);
    }
}

/**
 * @brief Makes shared memory modifications visible to file reads and snapshots.
 * @param inode Mutable inode number.
 */
void FlushViews(unsigned inode) noexcept {
    for (auto* page = g_mapped[inode]; page; page = page->next_) {
        WriteBack(*page);
    }
}

/**
 * @brief Publishes just the changed interval to existing aliases after a file write or resize.
 * @param inode Mutable inode number.
 * @param begin First modified byte.
 * @param end Exclusive upper bound including any truncated tail.
 */
void UpdateViews(unsigned inode, unsigned begin, unsigned end) noexcept {
    auto& node = g_nodes[inode];
    for (auto* page = g_mapped[inode]; page; page = page->next_) {
        const unsigned start = begin > page->offset_ ? begin : page->offset_;
        const unsigned limit = page->offset_ + kPageSize;
        const unsigned stop  = end < limit ? end : limit;
        if (start >= stop) {
            continue;
        }

        auto*          data = reinterpret_cast<uint8_t*>(page->frame_) + (start - page->offset_);
        const unsigned bytes =
            start >= node.size_ ? 0 : (stop > node.size_ ? node.size_ : stop) - start;
        if (bytes) {
            __builtin_memcpy(data, InodeData(node) + start, bytes);
        }
        __builtin_memset(data + bytes, 0, stop - start - bytes);
    }
}

/**
 * @brief Resizes one payload and moves trailing file bytes to keep the arena packed.
 * @param node Owner of the resized payload.
 * @param length New byte length, within the space available to this inode.
 * @details The filesystem is serialized on the device CPU. Borrowed file pointers expire
 * when a resize moves their payload, while open descriptions continue to hold a stable inode.
 */
void ResizeContent(Inode& node, unsigned length) noexcept {
    const unsigned previous = node.size_;
    if (previous == length) {
        return;
    }
    if (node.linked_) {
        InvalidateSnapshotLayout();
    }
    const unsigned begin  = previous == 0 ? g_data_used : node.data_offset_;
    const unsigned oldEnd = begin + previous;
    const unsigned newEnd = begin + length;
    if (length > previous) {
        for (unsigned end = g_data_used; end > oldEnd; --end) {
            g_file_data[newEnd + (end - oldEnd) - 1] = g_file_data[end - 1];
        }
        __builtin_memset(g_file_data + oldEnd, 0, newEnd - oldEnd);
    } else {
        for (unsigned index = oldEnd; index < g_data_used; ++index) {
            g_file_data[newEnd + (index - oldEnd)] = g_file_data[index];
        }
    }
    /*
     * Appending or resizing the last payload cannot displace a sibling.
     */
    if (oldEnd != g_data_used) {
        for (Inode& peer : g_nodes) {
            if (peer.size_ != 0 && peer.data_offset_ >= oldEnd) {
                peer.data_offset_ = newEnd + (peer.data_offset_ - oldEnd);
            }
        }
    }
    g_data_used       = newEnd + (g_data_used - oldEnd);
    node.data_offset_ = length == 0 ? 0 : begin;
    node.size_        = length;
    UpdateViews(
        static_cast<unsigned>(&node - g_nodes),
        previous < length ? previous : length,
        previous < length ? length : previous);
}

/**
 * @brief Resolves the object type in the mutable filesystem or /bin mount.
 * @param inode Node number in the composite namespace.
 * @return Directory or regular-file kind.
 */
uint8_t NodeKind(unsigned inode) noexcept {
    if (inode < kInodeCount) {
        return g_nodes[inode].kind_;
    }

    return inode == kRomDirectory || inode == kEtcDirectory ? kDirectory : kRegular;
}

/**
 * @brief Gets an inode's parent, including virtual mount entries.
 * @param inode Node number in the composite namespace.
 * @return Parent directory inode.
 */
unsigned Parent(unsigned inode) noexcept {
    if (inode < kInodeCount) {
        return g_nodes[inode].parent_;
    }
    if (inode == kRomDirectory || inode == kEtcDirectory) {
        return g_root;
    }

    return inode < kRomFileBase ? kEtcDirectory : kRomDirectory;
}

/**
 * @brief Returns bytes stored in an inode or in an immutable file image.
 * @param inode Regular file inode.
 * @param size Returns the readable byte count.
 * @return Borrowed file bytes.
 */
const uint8_t* FileData(unsigned inode, size_t& size) noexcept {
    if (inode < kInodeCount) {
        FlushViews(inode);
        size = g_nodes[inode].size_;
        return InodeData(g_nodes[inode]);
    }
    if (inode < kRomFileBase) {
        return GetNetworkFile(inode == kResolverInode, size);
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
    return space.ReadString(address, output, sizeof(output), kNameTooLong);
}

/**
 * @brief Resolves one visible directory entry by its name.
 * @param directory Parent inode index.
 * @param name Borrowed basename.
 * @return Inode number or a negative error.
 */
int FindChild(unsigned directory, const char* name) noexcept {
    if (directory == g_root && MatchesText(name, "bin")) {
        return kRomDirectory;
    }
    if (directory == kRomDirectory) {
        const int index = FindRomFile(name);
        return index < 0 ? -kNoEntry : static_cast<int>(kRomFileBase) + index;
    }
    if (directory == kEtcDirectory) {
        if (MatchesText(name, "resolv.conf")) {
            return kResolverInode;
        }

        return MatchesText(name, "network") ? static_cast<int>(kNetworkInode) : -kNoEntry;
    }
    for (unsigned index = 1; index < kInodeCount; ++index) {
        const Inode& node = g_nodes[index];
        if (node.linked_ && node.parent_ == directory && MatchesText(node.name_, name)) {
            return static_cast<int>(index);
        }
    }
    if (directory == g_root && MatchesText(name, "etc")) {
        return kEtcDirectory;
    }

    return -kNoEntry;
}

/**
 * @brief Tests whether a nonempty path requires its final component to be a directory.
 * @param path NUL-terminated path.
 * @return True if the path ends in a slash.
 */
bool HasTrailingSlash(const char* path) noexcept {
    const char* end = path;
    while (*end != '\0') {
        ++end;
    }
    return end != path && end[-1] == '/';
}

/**
 * @brief Follows links during a path walk, with a bounded substitution count.
 * @param origin Starting directory for a relative path.
 * @param path NUL-terminated pathname.
 * @param leaf Receives the basename when splitting a namespace entry or creating a file.
 * @param followFinal True to follow an existing link in the final component.
 * @param missingParent Receives the parent when only the final name is missing, or null.
 * @return Target inode, parent when only splitting the final name, or a negative error.
 */
int Resolve(
    unsigned    origin,
    const char* path,
    char*       leaf          = nullptr,
    bool        followFinal   = true,
    unsigned*   missingParent = nullptr) noexcept {
    if (*path == '\0') {
        return -kNoEntry;
    }

    unsigned directory = origin;
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
    unsigned links = 0;
    char     pending[kPathBytes];
#endif
    for (;;) {
        if (*path == '/') {
            directory = g_root;
            while (*path == '/') {
                ++path;
            }
        }
        if (*path == '\0') {
            return leaf != nullptr && missingParent == nullptr ? -kExists
                                                               : static_cast<int>(directory);
        }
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
        part[length]       = '\0';
        const char* suffix = path;
        while (*path == '/') {
            ++path;
        }
        const bool final = *path == '\0';
        const bool slash = *suffix == '/';
        if (final && leaf != nullptr && missingParent == nullptr) {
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
                if (final && !slash && child == -kNoEntry && missingParent != nullptr) {
                    *missingParent = directory;
                    CopyText(leaf, part);
                }
                return child;
            }
            if (NodeKind(child) == kSymbolicLink && (!final || slash || followFinal)) {
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
                if (++links > 40) {
                    return -kLinkLoop;
                }

                /*
                 * Substitute the link's pathname and its untouched suffix. A relative target
                 * starts in this link's parent, and a leading slash resets the walk to root.
                 */
                const Inode& link = g_nodes[child];
                if (!link.size_) {
                    return -kNoEntry;
                }
                char expanded[kPathBytes];
                for (unsigned index = 0; index < link.size_; ++index) {
                    expanded[index] = static_cast<char>(InodeData(link)[index]);
                }
                unsigned used = link.size_;
                while (*suffix != '\0' && used < sizeof(expanded) - 1) {
                    expanded[used++] = *suffix++;
                }
                if (*suffix != '\0') {
                    return -kNameTooLong;
                }
                expanded[used] = '\0';
                CopyText(pending, expanded);
                path = pending;
                continue;
#else
                /*
                 * A trimmed build can still mount a volume containing links.
                 * Never reinterpret a stored target as ordinary file data.
                 */
                return -kUnsupported;
#endif
            }
            directory = static_cast<unsigned>(child);
        }
        if (final) {
            return slash && NodeKind(directory) != kDirectory ? -kNotDirectory
                                                              : static_cast<int>(directory);
        }
    }
}

/**
 * @brief Locates a namespace entry itself before unlink or rename.
 * @param origin Starting directory.
 * @param path NUL-terminated operand.
 * @return Inode of the entry, or a negative error.
 */
int LookupEntry(unsigned origin, const char* path) noexcept {
    char      name[kNameBytes];
    const int parent = Resolve(origin, path, name);
    if (parent < 0) {
        return parent == -kExists ? -kInvalid : parent;
    }

    const int inode = FindChild(parent, name);
    if (inode >= 0 && HasTrailingSlash(path) && NodeKind(inode) != kDirectory) {
        return -kNotDirectory;
    }

    return inode;
}

/**
 * @brief Inserts an empty inode into an already resolved directory.
 * @param parent Directory in the composite namespace.
 * @param name Basename to insert.
 * @param kind Kind of the new filesystem entry.
 * @param mode Permission bits to record.
 * @return New inode index or a negative error.
 */
int CreateIn(unsigned parent, const char* name, uint8_t kind, unsigned mode) noexcept {
    if (parent >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (FindChild(parent, name) >= 0) {
        return -kExists;
    }

    for (unsigned index = 1; index < SnapshotInodeLimit(); ++index) {
        Inode& node = g_nodes[index];
        if (node.kind_ == 0) {
            node           = {};
            node.kind_     = kind;
            node.reserved_ = Volume(parent);
            node.linked_   = 1;
            node.parent_   = static_cast<uint16_t>(parent);
            node.mode_     = static_cast<uint16_t>(mode & 0777);
            CopyText(node.name_, name);
            NotifyVnode(parent, NOTE_WRITE);
            g_dirty = true;
            return static_cast<int>(index);
        }
    }
    return -kNoSpace;
}

/**
 * @brief Creates an empty entry without dereferencing an existing final symbolic link.
 * @param origin Starting directory.
 * @param path NUL-terminated creation path.
 * @param kind Filesystem object kind.
 * @param mode Mode to record.
 * @return New inode index or a negative error.
 */
int Create(unsigned origin, const char* path, uint8_t kind, unsigned mode) noexcept {
    char      name[kNameBytes];
    const int parent = Resolve(origin, path, name);
    if (parent < 0) {
        return parent;
    }
    if (kind != kDirectory && HasTrailingSlash(path)) {
        return FindChild(parent, name) >= 0 ? -kNotDirectory : -kNoEntry;
    }

    return CreateIn(parent, name, kind, mode);
}

/**
 * @brief Determines whether an inode must be retained for an open descriptor.
 * @param inode Inode index to check.
 * @return True if an open file description holds the inode.
 */
bool IsOpen(unsigned inode) noexcept {
    return inode < kInodeCount && (g_open_counts[inode] || g_mapped[inode] || g_viewCounts[inode]);
}

/**
 * @brief Frees an unlinked inode once its last descriptor is closed.
 * @param inode Node index.
 */
void Reap(unsigned inode) noexcept {
    if (inode < kInodeCount && !g_nodes[inode].linked_ && !IsOpen(inode)) {
        Inode& node = g_nodes[inode];
        ResizeContent(node, 0);
        node = {};
    }
}

/**
 * @brief Retires an inode page only after all mappings and futex pins disappear.
 * @param frame Physical frame whose owner count has fallen to one.
 */
void DropView(uintptr_t frame) noexcept {
    FilePage** link = &g_byFrame[frame / kPageSize % kFrameBuckets];
    while (*link && (*link)->frame_ != frame) {
        link = &(*link)->by_frame_;
    }
    if (!*link) {
        return;
    }
    FilePage& page        = **link;
    *link                 = page.by_frame_;
    const unsigned inode  = page.inode_;
    auto**         member = &g_mapped[inode];
    while (*member != &page) {
        member = &(*member)->next_;
    }
    *member = page.next_;
    if (!g_mapped[inode]) {
        g_cachedInodes &= ~(uint64_t{1} << inode);
        if (!g_cachedInodes) {
            g_exclusiveFrameHook = nullptr;
        }
    }
    WriteBack(page);
    ReleaseKernelFrame(frame);
    g_pages.Destroy(page);
    Reap(inode);
}

/**
 * @brief Read a single extent from its resident page or the packed backing store.
 */
const uint8_t* ReadExtent(unsigned inode, unsigned offset) noexcept {
    auto** head = &g_mapped[inode];
    for (auto** link = head; *link; link = &(*link)->next_) {
        FilePage* page = *link;
        if (offset - page->offset_ >= kPageSize) {
            continue;
        }

        /*
         * The inode chain belongs to CPU 0. Repeated reads should cost one lookup.
         */
        if (link != head) {
            *link       = page->next_;
            page->next_ = *head;
            *head       = page;
        }
        return reinterpret_cast<const uint8_t*>(page->frame_) + (offset - page->offset_);
    }

    return InodeData(g_nodes[inode]) + offset;
}

/**
 * @brief Reuses existing aliases or creates the sole cache reference for one page.
 * @param inode Mutable regular file.
 * @param offset Page-aligned offset strictly below EOF.
 * @return Frame address or zero after allocation rollback.
 */
uintptr_t CachePage(unsigned inode, unsigned offset) noexcept {
    for (auto* page = g_mapped[inode]; page; page = page->next_) {
        if (page->offset_ == offset) {
            return page->frame_;
        }
    }
    auto* page = g_pages.Create();
    if (!page) {
        return 0;
    }

    const auto frame = ClaimKernelFrame();
    if (!frame) {
        g_pages.Destroy(*page);
        return 0;
    }

    const auto& node   = g_nodes[inode];
    const auto  length = node.size_ - offset;
    const auto  bytes  = length < kPageSize ? length : kPageSize;
    __builtin_memcpy(reinterpret_cast<void*>(frame), InodeData(node) + offset, bytes);
    __builtin_memset(reinterpret_cast<void*>(frame + bytes), 0, kPageSize - bytes);
    auto& bucket = g_byFrame[frame / kPageSize % kFrameBuckets];
    *page        = {inode, offset, frame, g_mapped[inode], bucket};
    bucket = g_mapped[inode] = page;
    g_cachedInodes |= uint64_t{1} << inode;
    g_exclusiveFrameHook = DropView;
    return frame;
}

/**
 * @brief Ends the last open reference and reaps the inode when it has been unlinked.
 * @param description File description whose reference count reached zero.
 */
void ReleaseFile(OpenDescription& description) noexcept {
    auto& handle = static_cast<FileHandle&>(description);
    if (handle.inode_ < kInodeCount) {
        --g_open_counts[handle.inode_];
        Reap(handle.inode_);
    }
    g_files.Destroy(handle);
}

/**
 * @brief Resizes a regular inode, discarding truncated bytes and zero-filling new space.
 * @param inode Existing inode.
 * @param length Requested file size.
 * @return Zero or a negated ABI error.
 */
int SetFileLength(Process& process, unsigned inode, int64_t length) noexcept {
    if (length < 0) {
        return -kInvalid;
    }
    if (NodeKind(inode) != kRegular) {
        return -kIsDirectory;
    }
    if (inode >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (IsSource(inode)) {
        return -kBusy;
    }
    if (static_cast<uint64_t>(length) > process.limits_.file_size_.rlim_cur &&
        length > g_nodes[inode].size_) {
        process.file_limit_signal_ = true;
        return -kFileTooLarge;
    }
    if (length > SnapshotFileLimit()) {
        return -kFileTooLarge;
    }

    Inode&         node = g_nodes[inode];
    const unsigned size = static_cast<unsigned>(length);
    if (size > node.size_ + (kStorageBytes - g_data_used)) {
        return -kNoSpace;
    }
    if (size != node.size_) {
        const bool extended = size > node.size_;
        if (!extended && g_viewCounts[inode]) {
            RevokeFilePages(inode, size);
        }
        g_dirty = true;
        ResizeContent(node, size);
        NotifyVnode(inode, NOTE_WRITE | (extended ? NOTE_EXTEND : 0));
    }
    return 0;
}

/**
 * @brief Reserve the descriptor before creating or truncating any inode.
 */
int InstallFile(
    Process&    process,
    int         inode,
    unsigned    flags,
    unsigned    newParent = 0,
    const char* newName   = nullptr,
    unsigned    mode      = 0) noexcept {
    auto* handle = g_files.Create();
    if (!handle) {
        return -kNoMemory;
    }

    handle->kind_    = DescriptorKind::FILE;
    handle->release_ = ReleaseFile;
    handle->inode_   = UINT32_MAX;
    const int fd     = ClaimDescriptor(process, *handle, InheritanceFlags(flags));
    if (fd < 0) {
        g_files.Destroy(*handle);
        return fd;
    }
    if (inode < 0) {
        inode = CreateIn(newParent, newName, kRegular, mode);
        if (inode < 0) {
            process.descriptors_.Reset(fd);
            return inode;
        }
    }
    if (flags & kTruncate) {
        /*
         * The lookup above has already verified a writable regular inode.
         */
        static_cast<void>(SetFileLength(process, inode, 0));
    }
    handle->inode_  = static_cast<unsigned>(inode);
    handle->status_ = flags & (kAccessMask | kMutableStatus | kOpenDirectory);
    if (handle->inode_ < kInodeCount) {
        ++g_open_counts[handle->inode_];
    }
    return fd;
}

/**
 * @brief Release only the name reference. Ordinary mapping and descriptor pins still apply.
 */
void DetachSharedName(SharedName** link) noexcept {
    SharedName& entry = **link;
    *link             = entry.next_;
    --g_open_counts[entry.inode_];
    Reap(entry.inode_);
    g_sharedNames.Destroy(entry);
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
#if defined(MINIOS_MEDIA)
    if (!g_root && MediaPath(path)) {
        MediaFile* file = nullptr;
        if (const int error = OpenMedia(path, flags, file)) {
            return error;
        }
        const int fd = ClaimDescriptor(process, *file, InheritanceFlags(flags));
        if (fd < 0) {
            file->release_(*file);
        }
        return fd;
    }
#endif
    int device;
    if (OpenSerialDevice(process, path, flags, device)) {
        return device;
    }
#if MINIOS_MODULE_pty
    if (OpenPtyDevice(process, path, flags, device)) {
        return device;
    }
#endif

    constexpr unsigned allowed = kOpenNoCtty | kAccessMask | kCreate | kExclusive | kTruncate |
                                 kAppend | kOpenDirectory | kOpenCloseOnExec | kOpenCloseOnFork |
                                 kOpenNonblock | kOpenNoFollow;
    const unsigned     access  = flags & kAccessMask;
    if ((flags & ~allowed) || access == kAccessMask ||
        (access == kReadOnly && (flags & kTruncate)) ||
        ((flags & kCreate) && (flags & kOpenDirectory))) {
        return -kInvalid;
    }

    const bool create    = (flags & kCreate) != 0;
    const bool exclusive = create && (flags & kExclusive) != 0;
    const bool follow    = (flags & kOpenNoFollow) == 0 && !exclusive;
    unsigned   newParent = UINT32_MAX;
    char       newName[kNameBytes];
    int        inode = Resolve(origin, path, newName, follow, &newParent);
    if (inode >= 0) {
        if (exclusive) {
            return -kExists;
        }
        if (static_cast<unsigned>(inode) < kInodeCount && IsSource(inode)) {
            return -kBusy;
        }
        if (NodeKind(inode) == kSocketNode) {
            return -kNoDevice;
        }
        if (NodeKind(inode) == kSymbolicLink) {
            return -kLinkLoop;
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
    } else if (inode != -kNoEntry || !create || newParent == UINT32_MAX) {
        return inode;
    }

    return InstallFile(process, inode, flags, newParent, newName, mode);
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
    const int inode = LookupEntry(origin, path);
    if (inode < 0) {
        return inode;
    }
    if (static_cast<unsigned>(inode) >= kInodeCount) {
        return -kReadOnlyFs;
    }
    if (g_mounts[inode] || IsSource(inode)) {
        return -kBusy;
    }
    Inode& node = g_nodes[inode];
    if ((node.kind_ == kDirectory) != directory) {
        return directory ? -kNotDirectory : -kIsDirectory;
    }

    if (directory) {
        const int status = CheckEmptyDirectory(inode);
        if (status != 0) {
            return status;
        }
    }
    InvalidateSnapshotLayout();
    node.linked_ = 0;
    NotifyVnode(inode, NOTE_DELETE);
    NotifyVnode(node.parent_, NOTE_WRITE);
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
    const int inode = LookupEntry(oldOrigin, oldPath);
    if (inode < 0) {
        return inode;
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

    if (g_mounts[inode] || IsSource(inode)) {
        return -kBusy;
    }
    if (Volume(newParent) != g_nodes[inode].reserved_) {
        return -kCrossDevice;
    }
    Inode&     node      = g_nodes[inode];
    const bool directory = node.kind_ == kDirectory;
    if (directory) {
        /*
         * Root is its own parent. No source directory can become one of its descendants.
         */
        for (unsigned ancestor = newParent; ancestor != g_root; ancestor = Parent(ancestor)) {
            if (ancestor == static_cast<unsigned>(inode)) {
                return -kInvalid;
            }
        }
    } else if (HasTrailingSlash(newPath)) {
        return -kNotDirectory;
    }

    const int destination = FindChild(newParent, newName);
    if (destination == inode) {
        return 0;
    }
    if (destination >= 0) {
        if (static_cast<unsigned>(destination) >= kInodeCount) {
            return -kBusy;
        }
        if (g_mounts[destination] || IsSource(destination)) {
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

        /*
         * An open description of the old destination still owns its original inode.
         */
        InvalidateSnapshotLayout();
        replaced.linked_ = 0;
        NotifyVnode(destination, NOTE_DELETE);
        Reap(destination);
    }

    const unsigned oldParent = node.parent_;
    node.parent_             = static_cast<uint16_t>(newParent);
    CopyText(node.name_, newName);
    NotifyVnode(inode, NOTE_RENAME);
    NotifyVnode(oldParent, NOTE_WRITE);
    if (oldParent != node.parent_) {
        NotifyVnode(node.parent_, NOTE_WRITE);
    }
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
        const bool directory = NodeKind(inode) == kDirectory;
        size_t     size      = 0;
        if (!directory) {
            static_cast<void>(FileData(inode, size));
        }
        const bool executable =
            inode >= kRomFileBase && GetRomFile(inode - kRomFileBase)->executable_;
        const unsigned mode =
            directory ? kModeDirectory | 0555u : kModeRegular | (executable ? 0555u : 0444u);
        return {
            inode + 1,
            size,
            mode,
            directory ? 2u : 1u,
            2,
            0,
            0,
            0,
            kFileBlock,
            static_cast<int64_t>((size + 511) / 512),
            {}};
    }
    const Inode&   node  = g_nodes[inode];
    const unsigned type  = node.kind_ == kSocketNode     ? kModeSocket
                           : node.kind_ == kSymbolicLink ? kModeSymbolicLink
                           : node.kind_ == kDirectory    ? kModeDirectory
                                                         : kModeRegular;
    unsigned       links = node.linked_;
    if (node.kind_ == kDirectory) {
        links = inode == g_root ? 3 + (FindChild(g_root, "etc") == kEtcDirectory) : 2;
        for (unsigned index = 1; index < kInodeCount; ++index) {
            if (g_nodes[index].linked_ && g_nodes[index].kind_ == kDirectory &&
                g_nodes[index].parent_ == inode && index != g_root &&
                (inode != g_root || !MatchesText(g_nodes[index].name_, "bin"))) {
                ++links;
            }
        }
    }
    return {
        inode + 1,
        node.size_,
        node.mode_ | type,
        links,
        Volume(inode) ? Volume(inode) + 2 : 1,
        0,
        0,
        0,
        kFileBlock,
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
        return process.mount_root_;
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

    /*
     * A renamed ancestor changes the displayed path without changing the process's inode.
     */
    for (unsigned inode = process.working_directory_; inode != g_root; inode = Parent(inode)) {
        const char* name = inode == kRomDirectory
                               ? "bin"
                               : (inode == kEtcDirectory ? "etc" : g_nodes[inode].name_);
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

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
/**
 * @brief Creates a symbolic link with a fully copied target and checked directory path.
 * @param process Caller and user-memory owner.
 * @param args Target pointer, destination dirfd and destination path.
 * @return Zero or a negative filesystem error.
 */
int MakeSymbolicLink(Process& process, const uint64_t* args) noexcept {
    char      target[kPathBytes];
    char      path[kPathBytes];
    const int targetStatus = ReadPath(process.space_, args[0], target);
    if (targetStatus < 0) {
        return targetStatus;
    }

    const int pathStatus = ReadPath(process.space_, args[2], path);
    if (pathStatus < 0) {
        return pathStatus;
    }

    const int origin = PathOrigin(process, args[1], path);
    if (origin < 0) {
        return origin;
    }
    unsigned length = 0;
    while (target[length] != '\0') {
        ++length;
    }
    if (length > kStorageBytes - g_data_used) {
        return -kNoSpace;
    }

    const int inode = Create(origin, path, kSymbolicLink, 0777);
    if (inode < 0) {
        return inode;
    }
    Inode& node = g_nodes[inode];
    ResizeContent(node, length);
    uint8_t* data = InodeData(node);
    for (unsigned index = 0; index < length; ++index) {
        data[index] = static_cast<uint8_t>(target[index]);
    }
    return 0;
}

/**
 * @brief Reads a symlink target without adding a terminating NUL.
 * @param space Caller-memory owner.
 * @param origin Starting directory.
 * @param path NUL-terminated pathname.
 * @param address Writable user buffer.
 * @param capacity Byte capacity of the destination.
 * @return Number of bytes copied or a negative error.
 */
int64_t ReadSymbolicLink(
    AddressSpace& space,
    unsigned      origin,
    const char*   path,
    uintptr_t     address,
    size_t        capacity) noexcept {
    if (capacity == 0) {
        return -kInvalid;
    }

    const int inode = Resolve(origin, path, nullptr, false);
    if (inode < 0) {
        return inode;
    }
    if (NodeKind(inode) != kSymbolicLink) {
        return -kInvalid;
    }

    const Inode& link  = g_nodes[inode];
    const size_t count = capacity < link.size_ ? capacity : link.size_;
    return space.Write(address, InodeData(link), count) ? static_cast<int64_t>(count) : -kFault;
}
#endif

/**
 * @brief Handles filesystem syscalls that address an object by one pathname.
 * @param process Calling process.
 * @param call Path operation.
 * @param args Saved operation arguments.
 * @return Signed operation result.
 */
int64_t DispatchPath(Process& process, Syscall call, const uint64_t* args) noexcept {
    const bool     at  = call == Syscall::OPENAT || call == Syscall::MKDIRAT ||
                         call == Syscall::UNLINKAT || call == Syscall::FSTATAT ||
                         call == Syscall::READLINKAT;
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
        const uint64_t flags = call == Syscall::FSTATAT ? args[2] : 0;
        if (flags != 0 && flags != kAtNoFollow) {
            return -kInvalid;
        }

#if defined(MINIOS_MEDIA)
        if (!g_root && MediaPath(path)) {
            MediaEntry entry{};
            if (const int error = LookupMedia(path, entry)) {
                return error;
            }
            const auto info = MediaInfo(entry);
            return process.space_.Write(args[1], &info, sizeof(info)) ? 0 : -kFault;
        }
#endif
        FileInfo device{};
        int      found = InspectSerialDevice(process.session_, path, device);
#if MINIOS_MODULE_pty
        if (!found) {
            found = InspectPtyDevice(process.session_, path, device);
            if (found < 0) {
                return found;
            }
        }
#endif
        if (found) {
            return process.space_.Write(args[1], &device, sizeof(device)) ? 0 : -kFault;
        }
        const int inode = Resolve(origin, path, nullptr, flags == 0);
        return inode < 0 ? inode : Stat(process.space_, inode, args[1]);
    }
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
    case Syscall::READLINKAT:
        return ReadSymbolicLink(process.space_, origin, path, args[1], args[2]);
#endif

    case Syscall::CHDIR:    return SetWorkingDirectory(process, Resolve(origin, path));
    case Syscall::TRUNCATE: {
        const int inode = Resolve(origin, path);
        return inode < 0 ? inode : SetFileLength(process, inode, args[1]);
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Reads a single resident extent without a snapshot walk or a user fault.
 * @return The byte count or a negative value to request the full copy path.
 */
int64_t ReadResident(
    const AddressSpace& space,
    unsigned            inode,
    uintptr_t           output,
    size_t              length,
    size_t              offset) noexcept {
    if (inode >= kInodeCount || (ObservedVnodes() & (uint64_t{1} << inode))) {
        return -1;
    }

    const size_t size = g_nodes[inode].size_;
    if (offset >= size || !length) {
        return 0;
    }

    const size_t available = size - offset;
    const size_t bytes     = available < length ? available : length;
    if (bytes > kPageSize - offset % kPageSize) {
        return -1;
    }

    /*
     * Cache frames remain authoritative until the last mapping is released.
     */
    const auto* source = ReadExtent(inode, static_cast<unsigned>(offset));
    return space.WritePrivatePage(output, source, bytes) ? static_cast<int64_t>(bytes) : -1;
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

    const auto inode  = handle.inode_;
    const auto copied = ReadResident(process.space_, inode, output, length, offset);
    if (copied >= 0) {
        return copied;
    }

    /*
     * Faulting, overlapping or multi-page copies need a stable contiguous source.
     */
    size_t         size;
    const uint8_t* data = FileData(inode, size);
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

    const auto ceiling = process.limits_.file_size_.rlim_cur;
    if (static_cast<uint64_t>(offset) >= ceiling) {
        process.file_limit_signal_ = true;
        return -kFileTooLarge;
    }
    if (length > ceiling - offset) {
        length = ceiling - offset;
    }
    const unsigned limit = SnapshotFileLimit();
    if (offset >= limit) {
        return -kFileTooLarge;
    }
    Inode&         node      = g_nodes[handle.inode_];
    const unsigned begin     = static_cast<unsigned>(offset);
    const unsigned available = node.size_ + (kStorageBytes - g_data_used);
    const unsigned endLimit  = available < limit ? available : limit;
    if (begin >= endLimit) {
        return -kNoSpace;
    }

    const unsigned capacity = endLimit - begin;
    const unsigned count    = capacity < length ? capacity : static_cast<unsigned>(length);
    const unsigned end      = begin + count;
    const bool     extended = end > node.size_;
    if (extended) {
        /*
         * Check the full user span before moving or extending any file data.
         */
        if (!process.space_.Allows(input, count, MemoryAccess::READ_ONLY)) {
            return -kFault;
        }
        ResizeContent(node, end);
    }
    if (!process.space_.Read(InodeData(node) + begin, input, count)) {
        return -kFault;
    }
    MarkSnapshotWrite(g_nodes, handle.inode_, begin, count);
    g_dirty = true;
    UpdateViews(handle.inode_, begin, end);
    NotifyVnode(handle.inode_, NOTE_WRITE | (extended ? NOTE_EXTEND : 0));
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
    /*
     * Directory cookies index bounded slot tables. Permit only a query or a
     * nonnegative restore so the iterator never narrows an unbounded offset.
     */
    if (NodeKind(handle.inode_) == kDirectory) {
        if (origin == 1 && delta == 0) {
            return handle.offset_;
        }
        if (origin != 0 || delta < 0 || delta > UINT32_MAX) {
            return -kInvalid;
        }
        handle.offset_ = delta;
        return delta;
    }
    if (origin > 2 || NodeKind(handle.inode_) != kRegular) {
        return -kInvalid;
    }
    size_t size;
    if (handle.inode_ < kInodeCount) {
        size = g_nodes[handle.inode_].size_;
    } else {
        static_cast<void>(FileData(handle.inode_, size));
    }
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
        } else if (next >= 2 && directory == kEtcDirectory) {
            if (next > 3) {
                return 0;
            }
            index = next == 2 ? kResolverInode : kNetworkInode;
            name  = next == 2 ? "resolv.conf" : "network";
        } else if (next == 2 && directory == g_root) {
            index = kRomDirectory;
            name  = "bin";
        } else if (next == 3 && directory == g_root) {
            /*
             * A previously stored /etc entry takes precedence over the generated directory.
             */
            if (FindChild(g_root, "etc") != kEtcDirectory) {
                continue;
            }
            index = kEtcDirectory;
            name  = "etc";
        } else if (next >= 2) {
            index = static_cast<unsigned>(next - 2 - (directory == g_root ? 2 : 0));
            if (index >= kInodeCount) {
                return 0;
            }

            const Inode& candidate = g_nodes[index];
            if (index == g_root || !candidate.linked_ || candidate.parent_ != directory ||
                (directory == g_root && MatchesText(candidate.name_, "bin"))) {
                continue;
            }
            name = candidate.name_;
        }
        info.inode_        = index + 1;
        const uint8_t kind = NodeKind(index);
        info.type_         = kind == kSocketNode     ? 12
                             : kind == kSymbolicLink ? 10
                             : kind == kDirectory    ? 4
                                                     : 8;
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

/**
 * @brief Writes file-backed trees only after checking their aggregate storage needs.
 * @return Zero or a capacity error with all backing files unchanged.
 */
int SaveVolumes() noexcept {
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_minivol
    return 0;
#endif
    unsigned sizes[kInodeCount]{};
    unsigned total = g_data_used;
    for (unsigned root = 1; root < kInodeCount; ++root) {
        const unsigned file = g_mounts[root];
        if (file && file != kTemporary) {
            sizes[root] = VolumeBytes(root, g_nodes);
            if (sizes[root] > SnapshotFileLimit()) {
                return -kFileTooLarge;
            }
            total = total - g_nodes[file].size_ + sizes[root];
        }
    }
    if (total > kStorageBytes) {
        return -kNoSpace;
    }

    /*
     * Release shrinking extents before growing any others. A resize can move
     * both the input files and the output, so recompute pointers afterwards.
     */
    for (unsigned root = 1; root < kInodeCount; ++root) {
        if (sizes[root] && sizes[root] < g_nodes[g_mounts[root]].size_) {
            ResizeContent(g_nodes[g_mounts[root]], sizes[root]);
        }
    }
    for (unsigned root = 1; root < kInodeCount; ++root) {
        if (sizes[root]) {
            const unsigned file = g_mounts[root];
            ResizeContent(g_nodes[file], sizes[root]);
            EncodeVolume(root, g_nodes, g_file_data, InodeData(g_nodes[file]));
            MarkSnapshotWrite(g_nodes, file, 0, sizes[root]);
        }
    }
    return 0;
}

/**
 * @brief Rejects busy references before committing and detaching a whole tree.
 * @param root Validated mutable mount point.
 * @return Zero or a negative error leaving the mount accessible.
 */
int Unmount(unsigned root) noexcept {
    const unsigned file = g_mounts[root];
    if (!file) {
        return -kInvalid;
    }
    for (unsigned i = 1; i < kInodeCount; ++i) {
        const bool member = g_nodes[i].reserved_ == root;
        if ((i == root || member) &&
            (IsOpen(i) || IsWorkingDirectory(i) || (member && g_mounts[i]))) {
            return -kBusy;
        }
    }
    if (file != kTemporary) {
        if (const int error = SyncFileSystem()) {
            return error;
        }
        g_sources &= ~(uint64_t{1} << file);
    }
    ReleaseMountView(root);
    g_mounts[root] = 0;
    NotifyVnode(root, NOTE_WRITE);
    return 0;
}

/**
 * @brief Mounts a temporary tree or a validated file volume on an empty directory.
 * @param process Caller owning the path strings.
 * @param call Mount or unmount operation.
 * @param args Native mount arguments or target and unmount flags.
 * @return Zero on success or negative errno.
 */
int DispatchMount(Process& process, Syscall call, const uint64_t* args) noexcept {
    if (g_root) {
        return -kPermission;
    }

    const bool attach = call == Syscall::MOUNT;
    if (attach ? (args[3] || args[4]) : args[1]) {
        return -kUnsupported;
    }
    char path[kPathBytes];
    if (int error = ReadPath(process.space_, args[attach ? 1 : 0], path)) {
        return error;
    }

    const int root = Resolve(process.working_directory_, path);
    if (root < 0) {
        return root;
    }
    if (!root || static_cast<unsigned>(root) >= kInodeCount) {
        return -kBusy;
    }
    if (NodeKind(root) != kDirectory) {
        return -kNotDirectory;
    }
    if (!attach) {
        return Unmount(root);
    }
    if (g_mounts[root]) {
        return -kBusy;
    }
    if (const int error = CheckEmptyDirectory(root)) {
        return error;
    }
    if (int error = ReadPath(process.space_, args[2], path)) {
        return error;
    }
    if (MatchesText(path, "tmpfs")) {
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_tmpfs
        return -kNoDevice;
#endif
        g_mounts[root] = kTemporary;
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_minivol
    } else if (MatchesText(path, "minivol")) {
        if (int error = ReadPath(process.space_, args[0], path)) {
            return error;
        }

        const int file = Resolve(process.working_directory_, path);
        if (file < 0) {
            return file;
        }
        if (static_cast<unsigned>(file) >= kInodeCount || NodeKind(file) != kRegular ||
            g_nodes[file].reserved_) {
            return -kInvalid;
        }
        if (IsOpen(file) || IsSource(file)) {
            return -kBusy;
        }
        if (const int error =
                DecodeVolume(root, file, g_nodes, SnapshotInodeLimit(), g_file_data, g_data_used)) {
            return error;
        }
        g_sources |= uint64_t{1} << file;
        g_mounts[root] = file;
        g_dirty |= !g_nodes[file].size_;
#endif
    } else {
        return -kNoDevice;
    }
    NotifyVnode(root, NOTE_WRITE);
    return 0;
}

}  // namespace

int AccessSharedMemory(
    Process&    process,
    const char* name,
    unsigned    flags,
    unsigned    mode,
    bool        remove) noexcept {
    constexpr unsigned allowed = kAccessMask | kCreate | kExclusive | kTruncate | kOpenCloseOnExec;
    const unsigned     access  = flags & kAccessMask;
    if (!remove && ((flags & ~allowed) || (access != kReadWrite && access != kReadOnly) ||
                    (access == kReadOnly && (flags & kTruncate)))) {
        return -kInvalid;
    }

    auto** link = &g_sharedHead;
    while (*link && ((*link)->root_ != process.mount_root_ || !MatchesText((*link)->name_, name))) {
        link = &(*link)->next_;
    }
    if (*link) {
        if (remove) {
            DetachSharedName(link);
            return 0;
        }
        if ((flags & kCreate) && (flags & kExclusive)) {
            return -kExists;
        }

        return InstallFile(process, (*link)->inode_, flags | kOpenCloseOnExec);
    }
    if (remove || !(flags & kCreate)) {
        return -kNoEntry;
    }

    /*
     * Unlinked regular inodes share VFS mappings but never enter directory or disk snapshots.
     */
    for (unsigned inode = 1; inode < SnapshotInodeLimit(); ++inode) {
        auto& node = g_nodes[inode];
        if (node.kind_) {
            continue;
        }

        auto* entry = g_sharedNames.Create();
        if (!entry) {
            return -kNoMemory;
        }
        node         = {};
        node.kind_   = kRegular;
        node.mode_   = static_cast<uint16_t>(mode & 0777);
        const int fd = InstallFile(process, inode, flags | kOpenCloseOnExec);
        if (fd < 0) {
            node = {};
            g_sharedNames.Destroy(*entry);
            return fd;
        }

        entry->root_  = process.mount_root_;
        entry->inode_ = inode;
        entry->next_  = nullptr;
        CopyText(entry->name_, name);
        ++g_open_counts[inode];
        *link = entry;
        return fd;
    }

    return -kNoSpace;
}

void RemoveSharedMemory(unsigned root) noexcept {
    for (auto** link = &g_sharedHead; *link;) {
        if ((*link)->root_ == root) {
            DetachSharedName(link);
        } else {
            link = &(*link)->next_;
        }
    }
}

bool AddFileView(FileView*& head, const FileView& source) noexcept {
    FileView* view = g_views.Create();
    if (!view) {
        return false;
    }
    *view       = source;
    view->next_ = head;
    head        = view;
    ++g_viewCounts[view->inode_];
    return true;
}

void RemoveFileViews(FileView*& head, uintptr_t start, size_t pages) noexcept {
    const uintptr_t end = start + pages * kFileBlock;
    for (FileView** link = &head; *link;) {
        FileView& view = **link;
        if (start < view.start_ + 64 * kFileBlock && end > view.start_) {
            const auto     first = start > view.start_ ? (start - view.start_) / kFileBlock : 0;
            const auto     last  = (end - view.start_) / kFileBlock;
            const uint64_t high  = last < 64 ? UINT64_MAX << last : 0;
            view.mask_ &= high | ((uint64_t{1} << first) - 1);
        }
        if (view.mask_) {
            link = &view.next_;
            continue;
        }

        const unsigned inode = view.inode_;
        *link                = view.next_;
        g_views.Destroy(view);
        --g_viewCounts[inode];
        Reap(inode);
    }
}

/**
 * @brief Acquires a shared cache reference or a private snapshot after regrowth.
 * @param page Aligned virtual address covered by this reservation.
 * @param shared True for a cache alias, false for private storage.
 * @return One owned frame or zero if unavailable or past the file end.
 */
uintptr_t FileView::Load(uintptr_t page, bool shared) const noexcept {
    const unsigned offset = offset_ + static_cast<unsigned>(page - start_);
    const auto&    node   = g_nodes[inode_];
    if (offset >= node.size_) {
        return 0;
    }
    if (shared) {
        const uintptr_t frame = CachePage(inode_, offset);
        if (frame) {
            RetainPhysicalPage(frame);
        }
        return frame;
    }

    const uintptr_t frame = ClaimPhysicalPage();
    if (frame) {
        FlushViews(inode_);
        const size_t remaining = node.size_ - offset;
        const size_t count     = remaining < kFileBlock ? remaining : kFileBlock;
        __builtin_memcpy(reinterpret_cast<void*>(frame), InodeData(node) + offset, count);
        __builtin_memset(reinterpret_cast<void*>(frame + count), 0, kFileBlock - count);
    }
    return frame;
}

bool TryReadResident(const Process& process, uint64_t* args) noexcept {
    if (args[3] > INT64_MAX || GetDescriptor(process, args[0]) != DescriptorKind::FILE) {
        return false;
    }

    const auto& handle = static_cast<const FileHandle&>(*process.descriptors_[args[0]].Get());
    if (handle.inode_ >= kInodeCount || g_nodes[handle.inode_].kind_ != kRegular ||
        (handle.status_ & kAccessMask) == kWriteOnly) {
        return false;
    }

    const auto copied = ReadResident(process.space_, handle.inode_, args[1], args[2], args[3]);
    if (copied < 0) {
        return false;
    }
    args[0] = copied;
    return true;
}

/**
 * @brief Checks mapping coverage and synchronizes the shared backing store.
 * @param process Calling process and its native or compatibility ABI.
 * @param args Registers containing address, length and flags.
 * @param residentOnly Defer blocking publication to full dispatch when true.
 * @return Zero or a negative ABI error, including EAGAIN for an internal retry.
 */
int SyncMapping(const Process& process, const uint64_t* args, bool residentOnly) noexcept {
    uintptr_t flags = args[2];
    if (process.compat_abi_ && !(flags & (kMsAsync | kMsSync))) {
        flags |= kMsAsync;
    }
    if (args[0] % kUserPage || !ValidMemorySync(flags)) {
        return -kInvalid;
    }
    if (!args[1]) {
        return 0;
    }
    if (const int error = process.space_.CheckSync(args[0], args[1], flags & kMsInvalidate)) {
        return error;
    }

    /*
     * Each inode page has one coherent cache frame for all shared views.
     * Store publication never needs to copy a private snapshot into that frame.
     */
    const bool publish = HasSnapshotDisk() || g_sources || ObservedVnodes();
    if (publish && residentOnly) {
        return -kAgain;
    }
    if (flags & kMsAsync) {
        g_mappingWriteback |= publish;
        return 0;
    }
    if (publish) {
        return SyncFileSystem();
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}

/**
 * @brief Reports whether the scheduler needs a writeback deadline even with no runnable peer.
 * @return True while an asynchronous flush is queued on the primary processor.
 */
bool HasMappingWriteback() noexcept {
    return g_mappingWriteback;
}

/**
 * @brief Processes coalesced asynchronous file writes on the scheduler CPU.
 */
void ServiceMappingWriteback() noexcept {
    if (g_mappingWriteback) {
        /*
         * The syscall has already returned. A failed commit leaves the dirty
         * contents available for a later explicit synchronization or retry.
         */
        static_cast<void>(SyncFileSystem());
    }
}

bool TryReadRom(const Process& process, uint64_t* args) noexcept {
    if (args[2] > kUserPage || args[3] > INT64_MAX ||
        GetDescriptor(process, args[0]) != DescriptorKind::FILE) {
        return false;
    }

    const auto& file = static_cast<const FileHandle&>(*process.descriptors_[args[0]].Get());

    /*
     * System files can only be opened read-only. Neither the status flags nor
     * the cursor shared by dup/fork aliases are needed for a positioned read.
     */
    if (file.inode_ < kRomFileBase) {
        return false;
    }

    const RomFile& source = *GetRomFile(file.inode_ - kRomFileBase);
    const size_t   offset = args[3];
    const size_t   size   = source.Size();
    if (offset >= size || !args[2]) {
        args[0] = 0;
        return true;
    }

    const size_t count = args[2] < size - offset ? args[2] : size - offset;
    if (!process.space_.WriteDirect(args[1], source.bytes_ + offset, count)) {
        return false;
    }
    args[0] = count;
    return true;
}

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
#if defined(MINIOS_MEDIA)
    if (DetectMedia()) {
        return;
    }
#endif
    g_data_used = MountSnapshot(g_nodes, g_file_data);
}

/**
 * @brief Creates and pins a socket inode, or resolves a peer in the caller's mount.
 * @param process Caller providing the working directory and root.
 * @param path Terminated pathname in kernel memory.
 * @param bind True to create a pinned socket node.
 * @return Inode index or negative error.
 */
int LocalSocketNode(const Process& process, const char* path, bool bind) noexcept {
    const int origin = PathOrigin(process, kAtCurrentDirectory, path);
    const int inode  = bind ? Create(origin, path, kSocketNode, 0777) : Resolve(origin, path);
    if (inode < 0) {
        return inode == -kExists ? -kAddressInUse : inode;
    }
    if (NodeKind(inode) != kSocketNode) {
        return -kConnectionRefused;
    }
    if (bind) {
        ++g_open_counts[inode];
    }
    return inode;
}

/**
 * @brief Unpins a socket name after the last bound alias disappears.
 * @param inode Socket node retained by the endpoint.
 */
void ReleaseSocketNode(unsigned inode) noexcept {
    --g_open_counts[inode];
    Reap(inode);
}

/**
 * @brief Stores an ELF64 header, one PT_NOTE and a complete AArch64 NT_PRSTATUS.
 * @param process Dying process owning the file size budgets.
 * @param frame User registers captured before teardown.
 * @param signal Fatal signal number.
 * @return True if a new core file was committed to the current mount.
 */
bool WriteCore(Process& process, const UserContext& frame, unsigned signal) noexcept {
    constexpr unsigned kNote        = 64 + 56;
    constexpr unsigned kStatus      = kNote + 12 + 8;
    constexpr unsigned kStatusBytes = 392;
    constexpr unsigned kSize        = kStatus + kStatusBytes;
    if (process.limits_.core_.rlim_cur < kSize || process.limits_.file_size_.rlim_cur < kSize ||
        kSize > SnapshotFileLimit() || kSize > kStorageBytes - g_data_used) {
        return false;
    }

    /*
     * Create exclusively in the process directory. A pre-existing name, including
     * a symbolic link, must never redirect a dump to another file.
     */
    MountScope mount(process.mount_root_);
    const auto directory = process.working_directory_;
    if (directory >= kInodeCount || !g_nodes[directory].linked_ ||
        NodeKind(directory) != kDirectory) {
        return false;
    }

    const int inode = CreateIn(directory, "core", kRegular, 0600);
    if (inode < 0) {
        return false;
    }

    auto& node = g_nodes[inode];
    ResizeContent(node, kSize);
    auto* bytes = InodeData(node);
    __builtin_memset(bytes, 0, kSize);
    const auto put = [bytes](unsigned offset, auto value) {
        __builtin_memcpy(bytes + offset, &value, sizeof(value));
    };

    put(0, uint32_t{0x464c457f});
    put(4, uint32_t{0x010102});
    put(16, uint16_t{4});
    put(18, uint16_t{183});
    put(20, uint32_t{1});
    put(32, uint64_t{64});
    put(52, uint16_t{64});
    put(54, uint16_t{56});
    put(56, uint16_t{1});

    put(64, uint32_t{4});
    put(72, uint64_t{kNote});
    put(96, uint64_t{kSize - kNote});
    put(112, uint64_t{4});
    put(kNote, uint32_t{5});
    put(kNote + 4, uint32_t{kStatusBytes});
    put(kNote + 8, uint32_t{1});
    __builtin_memcpy(bytes + kNote + 12, "CORE", 5);

    put(kStatus, signal);
    put(kStatus + 12, static_cast<uint16_t>(signal));
    put(kStatus + 32, process.LocalId(process.id_));
    static_assert(offsetof(UserContext, tls_) == 34 * sizeof(uint64_t));
    __builtin_memcpy(bytes + kStatus + 112, &frame, offsetof(UserContext, tls_));
    NotifyVnode(inode, NOTE_WRITE | NOTE_EXTEND);
    return true;
}

MountScope::MountScope(unsigned root) noexcept : previous_(g_root) {
    g_root = root;
}

MountScope::~MountScope() noexcept {
    g_root = previous_;
}

int CreateMountView() noexcept {
    for (unsigned i = 1; i < SnapshotInodeLimit(); ++i) {
        if (g_nodes[i].kind_) {
            continue;
        }
        Inode& node    = g_nodes[i];
        node           = {};
        node.kind_     = kDirectory;
        node.mode_     = 0755;
        node.parent_   = i;
        node.reserved_ = i;
        node.linked_   = 1;
        return static_cast<int>(i);
    }

    return -kNoSpace;
}

void ReleaseMountView(unsigned root) noexcept {
    if (root) {
        for (unsigned i = 1; i < kInodeCount; ++i) {
            if (g_nodes[i].reserved_ == root) {
                g_nodes[i].linked_ = 0;
                Reap(i);
            }
        }
    }
}

void ObserveFilePages(unsigned inode) noexcept {
    FlushViews(inode);
}

int SyncFileSystem() noexcept {
    g_mappingWriteback = false;
    /*
     * Memory volumes only need change detection for watched files. A disk
     * snapshot includes every live inode, even for a single descriptor's fsync.
     */
    const bool persistent = HasSnapshotDisk();
    uint64_t mask = (persistent || g_sources) ? g_cachedInodes : g_cachedInodes & ObservedVnodes();
    for (; mask; mask &= mask - 1) {
        FlushViews(static_cast<unsigned>(__builtin_ctzll(mask)));
    }
    if (g_sources && g_dirty) {
        if (const int error = SaveVolumes()) {
            return error;
        }
    }
    if (persistent && g_dirty && !CommitSnapshot(g_nodes, g_file_data)) {
        return -kIo;
    }
    g_dirty = false;
    return 0;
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

#if defined(MINIOS_MEDIA)
    if (!g_root && MediaPath(path)) {
        MediaEntry entry{};
        if (const int error = LookupMedia(path, entry)) {
            return error;
        }
        output = MediaInfo(entry);
        return 0;
    }
#endif
    if (InspectSerialDevice(process.session_, path, output)) {
        return 0;
    }
#if MINIOS_MODULE_pty
    if (const int found = InspectPtyDevice(process.session_, path, output)) {
        return found < 0 ? found : 0;
    }
#endif
    const int inode = Resolve(origin, path, nullptr, (flags & kAtNoFollow) == 0);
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
#if defined(MINIOS_MEDIA)
    case DescriptorKind::MEDIA: {
        output = MediaInfo(static_cast<const MediaFile&>(description).entry_);
        return 0;
    }
#endif
    case DescriptorKind::FILE:
        output = InspectInode(static_cast<const FileHandle&>(description).inode_);
        return 0;
#if MINIOS_MODULE_pty
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:  output = DescribePty(description); return 0;
#endif
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::CONSOLE_OUT:
        static_cast<void>(InspectSerialDevice(process.session_, "/dev/console", output));
        return 0;
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE:   mode = 0010000; break;
    case DescriptorKind::LOCAL_SOCKET:
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:       mode = 0140000; break;
    default:                           return -kBadDescriptor;
    }
    output             = {};
    output.mode_       = mode | 0666u;
    output.links_      = 1;
    output.block_size_ = kFileBlock;
    return 0;
}

/**
 * @brief Writes aligned compatibility getdents64 records into a bounded user buffer.
 * @param process Current descriptor and output owner.
 * @param fd Open directory descriptor.
 * @param address User output buffer.
 * @param capacity Number of writable bytes supplied by the caller.
 * @return Bytes copied, zero at EOF, or a negative ABI error.
 */
int64_t
ReadCompatDirectory(Process& process, uint64_t fd, uintptr_t address, size_t capacity) noexcept {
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

        CompatDirent record{};
        record.inode_     = info.inode_;
        record.next_      = after;
        record.type_      = info.type_;
        size_t nameLength = 0;
        while (info.name_[nameLength] != '\0') {
            record.name_[nameLength] = info.name_[nameLength];
            ++nameLength;
        }
        const size_t bytes = (offsetof(CompatDirent, name_) + nameLength + 1 + 7) & ~size_t{7};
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
    if (static_cast<unsigned>(inode) >= kInodeCount) {
        return -kAccess;
    }

    const Inode& node = g_nodes[inode];
    if ((node.mode_ & 0111) == 0) {
        return -kAccess;
    }

    /*
     * The ELF reader borrows a contiguous image, including any still-mapped writes.
     */
    FlushViews(inode);
    const uint8_t* data = InodeData(node);
    executable          = {node.name_, data, data + node.size_, Program::EXTERNAL, true, false};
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
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
    case Syscall::READLINKAT: return DispatchPath(process, call, args);
    case Syscall::SYMLINKAT:  return MakeSymbolicLink(process, args);
#endif
    case Syscall::FCHDIR:
        return SetWorkingDirectory(process, DirectoryFromDescriptor(process, args[0]));
    case Syscall::GETCWD: {
        const int result = GetWorkingDirectory(process, args[0], args[1]);
        return result < 0 || process.compat_abi_ ? result : 0;
    }
    case Syscall::MOUNT:
    case Syscall::UMOUNT:   return DispatchMount(process, call, args);
    case Syscall::RENAMEAT: return DispatchRename(process, args);
    default:                break;
    }

    if (call == Syscall::FSTAT) {
        FileInfo  info;
        const int status = InspectDescriptor(process, args[0], info);
        if (status != 0) {
            return status;
        }

        return process.space_.Write(args[1], &info, sizeof(info)) ? 0 : -kFault;
    }

    const DescriptorKind kind = GetDescriptor(process, args[0]);
#if defined(MINIOS_MEDIA)
    if (kind == DescriptorKind::MEDIA) {
        auto& file = static_cast<MediaFile&>(*process.descriptors_[args[0]].Get());
        if (call == Syscall::READ || call == Syscall::WRITE || call == Syscall::PREAD ||
            call == Syscall::PWRITE) {
            const auto copy = [&](size_t offset, void* buffer, unsigned bytes, bool input) {
                uintptr_t address;
                if (__builtin_add_overflow(args[1], offset, &address)) {
                    return false;
                }
                return input ? process.space_.Read(buffer, address, bytes)
                             : process.space_.Write(address, buffer, bytes);
            };
            return TransferMedia(file, call, args[2], args[3], copy);
        }
        return ControlMedia(file, call, args[1], args[2]);
    }
#endif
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
        return (file->status_ & kAccessMask) == kReadOnly
                   ? -kInvalid
                   : SetFileLength(process, file->inode_, args[1]);
    case Syscall::READ:    return Read(process, *file, args[1], args[2]);
    case Syscall::WRITE:   return Write(process, *file, args[1], args[2]);
    case Syscall::LSEEK:   return Seek(*file, args[1], args[2]);
    case Syscall::READDIR: return ReadDirectory(process.space_, *file, args[1]);
    case Syscall::FSYNC:   return SyncFileSystem();
    default:               return -kNotImplemented;
    }
}

/**
 * @brief Reserves shared file pages without populating the inode cache.
 */
int64_t MapSharedFile(
    Process&     process,
    unsigned     fd,
    size_t       offset,
    size_t       pages,
    MemoryAccess access) noexcept {
    const auto&    handle   = static_cast<const FileHandle&>(*process.descriptors_[fd].Get());
    const unsigned inode    = handle.inode_;
    const bool     mayWrite = (handle.status_ & kAccessMask) == kReadWrite;
    if (!mayWrite && access == MemoryAccess::READ_WRITE) {
        return -kAccess;
    }
    if (inode >= kInodeCount) {
        return -kNoDevice;
    }

    auto&           space = process.space_;
    const uintptr_t start = space.FindFree(pages);
    if (!start) {
        return -kNoMemory;
    }
    if (!space.ReserveFile(start, pages, inode, offset, access, mayWrite)) {
        return -kNoMemory;
    }

    return start;
}

unsigned FileInode(const OpenDescription& file) noexcept {
    return static_cast<const FileHandle&>(file).inode_;
}

size_t FileRemaining(const OpenDescription& file) noexcept {
    const auto& handle = static_cast<const FileHandle&>(file);
    if (NodeKind(handle.inode_) != kRegular) {
        return 1;
    }
    size_t length = 0;
    if (handle.inode_ < kInodeCount) {
        length = g_nodes[handle.inode_].size_;
    } else {
        FileData(handle.inode_, length);
    }
    const auto offset = static_cast<size_t>(handle.offset_);
    return offset < length ? length - offset : 0;
}

/**
 * @brief Checks file access and reads an exact committed range without a staging copy.
 * @param process Calling process.
 * @param fd Input file descriptor.
 * @param offset Nonnegative file position.
 * @param length Requested payload bytes.
 * @param storage Driver-owned coherent buffer.
 * @param capacity Available DMA bytes.
 * @return Payload displacement or negative error.
 */
int ReadFileDma(
    Process& process,
    uint64_t fd,
    uint64_t offset,
    unsigned length,
    uint8_t* storage,
    unsigned capacity) noexcept {
    if (GetDescriptor(process, fd) != DescriptorKind::FILE) {
        return -kBadDescriptor;
    }

    const auto& file = static_cast<const FileHandle&>(*process.descriptors_[fd].Get());
    if ((file.status_ & kAccessMask) == kWriteOnly) {
        return -kBadDescriptor;
    }

    const unsigned inode = file.inode_;
    if (!HasSnapshotDisk() || inode >= kInodeCount || g_nodes[inode].kind_ != kRegular ||
        !g_nodes[inode].linked_ || g_nodes[inode].reserved_) {
        return -kUnsupported;
    }

    const auto& node = g_nodes[inode];
    if (offset > node.size_ || length > node.size_ - offset) {
        return -kInvalid;
    }
    FlushViews(inode);
    if (g_dirty) {
        return -kBusy;
    }

    const int start = ReadSnapshotWindow(g_nodes, inode, offset, length, storage, capacity);
    if (start < 0) {
        return -kIo;
    }

    /*
     * Storage may change after mount. Never expose stale or unrelated sectors,
     * including when a device returns a short or corrupted payload.
     */
    const auto* expected = InodeData(node) + offset;
    for (unsigned i = 0; i < length; ++i) {
        if (storage[start + i] != expected[i]) {
            return -kIo;
        }
    }
    return start;
}

/**
 * @brief Resolves a clean file range into a DMA window.
 * @param file Valid regular file description.
 * @param offset First byte.
 * @param length Requested byte count.
 * @param read Exclusive request page to initialize.
 * @return Zero or negative error.
 */
int PlanFileRead(
    OpenDescription& file,
    uint64_t         offset,
    unsigned         length,
    BlockRead&       read) noexcept {
    const auto& handle = static_cast<const FileHandle&>(file);
    if ((handle.status_ & kAccessMask) == kWriteOnly) {
        return -kBadDescriptor;
    }

    const unsigned inode = handle.inode_;
    if (!HasSnapshotDisk() || inode >= kInodeCount || g_nodes[inode].kind_ != kRegular ||
        !g_nodes[inode].linked_ || g_nodes[inode].reserved_) {
        return -kUnsupported;
    }

    const auto& node = g_nodes[inode];
    if (!length || offset > node.size_ || length > node.size_ - offset) {
        return -kInvalid;
    }
    FlushViews(inode);
    if (g_dirty) {
        return -kBusy;
    }
    unsigned  first;
    const int start = LocateSnapshotWindow(
        g_nodes, inode, offset, length, first, read.sectors_, sizeof(read.bytes_));
    if (start < 0) {
        return -kInvalid;
    }

    read.start_  = start;
    read.sector_ = first;
    read.offset_ = offset;
    return 0;
}

/**
 * @brief Revalidates the live inode before disclosing any device bytes.
 * @param file Original open description.
 * @param length Exact requested size.
 * @param read Completed sector window.
 * @return True when the full range still belongs to the file and matches.
 */
bool CheckFileRead(OpenDescription& file, unsigned length, const BlockRead& read) noexcept {
    const unsigned inode = static_cast<const FileHandle&>(file).inode_;
    FlushViews(inode);
    const auto& node = g_nodes[inode];
    if (!node.linked_ || read.offset_ > node.size_ || length > node.size_ - read.offset_) {
        return false;
    }

    const auto* data = InodeData(node) + read.offset_;
    for (unsigned i = 0; i < length; ++i) {
        if (read.bytes_[read.start_ + i] != data[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::MiniOS::Detail
