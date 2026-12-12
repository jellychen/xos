/**
 * @file user-query.cc
 * @brief Handles immutable identity and clock queries without a scheduling round trip.
 */

#include "arch/arm64/user-query.h"

#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/smp.h"
#include "compat/aarch64/call.h"
#include "process/resource-limits.h"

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
    if (!space.Allows(output, sizeof(value), MemoryAccess::READ_WRITE)) {
        result = -kFault;
        return true;
    }
    return false;
}

}  // namespace

/**
 * @brief Handles a whitelisted identity or clock call without accessing scheduler state.
 * @param identity Caller identity for the current CPU lease.
 * @param space Page mappings protected from change for the duration of the query.
 * @param frame User trap registers, with syscall number in x8 and result in x0.
 * @return True when the syscall is complete, including negative ABI results.
 */
bool TryUserQuery(
    const UserQueryIdentity& identity,
    const AddressSpace&      space,
    UserContext&             frame) noexcept {
    auto*   registers = frame.registers_;
    Syscall call      = static_cast<Syscall>(registers[8]);
    if (identity.linux_abi_) {
        switch (static_cast<CompatCall>(registers[8])) {
        case CompatCall::PRLIMIT64: call = Syscall::PRLIMIT; break;
        case CompatCall::GETPID:        call = Syscall::GETPID; break;
        case CompatCall::GETTID:        call = Syscall::GETTID; break;
        case CompatCall::CLOCK_GETTIME: call = Syscall::CLOCK_GETTIME; break;
        case CompatCall::CLOCK_GETRES:  call = Syscall::CLOCK_GETRES; break;
        default:                        return false;
        }
    }
    switch (call) {
    case Syscall::CPU_COUNT:
        registers[0] = registers[0] ? OnlineCpuCount() : CpuCount();
        return true;
    case Syscall::PRLIMIT: {
        if (registers[2] || (registers[0] && registers[0] != identity.process_id_)) {
            return false;
        }
        const rlimit* limit = identity.limits_->Find(registers[1]);
        if (!limit) {
            registers[0] = -kInvalid;
            return true;
        }
        if (registers[3] && !space.WriteDirect(registers[3], limit, sizeof(*limit))) {
            return false;
        }
        registers[0] = 0;
        return true;
    }
    case Syscall::GETPID: registers[0] = identity.process_id_; return true;
    case Syscall::GETTID: registers[0] = identity.thread_id_; return true;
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
