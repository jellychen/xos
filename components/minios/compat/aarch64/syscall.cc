/**
 * @file syscall.cc
 * @brief compatibility AArch64 syscall translation and ABI-specific memory and metadata operations.
 */

#include "compat/aarch64/syscall.h"

#include "compat/aarch64/call.h"

#include "abi/compat-stat.h"
#include "abi/identity.h"
#include "abi/time.h"
#include "fs/file-system.h"
#include "process/entropy.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * AArch64 compatibility follows the asm-generic syscall table, with its own fcntl flag values.
 */
constexpr unsigned kCompatDirectory = 040000;
constexpr unsigned kCompatLargeFile = 0400000;
constexpr unsigned kCompatNoFollow  = 0100000;
constexpr unsigned kCompatMapFixed  = 0x10;
constexpr unsigned kCompatProtExec  = 4;
constexpr unsigned kCompatReadv     = 65;
constexpr unsigned kCompatWritev    = 66;
constexpr size_t   kHeapPages       = 96;

/**
 * @brief Copies internal metadata into the compatibility arm64 UAPI record.
 * @param space User output address space.
 * @param address Destination struct stat pointer.
 * @param info Kernel metadata.
 * @return Zero or EFAULT.
 */
int WriteCompatStat(AddressSpace& space, uintptr_t address, const FileInfo& info) noexcept {
    CompatStat stat{};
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
 * @param process compatibility process with its own heap.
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
    if (newEnd > oldEnd && (process.space_.AnonymousPages() + (newEnd - oldEnd) / kUserPage >
                                process.limits_.data_.rlim_cur / kUserPage ||
                            !process.space_.Map(
                                oldEnd,
                                (newEnd - oldEnd) / kUserPage,
                                MemoryAccess::READ_WRITE,
                                0,
                                AddressSpace::Mapping::ANONYMOUS))) {
        return current;
    }
    if (newEnd < oldEnd) {
        process.space_.Unmap(newEnd, (oldEnd - newEnd) / kUserPage);
    }
    current = next;
    return current;
}

/**
 * @brief Validates compatibility protection bits against the kernel's W^X policy.
 * @param flags compatibility PROT_* bits.
 * @param access Decoded permission.
 * @return True if the combination is representable.
 */
bool DecodeProtection(uint64_t flags, MemoryAccess& access) noexcept {
    switch (flags) {
    case 0:                           access = MemoryAccess::NONE; return true;
    case kProtRead:                   access = MemoryAccess::READ_ONLY; return true;
    case kProtWrite:
    case kProtRead | kProtWrite:      access = MemoryAccess::READ_WRITE; return true;
    case kCompatProtExec:
    case kProtRead | kCompatProtExec: access = MemoryAccess::EXECUTE; return true;
    default:                          return false;
    }
}

/**
 * @brief Handles anonymous mmap with protection unavailable in the older native ABI.
 * @param process compatibility process.
 * @param args Six compatibility mmap arguments.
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
    if (args[3] == (anonymous | kCompatMapFixed)) {
        /*
         * Musl installs a one-page inaccessible guard at the start of an expanded heap.
         */
        const uintptr_t address = args[0];
        if (access != MemoryAccess::NONE || pages != 1 || address < process.space_.MapEnd() ||
            address >= process.heap_break_ || process.heap_break_ - address < kUserPage) {
            return -kInvalid;
        }

        if (const int error = process.space_.Protect(address, 1, MemoryAccess::NONE)) {
            return error;
        }
        return address;
    }
    using Mapping = AddressSpace::Mapping;
    Mapping mode  = Mapping::ANONYMOUS;
    if (args[3] == (kMapShared | kMapAnonymous)) {
        mode = Mapping::SHARED;
    } else if (args[3] == (anonymous | kMapNoReserve)) {
        mode = Mapping::LAZY_ANONYMOUS;
    } else if (args[3] != anonymous) {
        return -kInvalid;
    } else if (access == MemoryAccess::NONE) {
        /*
         * Guarded stacks reserve an inaccessible extent before enabling the stack.
         * Protect installs copy-on-write for every still-shared writable leaf.
         */
        mode = Mapping::DEFERRED;
    }
    if ((mode == Mapping::ANONYMOUS || mode == Mapping::LAZY_ANONYMOUS) &&
        process.space_.AnonymousPages() + pages > process.limits_.data_.rlim_cur / kUserPage) {
        return -kNoMemory;
    }

    const uintptr_t address = process.space_.FindFree(pages);
    if (address == 0 || !process.space_.Map(address, pages, access, 0, mode, true)) {
        return -kNoMemory;
    }

    return address;
}

