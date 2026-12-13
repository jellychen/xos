/**
 * @file user-query.cc
 * @brief Handles queries on stable process state without a scheduling round trip.
 */

#include "arch/arm64/user-query.h"

#include "abi/file.h"
#include "abi/scheduler.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/smp.h"
#include "compat/aarch64/call.h"
#include "process/task.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/**
 * @brief Copies a POSIX clock value or resolution through the stable user mappings.
 * @param space Caller's retained address space.
 * @param clock Requested clock ID.
 * @param output Writable result buffer, optionally null when querying resolution.
 * @param resolution True when reading the clock granularity.
 * @param result Register to update after handling the query.
 * @return True if the fast path completed the syscall, or false for CPU 0 to handle the write.
 */
bool ReadUserClock(
    const AddressSpace& space,
    int                 clock,
    uintptr_t           output,
    bool                resolution,
    uint64_t&           result) noexcept {
    TimeValue value;
    if (!ReadClock(clock, resolution, value)) {
        result = -kInvalid;
        return true;
    }
    if ((resolution && output == 0) || space.WriteDirect(output, &value, sizeof(value))) {
        result = 0;
        return true;
    }

    /*
     * A missing file page must be resolved by the scheduler after recalling siblings.
     */
    if (space.NeedsPager()) {
        return false;
    }
    if (!space.Allows(output, sizeof(value), MemoryAccess::READ_WRITE)) {
        result = -kFault;
        return true;
    }

    return false;
}

}  // namespace

bool TryWorkerMapping(Thread& thread, UserContext& frame) noexcept {
    auto* args = frame.registers_;
    if (!thread.exclusive_space_ || args[1] == 0 || args[1] > kUserPage) {
        return false;
    }
    Process&      process = *thread.process_;
    AddressSpace& space   = process.space_;
    const bool    compat  = process.compat_abi_;
    if (compat ? args[8] == static_cast<uint64_t>(CompatCall::MUNMAP)
               : args[8] == static_cast<uint64_t>(Syscall::MUNMAP)) {
        if (!space.TryUnmapPrivatePage(args[0], thread.lease_page_)) {
            return false;
        }
        if (args[0] == thread.lease_page_) {
            thread.lease_page_ = 0;
        }
        args[0] = 0;
        return true;
    }

    const bool map = compat ? args[8] == static_cast<uint64_t>(CompatCall::MMAP)
                            : args[8] == static_cast<uint64_t>(Syscall::MMAP);
    if (!map || args[0] || args[2] != (kProtRead | kProtWrite) ||
        args[3] != (kMapAnonymous | kMapPrivate) || (!compat && args[4] != UINT64_MAX) || args[5]) {
        return false;
    }
    if (space.AnonymousPages() >= process.limits_.data_.rlim_cur / kUserPage) {
        return false;
    }

    const uintptr_t address = space.FindFree(1);
    if (address &&
        space.Map(address, 1, MemoryAccess::READ_WRITE, 0, AddressSpace::Mapping::ANONYMOUS)) {
        thread.lease_page_ = address;
        args[0]            = address;
    } else {
        /*
         * A failed local allocation may still succeed after CPU 0 reclaims cold pages.
         */
        return false;
    }

    return true;
}

/**
 * @brief Reads thread-local state and process fields protected by the worker lease.
 * @param thread Calling thread, retained until collection.
 * @param frame Saved SVC registers. A fallback leaves every argument intact.
 * @return True if the syscall is complete, including negative ABI results.
 */
