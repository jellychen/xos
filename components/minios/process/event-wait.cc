/**
 * @file event-wait.cc
 * @brief User-visible clocks, timed sleeps and descriptor readiness scans.
 */

#include "process/event-wait.h"

#include "process/descriptor-selection.h"
#include "process/epoll.h"
#include "process/kqueue.h"
#include "process/io-ring.h"
#include "process/event-fd.h"
#include "process/message-queue.h"
#include "process/wait-deadline.h"

#include "abi/poll.h"
#include "abi/syscall.h"
#include "process/terminal.h"
#include "arch/arm64/clock.h"
#include "arch/platform.h"
#include "net/socket.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/pty.h"
#include "process/signal.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Publishes readiness only to compiled notification mechanisms.
 * @param file Open description whose state changed.
 * @param events Posted events or zero to sample the source.
 */
void NotifyReadiness(
    [[maybe_unused]] OpenDescription& file,
    [[maybe_unused]] uint16_t         events) noexcept {
#if MINIOS_MODULE_io_uring
    if (file.ring_source_) {
        NotifyRingSource(file);
    }
#endif
#if MINIOS_MODULE_kqueue
    if (file.notes_) {
        NotifyKqueue(file, events);
    }
#endif
#if MINIOS_MODULE_epoll
    PublishEpoll(file, events);
#endif
}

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

    return DescriptionEvents(*slot->Get(), entry.events_, armConsole);
}

}  // namespace

uint16_t
DescriptionEvents(OpenDescription& description, uint16_t requested, bool& armConsole) noexcept {
    uint16_t events = 0;
    switch (description.kind_) {
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::CONSOLE_OUT:
        if ((description.status_ & kAccessMask) != kWriteOnly && (requested & kPollReadMask) != 0) {
            if (TerminalReadable()) {
                events = kPollReadMask;
            } else {
                armConsole = true;
            }
        }
        if ((description.status_ & kAccessMask) != kReadOnly && TerminalWritable()) {
            events |= kPollWriteMask;
        }
        break;
    case DescriptorKind::MEDIA:
    case DescriptorKind::FILE:  events = kPollReadMask | kPollWriteMask; break;
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:
#if MINIOS_MODULE_pty
        events = PtyEvents(description);
        break;
#else
        return kPollInvalid;
#endif
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE: events = PipeEvents(description); break;
#if MINIOS_MODULE_local_sockets
    case DescriptorKind::LOCAL_SOCKET: events = LocalSocketEvents(description); break;
#else
    case DescriptorKind::LOCAL_SOCKET: return kPollInvalid;
#endif
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM: events = SocketEvents(description, requested); break;
#if MINIOS_MODULE_kqueue
    case DescriptorKind::KQUEUE: events = KqueueEvents(description, armConsole); break;
#else
    case DescriptorKind::KQUEUE: return kPollInvalid;
#endif
#if MINIOS_MODULE_io_uring
    case DescriptorKind::RING: events = RingEvents(description); break;
#else
    case DescriptorKind::RING: return kPollInvalid;
#endif
#if MINIOS_MODULE_epoll
    case DescriptorKind::EPOLL: events = EpollEvents(description, armConsole); break;
#else
    case DescriptorKind::EPOLL: return kPollInvalid;
#endif
    case DescriptorKind::EVENT:
    case DescriptorKind::TIMER: events = EventFdEvents(description); break;
#if MINIOS_MODULE_mqueue
    case DescriptorKind::MESSAGE_QUEUE: events = MessageEvents(description); break;
#else
    case DescriptorKind::MESSAGE_QUEUE: return kPollInvalid;
#endif
    case DescriptorKind::FREE: events = kPollInvalid; break;
    }
    return static_cast<uint16_t>(events & (requested | kPollAlways));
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

    if (!ClockDeadline(interval, false, thread.deadline_)) {
        thread.deadline_ = UINT64_MAX - 1;
    }
    return 0;
}

/**
 * @brief Decides whether an empty readiness scan must be resumed or interrupted.
 * @param thread Calling thread with any temporary mask installed.
 * @param armConsole True if a serial descriptor needs its receive interrupt armed.
 * @return True to enter the scheduler instead of returning a timeout.
 */