/**
 * @brief Changes permissions on a mapped compatibility user range.
 * @param process compatibility process.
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
    return process.space_.Protect(args[0], pages, access);
}

#if MINIOS_MODULE_identity
/**
 * @brief Reports MiniOS and the current user architecture.
 * @param space Calling address space.
 * @param output compatibility utsname record.
 * @return Zero or EFAULT.
 */
int64_t Uname(AddressSpace& space, uintptr_t output) noexcept {
    return space.Write(output, &kSystemIdentity, sizeof(kSystemIdentity)) ? 0 : -kFault;
}
#endif

}  // namespace

/**
 * @brief Converts syscall numbers and the few scalar values that differ from the native ABI.
 * @param process Caller and descriptor namespace.
 * @param number compatibility syscall number.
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
    case 163:
    case 164:
        if (!args[1]) {
            return false;
        }
        args[3] = number == 163 ? args[1] : 0;
        args[2] = number == 164 ? args[1] : 0;
        args[1] = args[0];
        args[0] = 0;
        native  = Syscall::PRLIMIT;
        break;
    case static_cast<uint64_t>(CompatCall::MSYNC): native = Syscall::MSYNC; break;
    case 228:                                      native = Syscall::MLOCK; break;
    case 229:                                      native = Syscall::MUNLOCK; break;
    case 233:                                      native = Syscall::MADVISE; break;
    case 261:                                      native = Syscall::PRLIMIT; break;
    case 436:                                      native = Syscall::CLOSE_RANGE; break;
    case 17:                                       native = Syscall::GETCWD; break;
    case 19:                                       native = Syscall::EVENTFD; break;
    case 20:                                       native = Syscall::EPOLL_CREATE; break;
    case 21:                                       native = Syscall::EPOLL_CTL; break;
    case 22:                                       native = Syscall::EPOLL_PWAIT; break;
    case 85:                                       native = Syscall::TIMERFD_CREATE; break;
    case 86:                                       native = Syscall::TIMERFD_SETTIME; break;
    case 87:                                       native = Syscall::TIMERFD_GETTIME; break;
    case 425:                                      native = Syscall::IO_URING_SETUP; break;
    case 426:                                      native = Syscall::IO_URING_ENTER; break;
    case 427:                                      native = Syscall::IO_URING_REGISTER; break;
    case 441:                                      native = Syscall::EPOLL_PWAIT2; break;
    case 23:                                       native = Syscall::DUP; break;
    case 25:                                       native = Syscall::FCNTL; break;
    case 29:
        /*
         * compatibility ioctl takes an unsigned 32-bit command even when libc passes an int.
         */
        args[1] = static_cast<uint32_t>(args[1]);
        native  = Syscall::TERMINAL;
        break;
    case 34: native = Syscall::MKDIRAT; break;
    case 35: native = Syscall::UNLINKAT; break;
    case 36: native = Syscall::SYMLINKAT; break;
    case 38: native = Syscall::RENAMEAT; break;
    case 39: native = Syscall::UMOUNT; break;
    case 40: native = Syscall::MOUNT; break;
    case 45: native = Syscall::TRUNCATE; break;
    case 46: native = Syscall::FTRUNCATE; break;
    case 49: native = Syscall::CHDIR; break;
    case 50: native = Syscall::FCHDIR; break;
    case 56: {
        native = Syscall::OPENAT;

        /*
         * The native O_NOFOLLOW bit overlaps the compatibility O_LARGEFILE value.
         */
        const uint64_t compatFlags = args[2];
        args[2] &= ~uint64_t{kCompatDirectory | kCompatLargeFile | kCompatNoFollow};
        if ((compatFlags & kCompatDirectory) != 0) {
            args[2] |= kOpenDirectory;
        }
        if ((compatFlags & kCompatNoFollow) != 0) {
            args[2] |= kOpenNoFollow;
        }
        break;
    }
    case 57:            native = Syscall::CLOSE; break;
    case 59:            native = Syscall::PIPE2; break;
    case 76:            native = Syscall::SPLICE; break;
    case 77:            native = Syscall::TEE; break;
    case 62:            native = Syscall::LSEEK; break;
    case 63:            native = Syscall::READ; break;
    case 64:            native = Syscall::WRITE; break;
    case kCompatReadv:  native = Syscall::READV; break;
    case kCompatWritev: native = Syscall::WRITEV; break;
    case 67:            native = Syscall::PREAD; break;
    case 68:            native = Syscall::PWRITE; break;
    case 78:            native = Syscall::READLINKAT; break;
    case 82:
    case 83:            native = Syscall::FSYNC; break;
    case 94:            native = Syscall::EXIT_PROCESS; break;
    case 98:            native = Syscall::FUTEX; break;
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
#if MINIOS_MODULE_mqueue
    case 180: {
        /*
         * The native ABI places the optional attribute address before mode.
         */
        const auto mode = args[2];
        args[2]         = args[3];
        args[3]         = mode;
        native          = Syscall::MQ_OPEN;
        break;
    }
    case 181: native = Syscall::MQ_UNLINK; break;
    case 182:
    case 183: native = number == 182 ? Syscall::MQ_SEND : Syscall::MQ_RECEIVE; break;
    case 184: native = Syscall::MQ_NOTIFY; break;
    case 185: native = Syscall::MQ_ATTR; break;
