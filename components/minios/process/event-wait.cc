/**
 * @file event-wait.cc
 * @brief User-visible clocks, timed sleeps and descriptor readiness scans.
 */

#include "process/event-wait.h"

#include "abi/poll.h"
#include "abi/syscall.h"
#include "process/terminal.h"
#include "arch/arm64/clock.h"
#include "arch/platform.h"
#include "net/socket.h"
#include "process/pipe.h"
#include "process/pty.h"
#include "process/signal.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

/**
 * @brief Calculates currently visible events for a single descriptor.
 * @param process User descriptor table owner.
 * @param entry Requested descriptor and events.
 * @param armConsole Set if an empty UART must wake this poll invocation.
 * @return Requested and unconditional events available now.
 */
uint16_t Readiness(Process& process, const PollEntry& entry, bool& armConsole) noexcept {
    if (entry.fd_ < 0) {
        return 0;
    }

    const Descriptor* slot = ResolveDescriptor(process, static_cast<unsigned>(entry.fd_));
    if (slot == nullptr) {
        return kPollInvalid;
    }

    OpenDescription& description = *slot->Get();
    uint16_t         events      = 0;
    switch (description.kind_) {
    case DescriptorKind::CONSOLE_IN:
        if ((entry.events_ & kPollReadMask) != 0) {
            if (TerminalReadable()) {
                events = kPollReadMask;
            } else {
                armConsole = true;
            }
        }
        break;
    case DescriptorKind::CONSOLE_OUT: events = kPollWriteMask; break;
    case DescriptorKind::FILE:        events = kPollReadMask | kPollWriteMask; break;
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:   events = PtyEvents(description); break;
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE:  events = PipeEvents(description); break;
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:      events = SocketEvents(description, entry.events_); break;
    case DescriptorKind::FREE:        events = kPollInvalid; break;
    }
    return static_cast<uint16_t>(events & (entry.events_ | kPollAlways));
}

/**
 * @brief Stores the original relative timeout as a counter deadline on the first call.
 * @param thread Calling thread.
 * @param address Optional user timespec address.
 * @return Zero or a negative ABI error.
 */
int ReadWaitDeadline(Thread& thread, uintptr_t address) noexcept {
    if (address == 0 || thread.deadline_ != 0) {
        return 0;
    }
    TimeValue interval;
    if (!thread.process_->space_.Read(&interval, address, sizeof(interval))) {
        return -kFault;
    }
    if (interval.seconds_ < 0 || interval.nanoseconds_ < 0 ||
        static_cast<uint64_t>(interval.nanoseconds_) >= kNanosecondsPerSecond) {
        return -kInvalid;
    }
    return ClockDeadline(interval, false, thread.deadline_) ? 0 : -kOverflow;
}

/**
 * @brief Decides whether an empty readiness scan must be resumed or interrupted.
 * @param thread Calling thread with any temporary mask installed.
 * @param armConsole True if a serial descriptor needs its receive interrupt armed.
 * @return True to enter the scheduler instead of returning a timeout.
 */
bool WaitForReadiness(Thread& thread, bool armConsole) noexcept {
    // A pending signal is delivered with the wait mask still installed, even for a zero timeout.
    if (DeliverableSignals(thread) != 0) {
        return true;
    }
    if (thread.deadline_ != 0 && CounterNow() >= thread.deadline_) {
        return false;
    }
    if (armConsole) {
        ArmConsoleInterrupt();
    }
    return true;
}

/**
 * @brief Checks every pollfd before deciding to wait or write results.
 * @param thread Calling thread and timeout owner.
 * @param address User pollfd array.
 * @param count Number of entries.
 * @return Ready entry count, a negative error, or the internal wait marker.
 */
int ScanPoll(Thread& thread, uintptr_t address, uint64_t count) noexcept {
    if (count > kDescriptorCount) {
        return -kInvalid;
    }
    Process&     process = *thread.process_;
    PollEntry    entries[kDescriptorCount];
    const size_t bytes = count * sizeof(PollEntry);
    if (!process.space_.Allows(address, bytes, MemoryAccess::READ_WRITE) ||
        !process.space_.Read(entries, address, bytes)) {
        return -kFault;
    }

    int  ready      = 0;
    bool armConsole = false;
    for (size_t index = 0; index < count; ++index) {
        PollEntry& entry = entries[index];
        entry.result_    = Readiness(process, entry, armConsole);
        ready += entry.result_ != 0;
    }
    if (ready == 0 && WaitForReadiness(thread, armConsole)) {
        return kWaitForIo;
    }
    return process.space_.Write(address, entries, bytes) ? ready : -kFault;
}

}  // namespace

/**
 * @brief Reads a clock without exposing raw user addresses to the MMIO path.
 * @param thread Calling thread and its buffer owner.
 * @param clock Requested clock ID.
 * @param output Writable user pointer, optionally null for clock_getres.
 * @param resolution True for clock_getres.
 * @return Zero or a negated ABI error.
 */
int GetUserClock(Thread& thread, int clock, uintptr_t output, bool resolution) noexcept {
    using namespace Abi;

    TimeValue value;
    if (!ReadClock(clock, resolution, value)) {
        return -kInvalid;
    }
    if (resolution && output == 0) {
        return 0;
    }
    return thread.process_->space_.Write(output, &value, sizeof(value)) ? 0 : -kFault;
}

/**
 * @brief Maintains a single counter deadline when a thread retries its sleep syscall.
 * @param thread Calling thread.
 * @param args Clock ID, flags, user request address and optional remainder pointer.
 * @return Zero when due, an ABI error, or the descriptor wait marker.
 */
