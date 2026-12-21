/**
 * @file foreground-smp.cc
 * @brief Per-hart foreground slices, CLINT wakeups and local translation fences.
 */

#include "arch/foreground-smp.h"
#include "abi/syscall.h"
#include "arch/alarm.h"
#include "arch/foreground.h"
#include "arch/foreground-clock.h"
#include "arch/platform.h"
#include "arch/riscv64/foreground-frame.h"
#include "arch/riscv64/virt.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

static_assert(kForegroundCpus == 8);

extern "C" {

/*
 * The boot hart has a separate linker stack. Each worker traps on its own
 * kernel stack and copies back the register image only after user execution.
 */
alignas(kCacheLineBytes) constinit uint8_t MiniOSRiscvStacks[kForegroundCpus - 1][4096]{};
unsigned MiniOSRiscvSlice(uintptr_t* frame) noexcept;
}

namespace {

/**
 * @brief Each worker transitions to idle once, then alternates running and done.
 */
enum State : unsigned {
    OFFLINE,
    IDLE,
    RUNNING,
    DONE
};

constinit ForegroundWorker g_workers[kForegroundCpus - 1]{};
constinit unsigned         g_count = 1;
constinit unsigned         g_stale = ~0u;

/**
 * @brief Sleeps with software wakeups enabled and machine traps masked.
 * @param cpu One-based secondary hart number.
 * @param worker Slot written by the boot hart.
 */
void WaitForWork(unsigned cpu, ForegroundWorker& worker) noexcept {
    asm volatile("csrsi mie, 8" ::: "memory");
    while (__atomic_load_n(&worker.state_, __ATOMIC_ACQUIRE) != RUNNING) {
        asm volatile("wfi" ::: "memory");
    }
    asm volatile("csrci mie, 8" ::: "memory");
    Mmio32(Virt::kSoftware + 4 * cpu) = 0;
    asm volatile("fence iorw, iorw" ::: "memory");
}

}  // namespace

/**
 * @brief Counts contiguous online hart IDs after the shared bootstrap.
 */
void StartForegroundCpus() noexcept {
    const auto count = Virt::HartCount();
    const auto limit = Virt::Frequency() / 50;
    const auto start = BoardCounter();
    while (g_count < count && BoardCounter() - start < limit) {
        if (__atomic_load_n(&g_workers[g_count - 1].state_, __ATOMIC_ACQUIRE) == IDLE) {
            ++g_count;
        }
    }
}

/**
 * @brief Reports the boot hart and all admitted workers.
 * @return Number of logical processors.
 */
unsigned ForegroundCpuCount() noexcept {
    return g_count;
}

/**
 * @brief Requires a local address and instruction flush before each worker's next slice.
 */
void InvalidateForegroundSlices() noexcept {
    g_stale = ~0u;
}

/**
 * @brief Publishes registers and thread identity before asserting the target MSIP.
 * @param cpu One-based worker hart.
 * @param frame Borrowed register area.
 * @param id Thread identity for local queries.
 */
void DispatchForegroundSlice(unsigned cpu, uintptr_t* frame, unsigned id) noexcept {
    auto& worker    = g_workers[cpu - 1];
    worker.frame_   = frame;
    worker.id_      = id;
    worker.refresh_ = (g_stale & (1u << cpu)) != 0;
    g_stale &= ~(1u << cpu);
    __atomic_store_n(&worker.state_, RUNNING, __ATOMIC_RELEASE);
    asm volatile("fence w, o" ::: "memory");
    Mmio32(Virt::kSoftware + 4 * cpu) = 1;
}

/**
 * @brief Tests whether the worker has finished updating the borrowed frame.
 * @param cpu One-based worker hart.
 * @return True once the owner can collect the result.
 */
bool ForegroundSliceReady(unsigned cpu) noexcept {
    return __atomic_load_n(&g_workers[cpu - 1].state_, __ATOMIC_ACQUIRE) == DONE;
}

/**
 * @brief Reclaims a worker's frame before inspecting its trap reason.
 * @param cpu One-based worker hart.
 * @return Syscall, preemption or user fault reason.
 */
unsigned FinishForegroundSlice(unsigned cpu) noexcept {
    while (!ForegroundSliceReady(cpu)) {
        asm volatile("nop");
    }
    return g_workers[cpu - 1].reason_;
}

/**
 * @brief Runs user code with a private timer and returns shared operations to hart zero.
 * @param cpu Hardware hart identifier supplied by the boot shim.
 */
extern "C" [[noreturn]] void MiniOSRiscvWorker(unsigned cpu) noexcept {
    using namespace ForegroundFrame;
    auto& worker = g_workers[cpu - 1];
    __atomic_store_n(&worker.state_, IDLE, __ATOMIC_RELEASE);
    for (;;) {
        WaitForWork(cpu, worker);
        if (worker.refresh_) {
            if (!Virt::ActivateMappings()) {
                HaltCpu();
            }
            asm volatile("fence.i" ::: "memory");
        }
        auto* frame = worker.frame_;
        static_cast<void>(ArmKernelAlarm(1));
        for (;;) {
            worker.reason_ = MiniOSRiscvSlice(frame);
            if (worker.reason_ || frame[kNumber] != static_cast<uintptr_t>(Abi::Syscall::GETTID)) {
                break;
            }
            frame[kResult] = worker.id_;
        }
        DisarmForegroundTimer();
        __atomic_store_n(&worker.state_, DONE, __ATOMIC_RELEASE);
    }
}

}  // namespace XOS::MiniOS::Detail
