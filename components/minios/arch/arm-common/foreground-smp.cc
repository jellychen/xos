/**
 * @file foreground-smp.cc
 * @brief PSCI startup and bounded user-mode slices on ARMv7 virt.
 */

#include "arch/arm-common/foreground-smp.h"

#include "abi/syscall.h"
#include "arch/arm-common/foreground-frame.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/foreground.h"

namespace XOS::MiniOS::Detail {

extern "C" unsigned
MiniOSArmCpuOn(unsigned call, unsigned cpu, void (*entry)(), void* top) noexcept;
extern "C" void     MiniOSArmSecondary() noexcept;
extern "C" unsigned MiniOSArmSlice(uintptr_t* frame) noexcept;

namespace {

enum State : unsigned {
    kOffline,
    kReady,
    kRunning,
    kReturned
};

struct alignas(64) Worker {
    /**
     * @brief Dispatch state exchanged with the scheduler.
     */
    unsigned state_;

    /**
     * @brief Borrowed register frame of the assigned thread.
     */
    uintptr_t* frame_;

    /**
     * @brief Thread identifier returned by the worker.
     */
    unsigned id_;

    /**
     * @brief Trap or yield cause reported at slice completion.
     */
    unsigned reason_;

    /**
     * @brief Whether cached translations must be invalidated before entry.
     */
    bool refresh_;

    /**
     * @brief Private worker stack used outside the user slice.
     */
    alignas(16) uint8_t stack_[1024];
};

constinit Worker   g_workers[kForegroundCpus - 1]{};
constinit unsigned g_count = 1;

/*
 * Only CPU 0 updates this mask. Each dispatch takes a private snapshot.
 */
constinit unsigned g_stale = ~0u;

/**
 * @brief Transfer exclusive frame ownership before waking a sleeping CPU.
 */
void Publish(Worker& worker, State state) noexcept {
    __atomic_store_n(&worker.state_, state, __ATOMIC_RELEASE);
    asm volatile("dsb sy; sev" ::: "memory");
}

void Wait(Worker& worker, State state) noexcept {
    while (__atomic_load_n(&worker.state_, __ATOMIC_ACQUIRE) != state) {
        asm volatile("wfe" ::: "memory");
    }
}

}  // namespace

/**
 * @brief Bring up contiguous virt affinity IDs until PSCI rejects the next one.
 */
void StartForegroundCpus() noexcept {
    asm volatile("mcr p15, 0, %0, c13, c0, 3; isb" : : "r"(0u) : "memory");
    for (unsigned cpu = 1; cpu < kForegroundCpus; ++cpu) {
        auto& worker = g_workers[cpu - 1];
        auto* top    = worker.stack_ + sizeof(worker.stack_);
        if (MiniOSArmCpuOn(0x84000003, cpu, MiniOSArmSecondary, top)) {
            break;
        }
        Wait(worker, kReady);
        ++g_count;
    }
}

void InvalidateForegroundSlices() noexcept {
    g_stale = ~0u;
}

unsigned ForegroundCpuCount() noexcept {
    return g_count;
}

void DispatchForegroundSlice(unsigned cpu, uintptr_t* frame, unsigned id) noexcept {
    auto& worker    = g_workers[cpu - 1];
    worker.frame_   = frame;
    worker.id_      = id;
    worker.refresh_ = (g_stale & (1u << cpu)) != 0;
    g_stale &= ~(1u << cpu);
    __atomic_store_n(&worker.state_, kRunning, __ATOMIC_RELEASE);
    SendVirtSgi(1, cpu);
}

/**
 * @brief Samples the worker's release publication without touching borrowed registers.
 * @param cpu Nonzero CPU with an outstanding frame.
 * @return True once the worker has published its trap result.
 */
bool ForegroundSliceReady(unsigned cpu) noexcept {
    return __atomic_load_n(&g_workers[cpu - 1].state_, __ATOMIC_ACQUIRE) == kReturned;
}

unsigned FinishForegroundSlice(unsigned cpu) noexcept {
    auto& worker = g_workers[cpu - 1];
    Wait(worker, kReturned);
    return worker.reason_;
}

/**
 * @brief Run a user frame until a scheduling boundary or a nonlocal syscall.
 * @param cpu Hardware affinity read on this CPU, independent of the dispatch request.
 */
extern "C" [[noreturn]] void MiniOSArmWorker(unsigned cpu) noexcept {
    using namespace ForegroundFrame;
    asm volatile("mcr p15, 0, %0, c13, c0, 3; isb" : : "r"(cpu) : "memory");
    ActivateForegroundTables();
    static_cast<void>(InitializeVirtCpuInterface());
    EnableVirtInterrupt(1);
    EnableVirtInterrupt(27);
    auto& worker = g_workers[cpu - 1];
    Publish(worker, kReady);
    unsigned frequency;
    asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(frequency));
    for (;;) {
        /*
         * A targeted interrupt wakes only the owner. Consume the matching
         * token before enabling user IRQs so it cannot cut the slice short.
         */
        for (;;) {
            asm volatile("dsb sy; wfi" ::: "memory");
            const unsigned token = BeginVirtInterrupt();
            EndVirtInterrupt(token);
            if ((token & 1023) == 1) {
                break;
            }
        }
        Wait(worker, kRunning);
        auto* frame = worker.frame_;
        if (worker.refresh_) {
            SynchronizeForegroundCode();
            asm volatile("dsb sy; mcr p15, 0, %0, c8, c7, 0; dsb sy; isb" : : "r"(0u) : "memory");
        }
        asm volatile("mcr p15, 0, %0, c14, c3, 0; mcr p15, 0, %1, c14, c3, 1; isb"
                     :
                     : "r"(frequency / 1000), "r"(1u)
                     : "memory");
        unsigned reason;
        for (;;) {
            reason = MiniOSArmSlice(frame);
            if (reason) {
                break;
            }

            const auto call = static_cast<Abi::Syscall>(frame[kNumber]);
            if (call == Abi::Syscall::GETTID) {
                frame[kResult] = worker.id_;
            } else {
                break;
            }
        }
        const unsigned token = reason == 1 ? BeginVirtInterrupt() : 1023;
        asm volatile("mcr p15, 0, %0, c14, c3, 1; isb" : : "r"(0u) : "memory");
        if (reason == 1) {
            EndVirtInterrupt(token);
        }
        worker.reason_ = reason;
        Publish(worker, kReturned);
    }
}

}  // namespace XOS::MiniOS::Detail
