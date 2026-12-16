/**
 * @file file-system.h
 * @brief Path resolution and per-process filesystem descriptors.
 */

#ifndef MINIOS_FS_FILE_SYSTEM_H
#define MINIOS_FS_FILE_SYSTEM_H

#include "abi/file.h"
#include "arch/arm64/user-context.h"
#include "abi/syscall.h"
#include "fs/rom.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Initializes root and mounts its optional backing volume.
 */
void InitializeFileSystem() noexcept;

/**
 * @brief Publishes a private register-only ELF core without replacing an existing name.
 * @param process Dying process supplying the working directory and limits.
 * @param frame Saved user context of the terminating thread.
 * @param signal Fatal signal identifying the cause.
 * @return True only after the complete note has been written.
 */
[[nodiscard]] bool WriteCore(Process& process, const UserContext& frame, unsigned signal) noexcept;

/**
 * @brief Open or unlink a validated shared memory name in the caller's mount view.
 */
int AccessSharedMemory(
    Process&    process,
    const char* name,
    unsigned    flags,
    unsigned    mode,
    bool        remove) noexcept;

/**
 * @brief Release names when the corresponding mount view is destroyed.
 */
void RemoveSharedMemory(unsigned root) noexcept;

/**
 * @brief Creates and pins a socket inode, or resolves a peer in the caller's mount.
 * @param process Caller providing the working directory and root.
 * @param path Terminated pathname in kernel memory.
 * @param bind True to create a pinned socket node.
 * @return Inode index or negative error.
 */
int LocalSocketNode(const Process& process, const char* path, bool bind) noexcept;

/**
 * @brief Unpins a socket name after the last bound alias disappears.
 * @param inode Socket node retained by the endpoint.
 */
void ReleaseSocketNode(unsigned inode) noexcept;

/**
 * @brief Reserves a private writable root and attaches the shared read-only mounts.
 */
[[nodiscard]] int CreateMountView() noexcept;

/**
 * @brief Drops all private inodes after the final member closes its descriptors.
 */
void ReleaseMountView(unsigned root) noexcept;

/**
 * @brief Scopes CPU 0 pathname traversal to the process currently issuing a syscall.
 */
class MountScope {
public:

    explicit MountScope(unsigned root) noexcept;
    ~MountScope() noexcept;

private:

    /**
     * @brief Mount root restored when this scope ends.
     */
    unsigned previous_;
};

/**
 * @brief Establish the current contents as the baseline for a new vnode subscription.
 */
void ObserveFilePages(unsigned inode) noexcept;

/**
 * @brief Commits pending filesystem changes before fsync or a power transition.
 */
[[nodiscard]] int SyncFileSystem() noexcept;

/**
 * @brief Performs a filesystem syscall, including checked user-buffer access.
 * @param process Current process resource owner.
 * @param call Requested syscall.
 * @param args Saved argument registers.
 * @return Signed syscall result.
 */
