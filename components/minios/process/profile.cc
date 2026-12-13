/**
 * @file profile.cc
 * @brief Bounded syscall service sampling and end-to-end I/O latency distributions.
 */

#include "process/profile.h"

#include "arch/arm64/clock.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/console.h"
#include "kernel/placement.h"
#include "kernel/text.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

namespace {

using Abi::Syscall;
constexpr unsigned    kOther    = static_cast<unsigned>(Syscall::CREATE_FOREGROUND_THREAD) + 1;
constexpr unsigned    kChannels = static_cast<unsigned>(Latency::COUNT);
constexpr unsigned    kBins     = 8;
constexpr const char* kLabels[] = {"read", "write", "sync", "device"};

/**
 * @brief Preserves sub-microsecond samples until the final conversion.
 */
uint32_t Nanoseconds(uint64_t ticks) noexcept {
    const uint64_t hz = CounterInterval(1);
    if (ticks > hz * 4) {
        return UINT32_MAX;
    }

    return static_cast<uint32_t>(ticks * 1000000000ull / hz);
}

}  // namespace

/**
 * @brief Owned exclusively by CPU 0. Shell commands run with all user work stopped.
 */
struct Profile {
    /**
     * @brief Pseudorandom state controlling sampling decisions.
     */
    uint32_t random_;

    /**
     * @brief Dispatch count used for sampling statistics.
     */
    uint32_t dispatches_;

    /**
     * @brief Number of observations per syscall category.
     */
    uint32_t samples_[kOther + 1];

    /**
     * @brief Accumulated counter ticks per sampled category.
     */
    uint64_t ticks_[kOther + 1];

    /**
     * @brief Latency histogram indexed by channel and duration bucket.
     */
    uint32_t bins_[kChannels][kBins];

    /**
     * @brief Failed operations recorded per channel.
     */
    uint32_t errors_[kChannels];

    /**
     * @brief Blocking observations recorded per channel.
     */
    uint32_t parked_[kChannels];
};

static_assert(sizeof(Profile) <= 4096);

namespace {

/**
 * @brief Counts completions, including failures, in half-open latency intervals.
 */
void RecordLatency(Latency channel, uint64_t begin, bool failed) noexcept {
    const uint32_t ns  = Nanoseconds(CounterNow() - begin);
    unsigned       bin = 0;
    for (unsigned boundary = 2000; bin < kBins - 1 && ns >= boundary; boundary *= 4) {
        ++bin;
    }
    const auto index = static_cast<unsigned>(channel);
    ++g_profile->bins_[index][bin];
    g_profile->errors_[index] += failed;
}

/**
 * @brief Prints only observed syscall IDs. The final ID groups untranslated calls.
 */
void ReportProfile() noexcept {
    WriteText("profile dispatches ");
    WriteNumber(g_profile->dispatches_);
    WriteText(" sample-rate 1/32 other ");
    WriteNumber(kOther);
    WriteCharacter('\n');
    for (unsigned i = 0; i <= kOther; ++i) {
        if (const auto count = g_profile->samples_[i]) {
            WriteText("svc ");
            WriteNumber(i);
            WriteText(" samples ");
            WriteNumber(count);
            WriteText(" mean-ns ");
            WriteNumber(Nanoseconds(g_profile->ticks_[i] / count));
            WriteCharacter('\n');
        }
    }
    WriteText("latency upper-us 2 8 32 128 512 2048 8192 inf\n");
    for (unsigned i = 0; i < kChannels; ++i) {
        WriteText(kLabels[i]);
        for (unsigned value : g_profile->bins_[i]) {
            WriteCharacter(' ');
            WriteNumber(value);
        }
        WriteText(" errors ");
        WriteNumber(g_profile->errors_[i]);
        WriteText(" parked ");
        WriteNumber(g_profile->parked_[i]);
        WriteCharacter('\n');
    }
}

}  // namespace

void ControlProfile(const char* action) noexcept {
    if (MatchesText(action, "off")) {
        if (g_profile) {
            ReleasePhysicalPage(reinterpret_cast<uintptr_t>(g_profile));
            g_profile = nullptr;
        }
        WriteText("profile off\n");
    } else if (MatchesText(action, "on") || MatchesText(action, "reset")) {
        if (!g_profile) {
            const uintptr_t frame = ClaimPhysicalPage();
            if (!frame) {
                WriteText("profile out of memory\n");
                return;
            }
            g_profile = new (reinterpret_cast<void*>(frame)) Profile{};
        } else {
            __builtin_memset(g_profile, 0, sizeof(Profile));
        }
        g_profile->random_ = static_cast<uint32_t>(CounterNow());
        WriteText("profile on\n");
    } else if (!*action || MatchesText(action, "show")) {
        if (g_profile) {
            ReportProfile();
        } else {
            WriteText("profile off\n");
        }
    } else {
        WriteText("profile on|show|reset|off\n");
    }
}

void DispatchSample::Start(Thread& thread, Syscall call, bool translated, bool retry) noexcept {
    Profile& profile = *g_profile;
    ++profile.dispatches_;

    /*
     * Use the high bits to avoid synchronizing with loops of 32 syscalls.
     */
    profile.random_ = profile.random_ * 1664525u + 1013904223u;
    if (!(profile.random_ >> 27)) {
        index_ = translated && static_cast<uint64_t>(call) < kOther ? static_cast<unsigned>(call)
                                                                    : kOther;
        begin_ = CounterNow();
    }
    if (!translated || (retry && thread.io_begin_)) {
        return;
    }
    Latency channel;
    switch (call) {
    case Syscall::READ:
    case Syscall::READV:
    case Syscall::PREAD:  channel = Latency::READ; break;
    case Syscall::WRITE:
    case Syscall::WRITEV:
    case Syscall::PWRITE: channel = Latency::WRITE; break;
    case Syscall::MSYNC:
    case Syscall::FSYNC:  channel = Latency::SYNC; break;
    default:              return;
    }
    thread.io_channel_ = static_cast<unsigned>(channel);
    thread.io_begin_   = begin_ ? begin_ : CounterNow();
}

void DispatchSample::Finish() noexcept {
    g_profile->ticks_[index_] += CounterNow() - begin_;
    ++g_profile->samples_[index_];
}

void CompleteProfileIo(Thread& thread, bool failed) noexcept {
    if (thread.io_begin_) {
        RecordLatency(static_cast<Latency>(thread.io_channel_), thread.io_begin_, failed);
        thread.io_begin_ = 0;
    }
}

void RecordDeviceLatency(uint64_t begin, bool failed) noexcept {
    RecordLatency(Latency::DEVICE, begin, failed);
}

void RecordProfilePark(const Thread& thread) noexcept {
    if (thread.io_begin_) {
        ++g_profile->parked_[thread.io_channel_];
    }
}

}  // namespace XOS::MiniOS::Detail
