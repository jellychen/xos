/**
 * @file foreground-smp.cc
 * @brief Local APIC startup and bounded user slices on the QEMU PC board.
 */

#include "kernel/cache-line.h"
#include "arch/foreground-smp.h"
#include "arch/pc-common/foreground-frame.h"
#include "arch/pc-common/user-memory.h"
#include "arch/pc-common/worker-stacks.h"
#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

extern "C" {
extern uint8_t MiniOSPcGdt[], MiniOSPcReset[], MiniOSPcResetEnd[];
uintptr_t      MiniOSPcBootCr3, MiniOSPcBootCr4, MiniOSPcBootStack;
unsigned       MiniOSPcSlice(uintptr_t* frame, void* trap) noexcept;
}

void PrepareWorkerGates() noexcept;
void InstallWorkerGates(uint8_t* gdt) noexcept;

namespace {

enum State : unsigned {
    kOffline,
    kIdle,
    kRunning,
    kDone
};

/**
 * @brief Descriptor state initialized once, outside the worker polling loop.
 */
struct alignas(kCacheLineBytes) WorkerTables {
    /**
     * @brief Private segment descriptors with space for the system descriptor.
     */
    uint8_t gdt_[64];

    /**
     * @brief Task state containing the privilege-transition stack pointer.
     */
    uint8_t tss_[104];
};

static_assert(__builtin_offsetof(WorkerStacks, trap_) == 0);
static_assert(sizeof(WorkerStacks) == 1536 && sizeof(WorkerTables) == 192);
static_assert(ForegroundFrame::kWords == (sizeof(uintptr_t) == 8 ? 20 : 17));

constinit WorkerStacks     g_stacks[kForegroundCpus - 1]{};
constinit WorkerTables     g_tables[kForegroundCpus - 1]{};
constinit ForegroundWorker g_workers[kForegroundCpus - 1]{};
constinit unsigned         g_count = 1;
constinit unsigned         g_stale = ~0u;

/**
 * @brief Uncached supervisor mapping of the local interrupt controller.
 */
volatile uint32_t& Apic(unsigned offset) noexcept {
    return *reinterpret_cast<volatile uint32_t*>(0xa00000 + offset);
}

/**
 * @brief Serialize physical-destination IPIs from the primary processor.
 */
void Send(unsigned cpu, unsigned command) noexcept {
    while (Apic(0x300) & (1u << 12)) {
        asm volatile("pause");
    }
    Apic(0x310) = cpu << 24;
    Apic(0x300) = command;
}

}  // namespace

void StartForegroundCpus() noexcept {
    /*
     * The board model uses legacy physical APIC IDs, not extended mode.
     */
    unsigned leaf = 1, ebx, ecx, edx;
    asm volatile("cpuid" : "+a"(leaf), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (!(edx & (1u << 9))) {
        return;
    }

    /*
     * The PC firmware exposes the number of extra CPUs through CMOS.
     */
    uint8_t extra;
    asm volatile("outb %%al, $0x70; inb $0x71, %%al" : "=a"(extra) : "a"(0x5f));
    if (!extra || extra >= kForegroundCpus) {
        return;
    }
    uintptr_t root, flags;
    asm volatile("mov %%cr3, %0; mov %%cr4, %1" : "=r"(root), "=r"(flags));
    MiniOSPcBootCr3 = root;
    MiniOSPcBootCr4 = flags;
    PrepareWorkerGates();
    __builtin_memcpy(
        reinterpret_cast<void*>(0x8000),
        MiniOSPcReset,
        reinterpret_cast<uintptr_t>(MiniOSPcResetEnd) - reinterpret_cast<uintptr_t>(MiniOSPcReset));
    for (unsigned cpu = 1; cpu <= extra; ++cpu) {
        auto& worker = g_workers[cpu - 1];
        auto& tables = g_tables[cpu - 1];
        auto& stacks = g_stacks[cpu - 1];
        __builtin_memcpy(tables.gdt_, MiniOSPcGdt, 48);
        PreparePcTss(
            tables.tss_,
            tables.gdt_ + 48,
            reinterpret_cast<uintptr_t>(stacks.trap_ + sizeof(stacks.trap_)));
        MiniOSPcBootStack = reinterpret_cast<uintptr_t>(stacks.stack_ + sizeof(stacks.stack_));
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        Send(cpu, 0xc500);
        Send(cpu, 0x608);

        /*
         * Do not recycle the boot stack pointer until this CPU has acknowledged it.
         */
        for (unsigned tries = 0; __atomic_load_n(&worker.state_, __ATOMIC_ACQUIRE) != kIdle;
             ++tries) {
            if (tries == 1000000) {
                return;
            }
            asm volatile("pause");
        }
        ++g_count;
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
    Send(cpu, 0x41);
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
    while (__atomic_load_n(&worker.state_, __ATOMIC_ACQUIRE) != kDone) {
        asm volatile("pause");
    }
    return worker.reason_;
}

/**
 * @brief Run one borrowed ring-three context until a trap or timer returns it.
 */
extern "C" [[noreturn]] void MiniOSPcWorker() noexcept {
    using namespace ForegroundFrame;
    const unsigned cpu = Apic(0x20) >> 24;
    if (!cpu || cpu >= kForegroundCpus) {
        for (;;) {
            asm volatile("cli; hlt");
        }
    }
    auto& worker = g_workers[cpu - 1];
    InstallWorkerGates(g_tables[cpu - 1].gdt_);
    Apic(0xf0)  = 0x1ff;
    Apic(0x3e0) = 0xb;
    Apic(0x320) = 0x40;
    __atomic_store_n(&worker.state_, kIdle, __ATOMIC_RELEASE);
    for (;;) {
        while (__atomic_load_n(&worker.state_, __ATOMIC_ACQUIRE) != kRunning) {
            asm volatile("sti; hlt; cli" ::: "memory");
        }
        if (worker.refresh_) {
            asm volatile("mov %0, %%cr3" : : "r"(MiniOSPcBootCr3) : "memory");
        }
        auto* frame = worker.frame_;

        /*
         * QEMU PC local APIC clock at divide-by-one, one millisecond.
         */
        Apic(0x380) = 1000000;
        unsigned reason;
        for (;;) {
            reason = MiniOSPcSlice(frame, g_stacks[cpu - 1].trap_);
            if (reason || frame[kNumber] != static_cast<uintptr_t>(Abi::Syscall::GETTID)) {
                break;
            }
            frame[kResult] = worker.id_;
        }
        Apic(0x380)    = 0;
        worker.reason_ = reason;
        __atomic_store_n(&worker.state_, kDone, __ATOMIC_RELEASE);
    }
}

}  // namespace XOS::MiniOS::Detail
