/**
 * @file syscall.cc
 * @brief Linux AArch64 syscall translation and ABI-specific memory and metadata operations.
 */

#include "compat/aarch64/syscall.h"

#include "abi/linux-stat.h"
#include "abi/time.h"
#include "fs/file-system.h"
#include "process/entropy.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// AArch64 Linux follows the asm-generic syscall table, with its own fcntl flag values.
constexpr unsigned kLinuxDirectory = 040000;
constexpr unsigned kLinuxLargeFile = 0400000;
constexpr unsigned kLinuxNoFollow  = 0100000;
constexpr unsigned kLinuxMapFixed  = 0x10;
constexpr unsigned kLinuxProtExec  = 4;
constexpr unsigned kLinuxReadv     = 65;
constexpr unsigned kLinuxWritev    = 66;
constexpr size_t   kHeapPages      = 96;

/**
 * @brief Copies internal metadata into the Linux arm64 UAPI record.
 * @param space User output address space.
 * @param address Destination struct stat pointer.
 * @param info Kernel metadata.
 * @return Zero or EFAULT.
 */
int WriteLinuxStat(AddressSpace& space, uintptr_t address, const FileInfo& info) noexcept {
    LinuxStat stat{};
    stat.device_     = info.device_;
    stat.inode_      = info.inode_;
    stat.mode_       = info.mode_;
    stat.links_      = info.links_;
    stat.uid_        = info.uid_;
    stat.gid_        = info.gid_;
    stat.raw_        = info.raw_;
    stat.size_       = static_cast<int64_t>(info.size_);
    stat.block_size_ = static_cast<int32_t>(info.block_size_);
    stat.blocks_     = info.blocks_;
    for (unsigned index = 0; index < 6; ++index) {
        stat.timestamps_[index] = info.timestamps_[index];
    }
    return space.Write(address, &stat, sizeof(stat)) ? 0 : -kFault;
}

/**
 * @brief Moves the break within its private virtual range without changing it on failure.
 * @param process Linux process with its own heap.
 * @param next Requested byte address, or zero to query.
 * @return Actual break following the operation.
 */
uintptr_t SetBreak(Process& process, uintptr_t next) noexcept {
    const uintptr_t base    = process.space_.MapEnd();
    uintptr_t&      current = process.heap_break_;
    if (current == 0) {
        current = base;
    }
    if (next < base || next > base + kHeapPages * kUserPage) {
        return current;
    }
    const uintptr_t oldEnd = (current + kUserPage - 1) & ~(kUserPage - 1);
    const uintptr_t newEnd = (next + kUserPage - 1) & ~(kUserPage - 1);
    if (newEnd > oldEnd &&
        !process.space_.Map(oldEnd, (newEnd - oldEnd) / kUserPage, MemoryAccess::READ_WRITE)) {
        return current;
    }
    if (newEnd < oldEnd) {
        process.space_.Unmap(newEnd, (oldEnd - newEnd) / kUserPage);
    }
    current = next;
    return current;
}

/**
 * @brief Validates Linux protection bits against the kernel's W^X policy.
 * @param flags Linux PROT_* bits.
 * @param access Decoded permission.
 * @return True if the combination is representable.
 */
bool DecodeProtection(uint64_t flags, MemoryAccess& access) noexcept {
    switch (flags) {
    case 0:                          access = MemoryAccess::NONE; return true;
    case kProtRead:                  access = MemoryAccess::READ_ONLY; return true;
    case kProtWrite:
    case kProtRead | kProtWrite:     access = MemoryAccess::READ_WRITE; return true;
    case kLinuxProtExec:
    case kProtRead | kLinuxProtExec: access = MemoryAccess::EXECUTE; return true;
    default:                         return false;
    }
}

/**
 * @brief Handles private anonymous mmap with protection unavailable in the older native ABI.
 * @param process Linux process.
 * @param args Six Linux mmap arguments.
 * @return User virtual address or a negative ABI error.
 */
int64_t MapAnonymous(Process& process, const uint64_t* args) noexcept {
    MemoryAccess   access;
    const uint64_t anonymous = kMapPrivate | kMapAnonymous;
    if (args[1] == 0 || args[1] > kExtendedMapEnd - kExtendedMapStart || args[5] != 0 ||
        !DecodeProtection(args[2], access)) {
        return -kInvalid;
    }
    const size_t pages = (args[1] + kUserPage - 1) / kUserPage;
    if (args[3] == (anonymous | kLinuxMapFixed)) {
        // Musl installs a one-page inaccessible guard at the start of an expanded heap.
        const uintptr_t address = args[0];
        if (access != MemoryAccess::NONE || pages != 1 || address < process.space_.MapEnd() ||
            address >= process.heap_break_ || process.heap_break_ - address < kUserPage) {
            return -kInvalid;
        }
        return process.space_.Protect(address, 1, MemoryAccess::NONE) ? address : -kNoMemory;
    }
    if (args[3] != anonymous) {
        return -kInvalid;
    }
    const uintptr_t address = process.space_.FindFree(pages);
    if (address == 0 || !process.space_.Map(address, pages, access)) {
        return -kNoMemory;
    }
    return address;
}