bool WaitForReadiness(Thread& thread, bool armConsole) noexcept {
    /*
     * A pending signal is delivered with the wait mask still installed, even for a zero timeout.
     */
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

namespace {

/**
 * @brief Checks every pollfd before deciding to wait or write results.
 * @param thread Calling thread and timeout owner.
 * @param address User pollfd array.
 * @param count Number of entries.
 * @return Ready entry count, a negative error, or the internal wait marker.
 */
int ScanPoll(Thread& thread, uintptr_t address, uint64_t count) noexcept {
    if (count > thread.process_->limits_.descriptors_.rlim_cur) {
        return -kInvalid;
    }
    Process&         process = *thread.process_;
    constexpr size_t kBatch  = 32;
    PollEntry        entries[kBatch];
    const size_t     bytes = count * sizeof(PollEntry);
    if (!process.space_.Allows(address, bytes, MemoryAccess::READ_WRITE)) {
        return -kFault;
    }

    bool armConsole = false;
    bool publish    = false;
    int  ready      = 0;

    /*
     * Keep a fixed stack footprint even for a million pollfds. Probe until the first
     * ready batch, then publish in bounded chunks. A parked caller retains its input.
     */
    for (size_t base = 0; base < count; base += kBatch) {
        const size_t batch = count - base < kBatch ? count - base : kBatch;
        const auto   input = address + base * sizeof(PollEntry);
        if (!process.space_.Read(entries, input, batch * sizeof(PollEntry))) {
            return -kFault;
        }
        for (size_t i = 0; i < batch; ++i) {
            entries[i].result_ = Readiness(process, entries[i], armConsole);
            ready += entries[i].result_ != 0;
        }
        if (!publish && (ready || base + batch == count)) {
            if (!ready && WaitForReadiness(thread, armConsole)) {
                return kWaitForIo;
            }
            if (!process.space_.PrepareWrite(address, bytes)) {
                return -kFault;
            }
            publish              = true;
            const uint16_t empty = 0;
            for (size_t i = 0; i < base; ++i) {
                const auto output = address + i * sizeof(PollEntry) + offsetof(PollEntry, result_);
                if (!process.space_.WriteDirect(output, &empty, sizeof(empty))) {
                    return -kFault;
                }
            }
        }
        if (publish) {
            for (size_t i = 0; i < batch; ++i) {
                const auto output = input + i * sizeof(PollEntry) + offsetof(PollEntry, result_);
                if (!process.space_.WriteDirect(output, &entries[i].result_, sizeof(uint16_t))) {
                    return -kFault;
                }
            }
        }
    }
    return !count && WaitForReadiness(thread, false) ? kWaitForIo : ready;
}

}  // namespace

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
    if (thread.deadline_ == 0) {
        if (!args[2]) {
            return -kFault;
        }

        const int status = WaitDeadline(
            thread.process_->space_,
            args[2],
            absolute,
            args[0] == kClockRealtime,
            thread.deadline_);
        if (status) {
            return status == -kTimedOut ? 0 : status;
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

#if MINIOS_MODULE_select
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

    Process&            process = *thread.process_;
    AddressSpace&       space   = process.space_;
    DescriptorSelection selection{};
    constexpr unsigned  sets = DescriptorSelection::kSets;
    const size_t readBytes   = ((count + kSelectWordBits - 1) / kSelectWordBits) * sizeof(uint64_t);
    /*
     * Compatibility callers can supply a short bitmap. Native fd_set objects
     * have fixed size, and a timeout must clear every output bit.
     */
    const size_t bytes = process.compat_abi_ ? readBytes : sizeof(selection.bits_[0]);
    for (unsigned set = 0; set < sets; ++set) {
        const uintptr_t address = args[set + 1];
        if (address && (!space.Allows(address, bytes, MemoryAccess::READ_WRITE) ||
                        !space.Read(selection.bits_[set], address, readBytes))) {
            return -kFault;
        }
    }
    bool      armConsole = false;
    const int ready      = selection.Scan(count, [&](unsigned fd, uint16_t interest) -> uint16_t {
        const auto* slot = ResolveDescriptor(process, fd);
        if (!slot) {
            return kPollInvalid;
        }
        auto& description = *slot->Get();
        if (!process.compat_abi_ && (description.kind_ == DescriptorKind::FILE ||
                                     description.kind_ == DescriptorKind::MEDIA)) {
            return interest;
        }
        auto       events = DescriptionEvents(description, interest, armConsole);
        const auto kind   = description.kind_;
        if (!process.compat_abi_ && (events & kPollError) &&
            (kind == DescriptorKind::SOCKET || kind == DescriptorKind::STREAM ||
             kind == DescriptorKind::LOCAL_SOCKET)) {
            events |= kPollPriority;
        }
        return events;
    });
    if (ready < 0) {
        return ready;
    }
    if (ready == 0 && WaitForReadiness(thread, armConsole)) {
        return kWaitForIo;
    }
    for (unsigned set = 0; set < sets; ++set) {
        if (args[set + 1] != 0 && !space.PrepareWrite(args[set + 1], bytes)) {
            return -kFault;
        }
    }
    for (unsigned set = 0; set < sets; ++set) {
        const uintptr_t address = args[set + 1];
        if (address != 0) {
            static_cast<void>(space.WriteDirect(address, selection.bits_[set], bytes));
        }
    }
    return ready;
}
#endif

}  // namespace XOS::MiniOS::Detail
