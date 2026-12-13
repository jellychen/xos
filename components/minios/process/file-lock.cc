/**
 * @file file-lock.cc
 * @brief Scheduler-serialized interval locks with allocation before publication.
 */

#include "process/file-lock.h"

#include "fs/file-system.h"
#include "kernel/frame-allocator.h"
#include "user/include/fcntl.h"
#include "user/include/errno.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Nonoverlapping intervals for one owner, indexed by inode.
 */
struct FileLock {
    /**
     * @brief Next range in the same inode hash bucket.
     */
    FileLock* next_;

    /**
     * @brief Borrowed process slot, detached before the last descriptor closes.
     */
    Process* owner_;

    /**
     * @brief Stable inode number retained by the open file.
     */
    unsigned inode_;

    /**
     * @brief First locked file byte.
     */
    uint64_t begin_;

    /**
     * @brief Exclusive byte boundary, UINT64_MAX for an open-ended range.
     */
    uint64_t end_;

    /**
     * @brief Shared read or exclusive write mode.
     */
    short type_;
};

constinit KernelObjectPool<FileLock> g_locks;
constexpr unsigned                   kBuckets = 32;
constinit FileLock*                  g_ranges[kBuckets]{};

/**
 * @brief Detaches a range without invalidating the caller's traversal link.
 * @param link Pointer slot referencing the range being removed.
 */
void RemoveRange(FileLock*& link) noexcept {
    auto* item = link;
    link       = item->next_;
    --item->owner_->file_locks_;
    g_locks.Destroy(*item);
}

}  // namespace

/**
 * @brief Drops process locks when any descriptor for the inode closes.
 * @param owner Process giving up its locks.
 * @param file Borrowed file description about to be detached.
 */
void DropFileLocks(Process& owner, const OpenDescription& file) noexcept {
    const auto inode = FileInode(file);
    auto**     link  = &g_ranges[inode % kBuckets];
    while (*link) {
        if ((*link)->inode_ == inode && (*link)->owner_ == &owner) {
            RemoveRange(*link);
        } else {
            link = &(*link)->next_;
        }
    }
}

/**
 * @brief Queries conflicts or changes a nonblocking advisory lock.
 * @param owner Caller whose limit and user buffers apply.
 * @param file Open description resolved before entering the lock manager.
 * @param address User address of a flock record.
 * @param query True to report the first conflict without changing any locks.
 * @return Zero on success or a negative error with existing locks intact.
 */
int ControlFileLock(Process& owner, OpenDescription& file, uintptr_t address, bool query) noexcept {
    if (file.kind_ != DescriptorKind::FILE) {
        return -EBADF;
    }

    flock request{};
    if (!owner.space_.Read(&request, address, sizeof(request))) {
        return -EFAULT;
    }
    const short type = request.l_type;
    if (request.l_whence || request.l_start < 0 || request.l_len < 0 || type < F_RDLCK ||
        type > F_UNLCK || (query && type == F_UNLCK)) {
        return -EINVAL;
    }

    const auto access = file.status_ & Abi::kAccessMask;
    if (!query && ((type == F_WRLCK && access == Abi::kReadOnly) ||
                   (type == F_RDLCK && access == Abi::kWriteOnly))) {
        return -EBADF;
    }

    const auto inode = FileInode(file);
    auto*&     head  = g_ranges[inode % kBuckets];
    uint64_t   begin = request.l_start;
    uint64_t   end   = request.l_len ? begin + request.l_len : UINT64_MAX;
    if (request.l_len && end - 1 > INT64_MAX) {
        return -EOVERFLOW;
    }

    /*
     * Existing intervals of the same mode are already coalesced. Adjacent ranges
     * may extend either endpoint without crossing a conflicting external lock.
     */
    const FileLock* conflict = nullptr;
    for (auto* item = head; item; item = item->next_) {
        if (item->inode_ != inode || item->end_ < begin || item->begin_ > end) {
            continue;
        }
        if (item->owner_ == &owner) {
            if (!query && item->type_ == type) {
                begin = item->begin_ < begin ? item->begin_ : begin;
                end   = item->end_ > end ? item->end_ : end;
            }
        } else if (
            item->begin_ < end && item->end_ > begin &&
            (type == F_WRLCK || item->type_ == F_WRLCK) &&
            (!conflict || item->begin_ < conflict->begin_)) {
            conflict = item;
        }
    }

    if (query) {
        request.l_type = conflict ? conflict->type_ : F_UNLCK;
        if (conflict) {
            request.l_start = conflict->begin_;
            request.l_len   = conflict->end_ == UINT64_MAX ? 0 : conflict->end_ - conflict->begin_;
            request.l_pid   = owner.LocalId(conflict->owner_->id_);
        }
        return owner.space_.Write(address, &request, sizeof(request)) ? 0 : -EFAULT;
    }
    if (conflict && type != F_UNLCK) {
        return -EAGAIN;
    }

    /*
     * Only one old interval can span both boundaries. Reserve its right half
     * and the replacement before changing any links, even under memory pressure.
     */
    unsigned remaining = owner.file_locks_;
    bool     split     = false;
    for (auto* item = head; item; item = item->next_) {
        if (item->inode_ != inode || item->owner_ != &owner) {
            continue;
        }
        if (item->begin_ >= begin && item->end_ <= end) {
            --remaining;
        } else if (item->begin_ < begin && item->end_ > end) {
            split = true;
        }
    }

    const unsigned required = remaining + split + (type != F_UNLCK);
    if (required > owner.file_locks_ && required > owner.limits_.locks_.rlim_cur) {
        return -ENOLCK;
    }
    auto* replacement = type == F_UNLCK ? nullptr : g_locks.Create();
    if (type != F_UNLCK && !replacement) {
        return -ENOLCK;
    }
    auto* right = split ? g_locks.Create() : nullptr;
    if (split && !right) {
        if (replacement) {
            g_locks.Destroy(*replacement);
        }
        return -ENOLCK;
    }

    auto** link = &head;
    while (auto* item = *link) {
        if (item->owner_ == &owner && item->inode_ == inode && item->end_ > begin &&
            item->begin_ < end) {
            if (item->begin_ < begin) {
                if (item->end_ > end) {
                    *right        = *item;
                    right->begin_ = end;
                    item->next_   = right;
                    ++owner.file_locks_;
                }
                item->end_ = begin;
            } else if (item->end_ > end) {
                item->begin_ = end;
            } else {
                RemoveRange(*link);
                continue;
            }
        }
        link = &item->next_;
    }

    if (replacement) {
        *replacement = {head, &owner, inode, begin, end, type};
        head         = replacement;
        ++owner.file_locks_;
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
