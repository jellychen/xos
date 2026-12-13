/**
 * @file profile.h
 * @brief Opt-in timing on the serialized AArch64 syscall and block paths.
 */

#ifndef MINIOS_PROCESS_PROFILE_H
#define MINIOS_PROCESS_PROFILE_H

#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

struct Thread;
struct Profile;
inline constinit Profile* g_profile = nullptr;

/**
 * @brief Timing channels use the same bucket boundaries but independent counts.
 */
enum class Latency : unsigned {
    READ,
    WRITE,
    SYNC,
    DEVICE,
    COUNT,
};

/**
 * @brief Handles profile on, show, reset and off at the idle kernel prompt.
 */
void ControlProfile(const char* action) noexcept;

/**
 * @brief Finishes a pending measurement, including direct pipe delivery and EINTR.
 */
void CompleteProfileIo(Thread& thread, bool failed) noexcept;

/**
 * @brief Counts an I/O sleep separately from completion.
 */
void RecordProfilePark(const Thread& thread) noexcept;

/**
 * @brief Times one device request from queue preparation through device completion.
 */
void RecordDeviceLatency(uint64_t begin, bool failed) noexcept;

/**
 * @brief Randomly samples dispatch work while keeping blocked time in a separate histogram.
 */
class DispatchSample {
public:

    DispatchSample(Thread& thread, Abi::Syscall call, bool translated, bool retry) noexcept {
        if (g_profile) {
            Start(thread, call, translated, retry);
        }
    }

    ~DispatchSample() noexcept {
        if (begin_) {
            Finish();
        }
    }

private:

    void Start(Thread& thread, Abi::Syscall call, bool translated, bool retry) noexcept;
    void Finish() noexcept;

    /**
     * @brief Counter timestamp captured on entry.
     */
    uint64_t begin_ = 0;

    /**
     * @brief Category receiving the elapsed ticks.
     */
    unsigned index_;
};

}  // namespace XOS::MiniOS::Detail

#endif