[[nodiscard]] int64_t
DispatchFile(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief CPU 0 only. Read one extent into private writable memory without page faults.
 */
[[nodiscard]] bool TryReadResident(const Process& process, uint64_t* args) noexcept;

/**
 * @brief Checks mapping coverage and synchronizes the shared backing store.
 * @param process Calling process and its native or compatibility ABI.
 * @param args Registers containing address, length and flags.
 * @param residentOnly Defer blocking publication to full dispatch when true.
 * @return Zero or a negative ABI error, including EAGAIN for an internal retry.
 */
[[nodiscard]] int
SyncMapping(const Process& process, const uint64_t* args, bool residentOnly = false) noexcept;

/**
 * @brief Reports whether the scheduler needs a writeback deadline even with no runnable peer.
 * @return True while an asynchronous flush is queued on the primary processor.
 */
[[nodiscard]] bool HasMappingWriteback() noexcept;

/**
 * @brief Processes coalesced asynchronous file writes on the scheduler CPU.
 */
void ServiceMappingWriteback() noexcept;

/**
 * @brief Copies a bounded pread from an immutable system file under a worker lease.
 * @param process Caller with stable descriptors and destination mappings.
 * @param args Saved syscall registers. Only x0 changes on success.
 * @return False for mutable files, large transfers or destinations requiring a fault.
 */
[[nodiscard]] bool TryReadRom(const Process& process, uint64_t* args) noexcept;

/**
 * @brief Maps a readable file using the shared inode cache.
 * @param process Caller with a validated file descriptor.
 * @param fd Open file descriptor.
 * @param offset Page-aligned file byte offset.
 * @param pages Reserved virtual page count.
 * @param access Requested read or read-write access.
 * @return User address or negative errno.
 */
[[nodiscard]] int64_t MapSharedFile(
    Process&     process,
    unsigned     fd,
    size_t       offset,
    size_t       pages,
    MemoryAccess access) noexcept;

/**
 * @brief Borrows readable regular-file bytes for a private mapping.
 * @param process Owner of the descriptor.
 * @param fd File descriptor number.
 * @param bytes Borrowed contents. Copy before mutating the file arena or returning to user mode.
 * @param size Readable extent in bytes.
 * @return Zero or a negated ABI error.
 */
[[nodiscard]] int
GetFileMapping(const Process& process, uint64_t fd, const uint8_t*& bytes, size_t& size) noexcept;

/**
 * @brief Opens a regular executable through filesystem path resolution.
 * @param origin Starting directory inode for relative paths.
 * @param path NUL-terminated executable path.
 * @param executable Borrowed view for synchronous ELF loading before file mutations.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int FindExecutable(unsigned origin, const char* path, RomFile& executable) noexcept;

/**
 * @brief Opens a checked kernel pathname for spawn file actions.
 * @param process Owning process.
 * @param path Kernel pathname buffer.
 * @param flags POSIX open flags.
 * @param mode Creation permission bits.
 * @return New descriptor or a negative error.
 */
[[nodiscard]] int
OpenForProcess(Process& process, const char* path, unsigned flags, unsigned mode) noexcept;

/**
 * @brief Gets internal metadata for a user pathname.
 * @param process Caller and path memory owner.
 * @param directory Origin descriptor or AT_FDCWD.
 * @param address User pathname pointer.
 * @param flags Supported AT_* flags.
 * @param output Result metadata.
 * @return Zero or negated ABI error.
 */
[[nodiscard]] int InspectPath(
    Process&       process,
    uint64_t       directory,
    uintptr_t      address,
    unsigned       flags,
    Abi::FileInfo& output) noexcept;

/**
 * @brief Gets internal metadata for an open descriptor.
 * @param process Owner of the descriptor.
 * @param fd Open descriptor number.
 * @param output Result metadata.
 * @return Zero or negated ABI error.
 */
[[nodiscard]] int InspectDescriptor(Process& process, uint64_t fd, Abi::FileInfo& output) noexcept;

/**
 * @brief Reads directory entries in the AArch64 compatibility dirent64 ABI.
 * @param process Descriptor and output owner.
 * @param fd Open directory descriptor.
 * @param address User destination.
 * @param capacity Byte count available at address.
 * @return Bytes written, EOF, or a negative error.
 */
[[nodiscard]] int64_t
ReadCompatDirectory(Process& process, uint64_t fd, uintptr_t address, size_t capacity) noexcept;

/**
 * @brief Stable identity retained by an open file across rename and unlink.
 */
unsigned FileInode(const OpenDescription& file) noexcept;

/**
 * @brief Unread bytes from the current file offset.
 */
size_t FileRemaining(const OpenDescription& file) noexcept;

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
[[nodiscard]] int ReadFileDma(
    Process& process,
    uint64_t fd,
    uint64_t offset,
    unsigned length,
    uint8_t* storage,
    unsigned capacity) noexcept;

struct BlockRead;

/**
 * @brief Resolves a clean file range into a DMA window.
 * @param file Valid regular file description.
 * @param offset First byte.
 * @param length Requested byte count.
 * @param read Exclusive request page to initialize.
 * @return Zero or negative error.
 */
[[nodiscard]] int
PlanFileRead(OpenDescription& file, uint64_t offset, unsigned length, BlockRead& read) noexcept;

/**
 * @brief Revalidates the live inode before disclosing any device bytes.
 * @param file Original open description.
 * @param length Exact requested size.
 * @param read Completed sector window.
 * @return True when the full range still belongs to the file and matches.
 */
[[nodiscard]] bool
CheckFileRead(OpenDescription& file, unsigned length, const BlockRead& read) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