int SleepUntil(Thread& thread, const uint64_t* args) noexcept {
    using namespace Abi;

    const bool absolute = args[1] == kTimerAbsolute;
    if ((args[0] != kClockRealtime && args[0] != kClockMonotonic) || (args[1] != 0 && !absolute)) {
        return -kInvalid;
    }
    if (absolute && args[0] != kClockMonotonic) {
        return -kUnsupported;
    }

    if (thread.deadline_ == 0) {
        TimeValue request;
        if (!thread.process_->space_.Read(&request, args[2], sizeof(request))) {
            return -kFault;
        }
        if (request.seconds_ < 0 || request.nanoseconds_ < 0 ||
            static_cast<uint64_t>(request.nanoseconds_) >= kNanosecondsPerSecond) {
            return -kInvalid;
        }
        if (!ClockDeadline(request, absolute, thread.deadline_)) {
            return -kOverflow;
        }
    }
    return CounterNow() >= thread.deadline_ ? 0 : kWaitForIo;
}

/**
 * @brief Checks all entries, then blocks only when none is ready and the deadline is pending.
 * @param thread Calling thread and deadline owner.
 * @param address User pollfd array.
 * @param count Number of array entries.
 * @param timeout Milliseconds, zero for a snapshot or negative for an indefinite wait.
 * @return Ready entry count, a negative error, or the descriptor wait marker.
 */
int PollDescriptors(Thread& thread, uintptr_t address, uint64_t count, int timeout) noexcept {
    if (timeout >= 0 && thread.deadline_ == 0) {
        const TimeValue duration{timeout / 1000, (timeout % 1000) * 1000000};
        if (!ClockDeadline(duration, false, thread.deadline_)) {
            return -kOverflow;
        }
    }
    return ScanPoll(thread, address, count);
}

/**
 * @brief Runs ppoll with a temporary mask and a precise relative timeout.
 * @param thread Caller whose mask and deadline persist across block and retry.
 * @param args Pollfd address, count, timeout, mask, and mask width.
 * @return Ready count, a negative error, or the internal wait marker.
 */
int PollSignalDescriptors(Thread& thread, const uint64_t* args) noexcept {
    const int timeoutStatus = ReadWaitDeadline(thread, args[2]);
    if (timeoutStatus != 0) {
        return timeoutStatus;
    }
    const int maskStatus = SetTemporarySignalMask(thread, args[3], args[4]);
    return maskStatus != 0 ? maskStatus : ScanPoll(thread, args[0], args[1]);
}

/**
 * @brief Scans readable, writable and exceptional sets with select-specific result semantics.
 * @param thread Caller whose mask and deadline persist across block and retry.
 * @param args Descriptor limit, read/write/exception sets and timeout.
 * @param mask Optional user pointer to the temporary signal mask.
 * @param maskBytes Size of a supplied mask.
 * @return Number of ready bits, a negative error, or the internal wait marker.
 */
int SelectDescriptors(
    Thread&         thread,
    const uint64_t* args,
    uintptr_t       mask,
    uint64_t        maskBytes) noexcept {
    const uint64_t count = args[0];
    if (count > kSelectSetSize) {
        return -kInvalid;
    }
    const int timeoutStatus = ReadWaitDeadline(thread, args[4]);
    if (timeoutStatus != 0) {
        return timeoutStatus;
    }
    const int maskStatus = SetTemporarySignalMask(thread, mask, maskBytes);
    if (maskStatus != 0) {
        return maskStatus;
    }

    constexpr unsigned sets  = 3;
    constexpr unsigned words = kSelectSetSize / kSelectWordBits;
    const size_t       bytes = ((count + kSelectWordBits - 1) / kSelectWordBits) * sizeof(uint64_t);
    uint64_t           requested[sets][words]{};
    uint64_t           selected[sets][words]{};
    Process&           process = *thread.process_;
    AddressSpace&      space   = process.space_;
    for (unsigned set = 0; set < sets; ++set) {
        const uintptr_t address = args[set + 1];
        if (address != 0 && (!space.Allows(address, bytes, MemoryAccess::READ_WRITE) ||
                             !space.Read(requested[set], address, bytes))) {
            return -kFault;
        }
    }

    // EOF is readable and stream errors unblock both readers and writers. Exceptional
    // conditions represent priority data, not ordinary descriptor errors or EOF.
    constexpr uint16_t request[]  = {kPollRead, kPollWrite, kPollPriority};
    constexpr uint16_t response[] = {
        kPollRead | kPollHangup | kPollError, kPollWrite | kPollError, kPollPriority};
    int  ready      = 0;
    bool armConsole = false;
    for (unsigned fd = 0; fd < count; ++fd) {
        const unsigned word   = fd / kSelectWordBits;
        const uint64_t bit    = uint64_t{1} << (fd % kSelectWordBits);
        uint16_t       events = 0;
        for (unsigned set = 0; set < sets; ++set) {
            if ((requested[set][word] & bit) != 0) {
                events |= request[set];
            }
        }
        if (events == 0) {
            continue;
        }

        const uint16_t status = Readiness(process, {static_cast<int>(fd), events, 0}, armConsole);
        if ((status & kPollInvalid) != 0) {
            return -kBadDescriptor;
        }
        for (unsigned set = 0; set < sets; ++set) {
            if ((requested[set][word] & bit) != 0 && (status & response[set]) != 0) {
                selected[set][word] |= bit;
                ++ready;
            }
        }
    }
    if (ready == 0 && WaitForReadiness(thread, armConsole)) {
        return kWaitForIo;
    }
    for (unsigned set = 0; set < sets; ++set) {
        // All destinations were validated before any result was published.
        const uintptr_t address = args[set + 1];
        if (address != 0) {
            static_cast<void>(space.Write(address, selected[set], bytes));
        }
    }
    return ready;
}

}  // namespace XOS::MiniOS::Detail