bool TryUserQuery(const Thread& thread, UserContext& frame) noexcept {
    const Process&      process   = *thread.process_;
    const AddressSpace& space     = process.space_;
    auto*               registers = frame.registers_;
    Syscall             call      = static_cast<Syscall>(registers[8]);
    if (process.compat_abi_) {
        switch (static_cast<CompatCall>(registers[8])) {
        case CompatCall::FCNTL:                 call = Syscall::FCNTL; break;
        case CompatCall::SCHED_GETSCHEDULER:    call = Syscall::SCHED_GETSCHEDULER; break;
        case CompatCall::SCHED_GETPARAM:        call = Syscall::SCHED_GETPARAM; break;
        case CompatCall::SCHED_RR_GET_INTERVAL: call = Syscall::SCHED_RR_GET_INTERVAL; break;
        case CompatCall::PRLIMIT64:             call = Syscall::PRLIMIT; break;
        case CompatCall::GETPID:                call = Syscall::GETPID; break;
        case CompatCall::GETTID:                call = Syscall::GETTID; break;
        case CompatCall::CLOCK_GETTIME:         call = Syscall::CLOCK_GETTIME; break;
        case CompatCall::CLOCK_GETRES:          call = Syscall::CLOCK_GETRES; break;
        default:                                return false;
        }
    }
    switch (call) {
    case Syscall::FCNTL: {
        /*
         * Per-slot flags are only mutated after recalling this process. Status flags
         * belong to open descriptions shared across processes and remain serialized.
         */
        if (registers[1] != kFcntlGetFd) {
            return false;
        }

        const auto fd = registers[0];
        registers[0]  = process.descriptors_.Contains(fd) ? process.descriptors_[fd].Flags()
                                                          : static_cast<uint64_t>(-kBadDescriptor);
        return true;
    }
    case Syscall::SCHED_GETSCHEDULER:
    case Syscall::SCHED_GETPARAM:
    case Syscall::SCHED_RR_GET_INTERVAL: {
        if (registers[0] && registers[0] != thread.id_) {
            return false;
        }

        const int policy = SchedulingPolicy(thread.priority_);
        if (call == Syscall::SCHED_GETSCHEDULER) {
            registers[0] = policy;
            return true;
        }
        if (call == Syscall::SCHED_RR_GET_INTERVAL) {
            const TimeValue interval{0, kThreadSliceNanoseconds};
            if (!space.WriteDirect(registers[1], &interval, sizeof(interval))) {
                return false;
            }
        } else {
            const uintptr_t output = process.compat_abi_ ? 0 : registers[2];
            if (output && !space.CanWriteDirect(output, sizeof(policy))) {
                return false;
            }

            const int priority = static_cast<int>(thread.priority_);
            if (!space.WriteDirect(registers[1], &priority, sizeof(priority))) {
                return false;
            }
            if (output) {
                static_cast<void>(space.WriteDirect(output, &policy, sizeof(policy)));
            }
        }
        registers[0] = 0;
        return true;
    }
    case Syscall::CPU_COUNT:
        registers[0] = registers[0] ? OnlineCpuCount() : CpuCount();
        return true;
    case Syscall::PRLIMIT: {
        if (registers[2] || (registers[0] && registers[0] != process.LocalId(process.id_))) {
            return false;
        }

        const auto limit = ResourceLimits::Find(registers[1]);
        if (!limit) {
            registers[0] = -kInvalid;
            return true;
        }
        if (registers[3] &&
            !space.WriteDirect(registers[3], &(process.limits_.*limit), sizeof(rlimit))) {
            return false;
        }
        registers[0] = 0;
        return true;
    }
    case Syscall::GETPID:        registers[0] = process.LocalId(process.id_); return true;
    case Syscall::GETTID:        registers[0] = thread.id_; return true;
    case Syscall::CLOCK_GETTIME:
    case Syscall::CLOCK_GETRES:
        return ReadUserClock(
            space,
            static_cast<int>(registers[0]),
            registers[1],
            call == Syscall::CLOCK_GETRES,
            registers[0]);
    default: return false;
    }
}

/**
 * @brief Writes the clock result on CPU 0, which can prepare shared output pages.
 * @param space Quiesced caller's address space.
 * @param clock Requested clock ID.
 * @param output Destination for one clock value or zero when resolution is optional.
 * @param resolution True when querying clock granularity.
 * @return Zero or a negative ABI error.
 */
int WriteUserClock(AddressSpace& space, int clock, uintptr_t output, bool resolution) noexcept {
    TimeValue value;
    if (!ReadClock(clock, resolution, value)) {
        return -kInvalid;
    }

    return (resolution && output == 0) || space.Write(output, &value, sizeof(value)) ? 0 : -kFault;
}

}  // namespace XOS::MiniOS::Detail
