/**
 * @file descriptor.cc
 * @brief POSIX descriptor sharing, duplication and inheritance.
 */

#include "process/descriptor.h"

#include "process/epoll.h"
#include "process/kqueue.h"
#include "process/event-fd.h"

#include "kernel/statistics.h"
#include "abi/file.h"
#include "abi/syscall.h"
#include "process/io-wait.h"
#include "process/io-ring.h"
#include "process/message-queue.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/file-lock.h"
#include "process/task.h"
#include "user/include/sys/resource.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The console resources live for the boot session, regardless of their reference counts.
 */
constinit OpenDescription g_input{DescriptorKind::CONSOLE_IN, 0, nullptr, Abi::kReadOnly};
constinit OpenDescription g_output{DescriptorKind::CONSOLE_OUT, 0, nullptr, Abi::kWriteOnly};

/**
 * @brief Releases a slot and wakes direct pipe callers using that specific descriptor.
 * @param process Owner of the descriptor slot.
 * @param fd Slot index within the descriptor table.
 * @param replacement Optional description that must replace the old slot atomically.
 * @return True if a generic resource lost its last descriptor.
 */
bool ReleaseDescriptor(
    Process&         process,
    unsigned         fd,
    OpenDescription* replacement = nullptr) noexcept {
    Descriptor&      slot        = process.descriptors_[fd];
    OpenDescription* description = slot.Get();
    WaitQueue*       pipe        = description == nullptr ? nullptr : PipeWaitQueue(*description);
    if (description) {
        if (auto* queue = LocalWaitQueue(*description)) {
            WakeIoWaiters(*queue, &process, fd);
        }
    }
#if MINIOS_MODULE_file_locks
    if (process.file_locks_ && description && description->kind_ == DescriptorKind::FILE) {
        DropFileLocks(process, *description);
    }
#endif
#if MINIOS_MODULE_mqueue
    if (description && description->kind_ == DescriptorKind::MESSAGE_QUEUE) {
        CloseMessageDescriptor(process, fd, *description);
    }
#endif
#if MINIOS_MODULE_kqueue
    if (description && description->notes_) {
        ForgetKqueueSource(*description, &process, fd);
    }
#endif
#if MINIOS_MODULE_io_uring
    if (description && description->kind_ == DescriptorKind::RING) {
        WakeIoWaiters(RingWaitQueue(*description), &process, fd);
    }
#endif
#if MINIOS_MODULE_kqueue
    if (description && description->kind_ == DescriptorKind::KQUEUE) {
        WakeIoWaiters(KqueueWaitQueue(*description), &process, fd);
    }
#endif
#if MINIOS_MODULE_epoll
    if (description && description->kind_ == DescriptorKind::EPOLL) {
        WakeIoWaiters(EpollWaitQueue(*description), &process, fd);
    }
#endif
    if (pipe) {
        WakeIoWaiters(*pipe, &process, fd);
    } else if (description) {
        if (auto* queue = CounterWaitQueue(*description)) {
            WakeIoWaiters(*queue, &process, fd);
        }
    }
    const bool generic = pipe == nullptr;
    return process.descriptors_.Reset(fd, replacement) && generic;
}

}  // namespace

/**
 * @brief Checks that the descriptor number names a populated slot.
 * @param process Calling process.
 * @param fd User descriptor number.
 * @return Borrowed slot or null.
 */
Descriptor* ResolveDescriptor(Process& process, uint64_t fd) noexcept {
    if (!process.descriptors_.Contains(fd)) {
        return nullptr;
    }

    return &process.descriptors_[fd];
}

/**
 * @brief Returns the dispatch kind of an occupied descriptor.
 * @param process Calling process.
 * @param fd User descriptor number.
 * @return Kind, or FREE when no resource is assigned.
 */
DescriptorKind GetDescriptor(const Process& process, uint64_t fd) noexcept {
    const OpenDescription* description =
        process.descriptors_.Contains(fd) ? process.descriptors_[fd].Get() : nullptr;
    return description == nullptr ? DescriptorKind::FREE : description->kind_;
}

/**
 * @brief Retains an open description at the first free descriptor number.
 * @param process Descriptor owner.
 * @param description Resource to retain.
 * @param flags Per-slot flags.
 * @param minimum Lowest allowed descriptor number.
 * @return New descriptor or a negative error.
 */
int ClaimDescriptor(
    Process&         process,
    OpenDescription& description,
    unsigned         flags,
    unsigned         minimum) noexcept {
    const unsigned index = process.descriptors_.Find(minimum, false);
    if (index >= process.limits_.descriptors_.rlim_cur) {
        ++g_descriptorUsage.failures_;
        return -Abi::kFileLimit;
    }

    return process.descriptors_.Install(index, description, flags) ? static_cast<int>(index)
                                                                   : -Abi::kNoMemory;
}

/**
 * @brief Clears the chosen descriptor and notifies blocked readers or writers.
 * @param process Descriptor owner.
 * @param fd Candidate user descriptor number.
 * @return Zero on close, or EBADF for an invalid descriptor.
 */
