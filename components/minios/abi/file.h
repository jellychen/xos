/**
 * @file file.h
 * @brief Shared flags and fixed-width filesystem syscall results.
 */

#ifndef MINIOS_ABI_FILE_H
#define MINIOS_ABI_FILE_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/*
 * The foreground ABI uses the initial soft limit throughout its lifetime.
 * The sparse descriptor namespace also supports larger configurable limits.
 */
constexpr unsigned kInitialDescriptorLimit = 1024;
constexpr unsigned kDescriptorCapacity     = 1u << 20;
constexpr unsigned kCloseOnFork            = 2;
constexpr unsigned kOpenCloseOnFork        = 0x1000000;
constexpr unsigned kFcntlDuplicateClofork  = 1039;
constexpr unsigned kCloseOnExec            = 1;
constexpr unsigned kFcntlSetPipeSize       = 1031;
constexpr unsigned kFcntlGetPipeSize       = 1032;
constexpr unsigned kFcntlDuplicate         = 0;
constexpr unsigned kFcntlGetLock           = 5;
constexpr unsigned kFcntlSetLock           = 6;
constexpr unsigned kFcntlGetFd             = 1;
constexpr unsigned kFcntlGetFl             = 3;
constexpr unsigned kFcntlSetFl             = 4;
constexpr unsigned kFcntlSetFd             = 2;
constexpr unsigned kFcntlDuplicateCloexec  = 1030;
constexpr unsigned kOpenNoCtty             = 0x100;
constexpr unsigned kOpenCloseOnExec        = 0x80000;
constexpr unsigned kOpenNonblock           = 0x800;

/**
 * @brief Converts creation flags to independent descriptor inheritance flags.
 * @param flags Flags provided to open.
 * @return Initial descriptor flags, excluding shared file status.
 */
[[nodiscard]] constexpr unsigned InheritanceFlags(unsigned flags) noexcept {
    return (flags & kOpenCloseOnExec ? kCloseOnExec : 0) |
           (flags & kOpenCloseOnFork ? kCloseOnFork : 0);
}

/**
 * @brief Selects inheritance for a new fcntl duplicate independently of the source.
 * @param command Validated duplication command.
 * @return Initial flags of the duplicate.
 */
[[nodiscard]] constexpr unsigned DuplicateFlags(unsigned command) noexcept {
    return command == kFcntlDuplicateCloexec   ? kCloseOnExec
           : command == kFcntlDuplicateClofork ? kCloseOnFork
                                               : 0;
}

/*
 * File access and creation flags in the AArch64 MiniOS runtime.
 */
constexpr unsigned kReadOnly         = 0;
constexpr unsigned kWriteOnly        = 1;
constexpr unsigned kReadWrite        = 2;
constexpr unsigned kAccessMask       = 3;
constexpr unsigned kCreate           = 0x40;
constexpr unsigned kExclusive        = 0x80;
constexpr unsigned kTruncate         = 0x200;
constexpr unsigned kAppend           = 0x400;
constexpr unsigned kMutableStatus    = kAppend | kOpenNonblock;
constexpr unsigned kOpenDirectory    = 0x10000;
constexpr unsigned kOpenNoFollow     = 0x20000;
constexpr unsigned kModeDirectory    = 0040000;
constexpr unsigned kModeSocket       = 0140000;
constexpr unsigned kModeRegular      = 0100000;
constexpr unsigned kModeSymbolicLink = 0120000;

/*
 * Directory-relative syscall flags in the public ABI.
 */
constexpr int      kAtCurrentDirectory = -100;
constexpr unsigned kAtNoFollow         = 0x100;
constexpr unsigned kAtRemoveDirectory  = 0x200;

/**
 * @brief Fixed-width metadata copied by stat and fstat.
 */
struct FileInfo {
    /**
     * @brief Filesystem-local inode number.
     */
    uint64_t inode_;

    /**
     * @brief Byte length of regular file content.
     */
    uint64_t size_;

    /**
     * @brief Inode type and permission bits.
     */
    uint32_t mode_;

    /**
     * @brief Number of visible directory links.
     */
    uint32_t links_;

    /**
     * @brief Filesystem identifier.
     */
    uint64_t device_;

    /**
     * @brief Device identifier for special files.
     */
    uint64_t raw_;

    /**
     * @brief File owner.
     */
    uint32_t uid_;

    /**
     * @brief File group.
     */
    uint32_t gid_;

    /**
     * @brief Preferred I/O block size.
     */
    int64_t block_size_;

    /**
     * @brief Allocated units of 512 bytes.
     */
    int64_t blocks_;

    /**
     * @brief Access, modification and status change times as seconds and nanoseconds pairs.
     */
    int64_t timestamps_[6];
};

}  // namespace XOS::MiniOS::Abi

#endif