/**
 * @brief Changes permissions on a mapped Linux user range.
 * @param process Linux process.
 * @param args Address, byte length and PROT flags.
 * @return Zero or a negative ABI error.
 */
int64_t Protect(Process& process, const uint64_t* args) noexcept {
    MemoryAccess access;
    if (args[0] % kUserPage != 0 || args[1] > kExtendedMapEnd - kExtendedMapStart ||
        !DecodeProtection(args[2], access)) {
        return -kInvalid;
    }
    if (args[1] == 0) {
        return 0;
    }
    const size_t pages = (args[1] + kUserPage - 1) / kUserPage;
    return process.space_.Protect(args[0], pages, access) ? 0 : -kNoMemory;
}

/**
 * @brief Reports MiniOS and the current user architecture.
 * @param space Calling address space.
 * @param output Linux utsname record.
 * @return Zero or EFAULT.
 */
int64_t Uname(AddressSpace& space, uintptr_t output) noexcept {
    constexpr char identity[6][65] = {"MiniOS", "minios", "0.1", "MiniOS", "aarch64", ""};
    return space.Write(output, identity, sizeof(identity)) ? 0 : -kFault;
}

}  // namespace

/**
 * @brief Converts syscall numbers and the few scalar values that differ from the native ABI.
 * @param process Caller and descriptor namespace.
 * @param number Linux syscall number.
 * @param args Six syscall arguments, normalized in place.
 * @param native Output native call number.
 * @return True for an available shared handler.
 */
bool TranslateCompatSyscall(
    const Process& process,
    uint64_t       number,
    uint64_t (&args)[6],
    Syscall& native) noexcept {
    switch (number) {
    case 17: native = Syscall::GETCWD; break;
    case 23: native = Syscall::DUP; break;
    case 25: native = Syscall::FCNTL; break;
    case 29:
        // Linux ioctl takes an unsigned 32-bit command even when libc passes an int.
        args[1] = static_cast<uint32_t>(args[1]);
        native  = Syscall::TERMINAL;
        break;
    case 34: native = Syscall::MKDIRAT; break;
    case 35: native = Syscall::UNLINKAT; break;
    case 36: native = Syscall::SYMLINKAT; break;
    case 38: native = Syscall::RENAMEAT; break;
    case 45: native = Syscall::TRUNCATE; break;
    case 46: native = Syscall::FTRUNCATE; break;
    case 49: native = Syscall::CHDIR; break;
    case 50: native = Syscall::FCHDIR; break;
    case 56: {
        native = Syscall::OPENAT;
        // The native O_NOFOLLOW bit overlaps the Linux O_LARGEFILE value.
        const uint64_t linuxFlags = args[2];
        args[2] &= ~uint64_t{kLinuxDirectory | kLinuxLargeFile | kLinuxNoFollow};
        if ((linuxFlags & kLinuxDirectory) != 0) {
            args[2] |= kOpenDirectory;
        }
        if ((linuxFlags & kLinuxNoFollow) != 0) {
            args[2] |= kOpenNoFollow;
        }
        break;
    }
    case 57: native = Syscall::CLOSE; break;
    case 59: native = Syscall::PIPE2; break;
    case 62: native = Syscall::LSEEK; break;
    case 63: native = Syscall::READ; break;
    case 64: native = Syscall::WRITE; break;
    case 67: native = Syscall::PREAD; break;
    case 68: native = Syscall::PWRITE; break;
    case 78: native = Syscall::READLINKAT; break;
    case 82:
    case 83: native = Syscall::FSYNC; break;
    case 94: native = Syscall::EXIT_PROCESS; break;
    case 98: native = Syscall::FUTEX; break;
    case 101:
        native  = Syscall::CLOCK_NANOSLEEP;
        args[3] = args[1];
        args[2] = args[0];
        args[1] = 0;
        args[0] = kClockMonotonic;
        break;
    case 113: native = Syscall::CLOCK_GETTIME; break;
    case 114: native = Syscall::CLOCK_GETRES; break;
    case 115: native = Syscall::CLOCK_NANOSLEEP; break;
    case 118: native = Syscall::SCHED_SETPARAM; break;
    case 119: native = Syscall::SCHED_SETSCHEDULER; break;
    case 120: native = Syscall::SCHED_GETSCHEDULER; break;
    case 121: native = Syscall::SCHED_GETPARAM; break;
    case 124: native = Syscall::YIELD; break;
    case 125: native = Syscall::SCHED_GET_PRIORITY_MAX; break;
    case 126: native = Syscall::SCHED_GET_PRIORITY_MIN; break;
    case 127: native = Syscall::SCHED_RR_GET_INTERVAL; break;
    case 198: native = Syscall::SOCKET; break;
    case 200: native = Syscall::BIND; break;
    case 201: native = Syscall::LISTEN; break;
    case 202: native = Syscall::ACCEPT; break;
    case 203: native = Syscall::CONNECT; break;
    case 204: native = Syscall::GETSOCKNAME; break;
    case 205: native = Syscall::GETPEERNAME; break;
    case 206:
        native = GetDescriptor(process, args[0]) == DescriptorKind::STREAM && args[4] == 0
                     ? Syscall::SEND
                     : Syscall::SENDTO;
        break;
    case 207:
        native = GetDescriptor(process, args[0]) == DescriptorKind::STREAM && args[4] == 0
                     ? Syscall::RECV
                     : Syscall::RECVFROM;
        break;
    case 208: native = Syscall::SETSOCKOPT; break;
    case 209: native = Syscall::GETSOCKOPT; break;
    case 210: native = Syscall::SHUTDOWN; break;
    case 215: native = Syscall::MUNMAP; break;
    case 221: native = Syscall::EXECVE; break;
    case 222:
        if (args[3] != kMapPrivate) {
            return false;
        }
        native = Syscall::MMAP;
        break;
    case 260:
        if (args[3] != 0) {
            return false;
        }
        native = Syscall::WAITPID;
        break;
    default: return false;
    }
    return true;
}