int CloseDescriptor(Process& process, uint64_t fd) noexcept {
    if (ResolveDescriptor(process, fd) == nullptr) {
        return -Abi::kBadDescriptor;
    }
    if (ReleaseDescriptor(process, fd)) {
        WakeIo();
    } else {
        WakeIo(&process);
    }
    return 0;
}

/**
 * @brief Atomically replaces target with an alias of source.
 * @param process Descriptor owner.
 * @param source Existing descriptor.
 * @param target Destination slot.
 * @return Target or a negative error.
 */
int CopyDescriptor(Process& process, uint64_t source, uint64_t target) noexcept {
    Descriptor* existing = ResolveDescriptor(process, source);
    if (existing == nullptr ||
        (target != source && target >= process.limits_.descriptors_.rlim_cur)) {
        return -Abi::kBadDescriptor;
    }
    if (source != target) {
        OpenDescription& description = *existing->Get();
        bool             last        = false;
        if (process.descriptors_.Contains(target)) {
            last = ReleaseDescriptor(process, target, &description);
        } else if (!process.descriptors_.Install(target, description, 0)) {
            return -Abi::kNoMemory;
        }
        if (last) {
            WakeIo();
        } else {
            WakeIo(&process);
        }
    }
    return static_cast<int>(target);
}

/**
 * @brief Shares the parent's open descriptions, or installs the initial console descriptors.
 * @param process New process with no open descriptors.
 * @param parent Parent process, or null on kernel launch.
 */
bool InitializeDescriptors(Process& process, const Process* parent, bool isolate) noexcept {
    if (parent == nullptr) {
        if (g_input.references_ == 0) {
            g_input.status_ = Abi::kReadOnly;
        }
        if (g_output.references_ == 0) {
            g_output.status_ = Abi::kWriteOnly;
        }
        return process.descriptors_.Install(0, g_input, 0) &&
               process.descriptors_.Install(1, g_output, 0) &&
               process.descriptors_.Install(2, g_output, 0);
    }
    const auto& original = parent->descriptors_;
    for (unsigned fd = original.Find(0, true); fd < kDescriptorCount;
         fd          = original.Find(fd + 1, true)) {
        const Descriptor& slot = original[fd];
        if (slot.Flags() & Abi::kCloseOnFork) {
            continue;
        }
        if (isolate) {
            /*
             * Explicit pipe channels and the console survive container creation.
             * Never inherit a directory, file or queue that can reach the host root.
             */
            const auto kind = slot.Get()->kind_;
            if (kind != DescriptorKind::PIPE_READ && kind != DescriptorKind::PIPE_WRITE &&
                kind != DescriptorKind::CONSOLE_IN && kind != DescriptorKind::CONSOLE_OUT) {
                continue;
            }
        }
        if (!process.descriptors_.Install(fd, *slot.Get(), slot.Flags())) {
            CloseDescriptors(process);
            return false;
        }
    }
    return true;
}

/**
 * @brief Closes inherited slots or all slots on process exit.
 * @param process Descriptor owner.
 * @param onlyExec True to preserve descriptors without FD_CLOEXEC.
 */
void CloseDescriptors(Process& process, bool onlyExec) noexcept {
    bool  closed = false;
    bool  last   = false;
    auto& table  = process.descriptors_;
    for (unsigned fd = table.Find(0, true); fd < kDescriptorCount; fd = table.Find(fd + 1, true)) {
        Descriptor& slot = process.descriptors_[fd];
        if (slot.Get() != nullptr && (!onlyExec || (slot.Flags() & Abi::kCloseOnExec) != 0)) {
            closed = true;
            last |= ReleaseDescriptor(process, fd);
        }
    }
    if (last) {
        WakeIo();
    } else if (closed) {
        WakeIo(&process);
    }
}

/**
 * @brief Visits allocated slots only and batches the generic wakeup after closing them.
 * @param process Descriptor table owner.
 * @param first First included number.
 * @param last Last included number, possibly UINT_MAX.
 * @param flags Zero to close or CLOSE_RANGE_CLOEXEC to mark.
 * @return Zero or a negative errno.
 */
int CloseRange(Process& process, unsigned first, unsigned last, unsigned flags) noexcept {
    constexpr unsigned kMark = 4;
    if (first > last || (flags & ~kMark)) {
        return -Abi::kInvalid;
    }
    bool  closed = false;
    bool  global = false;
    auto& table  = process.descriptors_;
    for (unsigned fd = table.Find(first, true); fd < kDescriptorCount && fd <= last;
         fd          = table.Find(fd + 1, true)) {
        if (flags & kMark) {
            table[fd].SetFlags(table[fd].Flags() | Abi::kCloseOnExec);
        } else {
            global |= ReleaseDescriptor(process, fd);
            closed = true;
        }
    }
    if (closed) {
        WakeIo(global ? nullptr : &process);
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
