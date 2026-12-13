/**
 * @file foreground-smp.cc
 * @brief Per-CPU user slices and local TLB refresh on Malta 24Kf.
 */

#include "arch/foreground-smp.h"
#include "abi/syscall.h"
#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/foreground.h"
#include "arch/mips-common/foreground-frame.h"

namespace XOS::MiniOS::Detail {

extern "C" unsigned MiniOSMipsSlice(uintptr_t* frame, unsigned cpu) noexcept;
void                RefreshMipsMappings() noexcept;

namespace {

enum State : unsigned {
    kOffline,
    kIdle,
    kRunning,
    kDone
};

struct alignas(64) Worker {
    /**
     * @brief Dispatch state exchanged with the scheduler.
     */
    unsigned state_;

    /**
     * @brief Thread identifier returned by the worker.
     */
    unsigned id_;

    /**
     * @brief Borrowed register frame of the assigned thread.
     */
    uintptr_t* frame_;

    /**
     * @brief Trap or yield cause reported at slice completion.
     */
    unsigned reason_;

    /**
     * @brief Whether cached translations must be invalidated before entry.
     */
    bool refresh_;
};

constinit Worker   g_workers[kForegroundCpus - 1]{};
constinit unsigned g_count = 1;
constinit unsigned g_stale = ~0u;

/**
 * @brief Read the local 160 MHz CP0 Count register.
 */
unsigned Count() noexcept {
    unsigned now;
    asm volatile("mfc0 %0, $9" : "=r"(now));
    return now;
}

}  // namespace

void StartForegroundCpus() noexcept {
    /*
     * All CPUs leave the Malta boot ROM independently. Use one shared
     * deadline for the entire contiguous range of hardware CPU numbers.
     */
    const unsigned start = Count();
    while (g_count < kForegroundCpus && Count() - start < 1600000) {
        if (__atomic_load_n(&g_workers[g_count - 1].state_, __ATOMIC_ACQUIRE) == kIdle) {
            ++g_count;
        }
    }
}

unsigned ForegroundCpuCount() noexcept {
    return g_count;
}

void InvalidateForegroundSlices() noexcept {
    g_stale = ~0u;
}

void DispatchForegroundSlice(unsigned cpu, uintptr_t* frame, unsigned id) noexcept {
    auto& worker    = g_workers[cpu - 1];
    worker.frame_   = frame;
    worker.id_      = id;
    worker.refresh_ = (g_stale & (1u << cpu)) != 0;
    g_stale &= ~(1u << cpu);
    __atomic_store_n(&worker.state_, kRunning, __ATOMIC_RELEASE);
}

/**
 * @brief Samples the worker's release publication without touching borrowed registers.
 * @param cpu Nonzero CPU with an outstanding frame.
 * @return True once the worker has published its trap result.
 */
bool ForegroundSliceReady(unsigned cpu) noexcept {
    return __atomic_load_n(&g_workers[cpu - 1].state_, __ATOMIC_ACQUIRE) == kDone;
}

unsigned FinishForegroundSlice(unsigned cpu) noexcept {
    auto& worker = g_workers[cpu - 1];
    while (__atomic_load_n(&worker.state_, __ATOMIC_RELAXED) != kDone) {
        asm volatile("ssnop");
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return worker.reason_;
}

/**
 * @brief Use local Compare for preemption and idle wakeups on boards without IPIs.
 * @param cpu Nonzero EBase CPU number.
 */
extern "C" [[noreturn]] void MiniOSMipsWorker(unsigned cpu) noexcept {
    using namespace ForegroundFrame;
    auto& worker = g_workers[cpu - 1];
    asm volatile("mtc0 $zero, $12; ehb" ::: "memory");
    __atomic_store_n(&worker.state_, kIdle, __ATOMIC_RELEASE);
    for (;;) {
        /*
         * Read the dispatch flag on every iteration, but amortize CP0 Count
         * reads while other CPUs contend for the emulated timer. Retain the
         * same two millisecond idle threshold and one millisecond wakeup.
         */
        constexpr unsigned kPollBatch = 1024;
        constexpr unsigned kIdleTicks = 320000;
        const unsigned     start      = Count();
        unsigned           polls      = 0;
        while (__atomic_load_n(&worker.state_, __ATOMIC_RELAXED) != kRunning) {
            if (++polls < kPollBatch) {
                asm volatile("ssnop");
                continue;
            }
            polls              = 0;
            const unsigned now = Count();
            if (now - start >= kIdleTicks) {
                /*
                 * A dispatch or a scheduling delay can occur while programming
                 * Compare. Never enter WAIT after the intended wakeup window.
                 */
                static_cast<void>(ArmKernelAlarm(1));
                if (__atomic_load_n(&worker.state_, __ATOMIC_RELAXED) != kRunning &&
                    Count() - now < 160000) {
                    MiniOSWaitForInterrupt();
                }
                DisarmForegroundTimer();
            }
        }
        /*
         * Synchronize with publication once, after observing the running state.
         */
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (worker.refresh_) {
            RefreshMipsMappings();
        }
        auto* frame = worker.frame_;
        static_cast<void>(ArmKernelAlarm(1));
        unsigned reason;
        for (;;) {
            reason = MiniOSMipsSlice(frame, cpu);
            if (reason || frame[kNumber] != static_cast<uintptr_t>(Abi::Syscall::GETTID)) {
                break;
            }
            frame[kResult] = worker.id_;
        }
        DisarmForegroundTimer();
        worker.reason_ = reason;
        __atomic_store_n(&worker.state_, kDone, __ATOMIC_RELEASE);
    }
}

}  // namespace XOS::MiniOS::Detail