/**
 * @brief Handles calls with Linux-specific contracts or records.
 * @param process Current process.
 * @param number Linux syscall number.
 * @param args Input registers.
 * @return Signed ELF user ABI result.
 */
int64_t DispatchCompatSyscall(Process& process, uint64_t number, const uint64_t* args) noexcept {
    switch (number) {
    case 24: {  // dup3
        if (args[0] == args[1] || (args[2] != 0 && args[2] != kOpenCloseOnExec)) {
            return -kInvalid;
        }
        const int fd = CopyDescriptor(process, args[0], args[1]);
        if (fd >= 0 && args[2] == kOpenCloseOnExec) {
            process.descriptors_[fd].SetFlags(kCloseOnExec);
        }
        return fd;
    }
    case 61: return ReadLinuxDirectory(process, args[0], args[1], args[2]);
    case 79:
    case 80: {
        FileInfo  info{};
        const int status = number == 79 ? InspectPath(process, args[0], args[1], args[3], info)
                                        : InspectDescriptor(process, args[0], info);
        return status == 0 ? WriteLinuxStat(process.space_, args[number == 79 ? 2 : 1], info)
                           : status;
    }
    case 160: return Uname(process.space_, args[0]);
    case 173: return process.ParentId();
    case 174:
    case 175:
    case 176:
    case 177: return 0;  // MiniOS currently has one user and group.
    case 214: return SetBreak(process, args[0]);
    case 222: return MapAnonymous(process, args);
    case 226: return Protect(process, args);
    case 278: {
        // The trusted VirtIO source supplies the same bytes for the Linux GRND_RANDOM mode.
        constexpr uint64_t nonblock = 1;
        constexpr uint64_t random   = 2;
        if ((args[2] & ~(nonblock | random)) != 0) {
            return -kInvalid;
        }
        return CopyEntropyToUser(
            process.space_, args[0], args[1], (args[2] & nonblock) == 0, false);
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Detects native Linux readv or writev syscall numbers.
 * @param number AArch64 syscall ID.
 * @return True for a vectored operation.
 */
bool IsCompatVectorIo(uint64_t number) noexcept {
    return number == kLinuxReadv || number == kLinuxWritev;
}

/**
 * @brief Copies a small bounded iovec array, then preserves partial completion semantics.
 * @param process Owner of the descriptor and user buffers.
 * @param number Linux readv or writev selector.
 * @param args Descriptor, vector pointer and vector count.
 * @param transfer Shared scalar descriptor dispatcher.
 * @return Completed bytes or error from the first unsuccessful scalar request.
 */
int64_t CompatVectorIo(
    Thread&         thread,
    uint64_t        number,
    const uint64_t* args,
    int64_t (*transfer)(Thread&, Syscall, const uint64_t*) noexcept) noexcept {
    constexpr unsigned maxVectors = 16;
    uint64_t           vectors[maxVectors][2];
    if (args[2] > maxVectors) {
        return -kInvalid;
    }
    if (!thread.process_->space_.Read(vectors, args[1], args[2] * sizeof(vectors[0]))) {
        return -kFault;
    }

    const Syscall call  = number == kLinuxReadv ? Syscall::READ : Syscall::WRITE;
    int64_t       total = 0;
    for (unsigned index = 0; index < args[2]; ++index) {
        if (vectors[index][1] == 0) {
            continue;
        }
        const uint64_t scalar[] = {args[0], vectors[index][0], vectors[index][1], 0, 0, 0};
        const int64_t  count    = transfer(thread, call, scalar);
        if (count < 0) {
            return total == 0 ? count : total;
        }
        total += count;
        if (static_cast<uint64_t>(count) != scalar[2]) {
            break;
        }
    }
    return total;
}

}  // namespace XOS::MiniOS::Detail