#endif
    case 140: native = Syscall::SET_PRIORITY; break;
    case 141: native = Syscall::GET_PRIORITY; break;
    case 198: native = Syscall::SOCKET; break;
    case 199: native = Syscall::SOCKETPAIR; break;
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
    case 211: native = Syscall::SENDMSG; break;
    case 212: native = Syscall::RECVMSG; break;
    case 242: native = Syscall::ACCEPT4; break;
    case 215: native = Syscall::MUNMAP; break;
    case 221: native = Syscall::EXECVE; break;
    case 222:
        if (args[3] != kMapPrivate && ((args[3] & 3) != kMapShared || (args[3] & kMapAnonymous))) {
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
 * @brief Handles calls with ABI-specific contracts or records.
 * @param process Current process.
 * @param number compatibility syscall number.
 * @param args Input registers.
 * @return Signed ELF user ABI result.
 */
int64_t DispatchCompatSyscall(Process& process, uint64_t number, const uint64_t* args) noexcept {
    switch (number) {
    case 163:
    case 164: return -kFault;  // Legacy getrlimit/setrlimit require a non-null argument.
    case 24:  {                 // dup3
        if (args[0] == args[1] || (args[2] != 0 && args[2] != kOpenCloseOnExec)) {
            return -kInvalid;
        }

        const int fd = CopyDescriptor(process, args[0], args[1]);
        if (fd >= 0 && args[2] == kOpenCloseOnExec) {
            process.descriptors_[fd].SetFlags(kCloseOnExec);
        }
        return fd;
    }
    case 61: return ReadCompatDirectory(process, args[0], args[1], args[2]);
    case 79:
    case 80: {
        FileInfo  info{};
        const int status = number == 79 ? InspectPath(process, args[0], args[1], args[3], info)
                                        : InspectDescriptor(process, args[0], info);
        return status == 0 ? WriteCompatStat(process.space_, args[number == 79 ? 2 : 1], info)
                           : status;
    }
#if MINIOS_MODULE_identity
    case 160: return Uname(process.space_, args[0]);
#endif
    case 173: return process.ParentId();
    case 174:
    case 175:
    case 176:
    case 177: return 0;  // MiniOS currently has one user and group.
    case 214: return SetBreak(process, args[0]);
    case 222: return MapAnonymous(process, args);
    case 226: return Protect(process, args);
    case 278: {
        /*
         * The trusted VirtIO source supplies the same bytes for the compatibility GRND_RANDOM mode.
         */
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

}  // namespace XOS::MiniOS::Detail
