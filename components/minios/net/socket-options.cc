/**
 * @file socket-options.cc
 * @brief Transactional copies of native socket option values.
 */

#include "net/socket-options.h"

#include "net/socket.h"
#include "user/include/timeval.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "abi/time.h"
#include "process/foreground-clock.h"
#else
#include "arch/arm64/clock.h"
#endif

namespace XOS::MiniOS::Detail {

using namespace Abi;

/*
 * Timeout values are kept in microseconds regardless of the calling ABI.
 */
constexpr uint64_t kMicros = 1000000;

/**
 * @brief Validates both output buffers before writing a socket option and its length.
 * @param space Calling address space.
 * @param value Integer option value.
 * @param output Option data pointer.
 * @param length Input and output size pointer.
 * @return Zero or EFAULT.
 */
int WriteSocketOption(AddressSpace& space, int value, uintptr_t output, uintptr_t length) noexcept {
    uint32_t capacity;
    if (!space.Read(&capacity, length, sizeof(capacity))) {
        return -kFault;
    }

    const uint32_t copied = capacity < sizeof(value) ? capacity : sizeof(value);
    if (!space.PrepareWrite(output, copied) || !space.PrepareWrite(length, sizeof(copied))) {
        return -kFault;
    }
    static_cast<void>(space.WriteDirect(output, &value, copied));
    static_cast<void>(space.WriteDirect(length, &copied, sizeof(copied)));
    return 0;
}

/**
 * @brief Validates a complete interval before publishing changes to all aliases.
 * @param space Owner of the option buffers.
 * @param socket Description shared by all aliases.
 * @param args Borrowed socket option arguments including user addresses.
 * @param setting True for an update, false for a capacity-limited query.
 * @return Zero on success or a negative error without changing the interval.
 */
int TimeoutOption(
    AddressSpace&      space,
    SocketDescription& socket,
    const uint64_t*    args,
    bool               setting) noexcept {
    auto& duration = args[2] == kReceiveTimeout ? socket.receive_timeout_ : socket.send_timeout_;
    if (setting) {
        timeval value;
        if (args[4] < sizeof(value)) {
            return -kInvalid;
        }
        if (!space.Read(&value, args[3], sizeof(value))) {
            return -kFault;
        }
        if (value.tv_usec < 0 || value.tv_usec >= 1000000) {
            return -kDomainError;
        }
        if (value.tv_sec < 0) {
            return -kInvalid;
        }

        const uint64_t seconds = value.tv_sec;
        uint64_t       deadline;
#if defined(MINIOS_FOREGROUND_USER)
        if (const int error = ForegroundDeadline(
                kClockMonotonic, 0, {value.tv_sec, value.tv_usec * 1000}, deadline)) {
            return error;
        }
#else
        if (!ClockDeadline({value.tv_sec, value.tv_usec * 1000}, false, deadline)) {
            return -kOverflow;
        }
#endif

        duration = seconds * kMicros + value.tv_usec;
        return 0;
    }

#if defined(MINIOS_FOREGROUND_USER)
    const uint64_t seconds = DivideDuration(duration, kMicros);
#else
    const uint64_t seconds = duration / kMicros;
#endif
    const timeval value{
        static_cast<time_t>(seconds), static_cast<suseconds_t>(duration - seconds * kMicros)};
    uint32_t capacity;
    if (!space.Read(&capacity, args[4], sizeof(capacity))) {
        return -kFault;
    }

    const uint32_t copied = capacity < sizeof(value) ? capacity : sizeof(value);
    if (!space.PrepareWrite(args[4], sizeof(copied)) ||
        (copied && !space.PrepareWrite(args[3], copied))) {
        return -kFault;
    }

    if (copied) {
        static_cast<void>(space.WriteDirect(args[3], &value, copied));
    }
    static_cast<void>(space.WriteDirect(args[4], &copied, sizeof(copied)));
    return 0;
}

}  // namespace XOS::MiniOS::Detail
