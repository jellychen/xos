/**
 * @file smp.cc
 * @brief PSCI secondary bring-up and one-shot EL0 worker dispatch on Arm virt.
 */

#include "arch/arm64/smp.h"

#include "kernel/placement.h"

#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/boot-system.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/virt-topology.h"
#include "arch/platform.h"
#include "kernel/console.h"

/**
 * @brief PSCI entry. Firmware provides the private boot record in x0.
 */
extern "C" void MiniOSSecondaryEntry() noexcept;

namespace XOS::MiniOS::Detail {
namespace {

// Workers run EL0, local queries and mailbox handoffs. CPU 0 uses the linker stack.
constexpr size_t kSecondaryStack = 4096;
// Wake a worker without confusing dispatch with the SGI that requests preemption.
constexpr unsigned kDispatchInterrupt = 2;
// This gap is between QEMU's first MiB reserved for the FDT and the linked image.
constexpr uintptr_t kEarlyCpuRam    = 0x40100000;
constexpr uintptr_t kEarlyCpuRamEnd = 0x40200000;
// The first two MiB after the system slot are reserved for the graphical framebuffer.
constexpr uintptr_t kExtraCpuRam = kBootSystemBase + kBootSystemCapacity + 0x200000;

/**
 * @brief Ownership of a mailbox exchanged between the boot CPU and a worker.
 */
enum class Phase : unsigned {
    /**
     * @brief No slice has been published.
     */
    IDLE,
    /**
     * @brief The boot CPU has published work and must retain the address space.
     */
    QUEUED,
    /** @brief This specific lease must leave user mode before the next dispatch. */
    RECALL,
    /**
     * @brief The worker returned to kernel mappings and published its results.
     */
    COMPLETE,
};

/**
 * @brief Boot data, interrupt routing, and an independent stack and mailbox for one CPU.
 */
struct alignas(64) Cpu {
    /**
     * @brief Aligned stack pointer read by the assembly entry before it can use a stack.
     */
    uintptr_t stack_top_;
    /**
     * @brief Dense CPU index read by the assembly entry next to the stack pointer.
     */
    unsigned index_;
    /** @brief Intrusive link on the startup stack, then the scheduler's idle FIFO. */
    unsigned next_idle_;
    /** @brief Dispatched time slices, owned by the boot scheduler. */
    unsigned slices_;
    /** @brief Local system calls completed without returning the slice. */
    unsigned queries_;
    /**
     * @brief Hardware address passed to PSCI and interrupt affinity routing.
     */
    uint64_t affinity_;
    /**
     * @brief GIC target mask or redistributor address, resolved at boot.
     */
    uintptr_t interrupt_target_;
    /**
     * @brief Release/acquire flag set once the CPU can run a slice.
     */
    bool online_;
    /**
     * @brief Release/acquire state governing ownership of the mailbox.
     */
    unsigned phase_;
    /** @brief One-based bucket and chain indices for MPIDR lookup during GIC setup. */
    unsigned affinity_head_;
    unsigned affinity_next_;
    /**
     * @brief Registers and exception details exchanged with the scheduler.
     */
    CpuWork work_;
    /**
     * @brief Kernel stack used by this worker with IRQs masked outside user mode.
     */
    alignas(16) unsigned char stack_[kSecondaryStack];
};

// Keep the first two fields in sync with MiniOSSecondaryEntry and the QEMU RAM allowance.
static_assert(offsetof(Cpu, stack_top_) == 0 && offsetof(Cpu, index_) == 8);
static_assert(sizeof(Cpu) <= MINIOS_CPU_STATE_BYTES);

// The boot CPU owns topology construction before publishing it to the workers.
constinit Cpu*     g_cpus{};
constinit unsigned g_cpuCount = 1;
constinit unsigned g_onlineCount = 1;
constinit unsigned g_nextCpu  = 1;
constinit uint64_t g_bootAffinity{};

// Workers publish themselves once. Only the boot scheduler mutates the idle FIFO.
constinit unsigned g_arrivals{};
// A CPU cannot become idle again before the boot CPU removes its completion.
alignas(64) constinit unsigned g_completed{};
alignas(64) constinit unsigned g_collecting{};

/**
 * @brief Publishes a CPU on a multi-producer stack using its inactive idle link.
 * @return True if this CPU started a new batch and must signal the consumer.
 */
bool PublishCpu(unsigned& queue, unsigned cpu) noexcept {
    unsigned head = __atomic_load_n(&queue, __ATOMIC_RELAXED);
    do {
        g_cpus[cpu].next_idle_ = head;
    } while (!__atomic_compare_exchange_n(
        &queue, &head, cpu, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
    return head == 0;
}
constinit unsigned g_idleHead{};
constinit unsigned g_idleTail{};

/** @brief Returns one idle CPU to the end of the round-robin queue. */
void AddIdleCpu(unsigned cpu) noexcept {
    g_cpus[cpu].next_idle_ = 0;
    if (g_idleTail) {
        g_cpus[g_idleTail].next_idle_ = cpu;
    } else {
        g_idleHead = cpu;
    }
    g_idleTail = cpu;
}

/**
 * @brief Mixes all four affinity bytes into the boot-time CPU index.
 */
Cpu& AffinityBucket(uint64_t affinity) noexcept {
    const uint64_t mixed = (affinity ^ (affinity >> 16) ^ (affinity >> 32)) * 0x9e3779b97f4a7c15ull;
    return g_cpus[(mixed >> 32) % g_cpuCount];
}

/**
 * @brief Counts secondary CPU nodes without tying the allocation to an Aff0 field width.
 * @param affinity Hardware affinity from a CPU node.
 */
void CountCpu(uint64_t affinity) noexcept {
    g_cpuCount += affinity != g_bootAffinity;
}

/**
 * @brief Assigns a dense identifier and a private kernel stack to a secondary CPU.
 * @param affinity Hardware affinity from a CPU node.
 */
void AddCpu(uint64_t affinity) noexcept {
    if (affinity != g_cpus[0].affinity_) {
        Cpu& cpu       = g_cpus[g_nextCpu];
        cpu.affinity_  = affinity;
        cpu.index_     = g_nextCpu++;
        cpu.stack_top_ = reinterpret_cast<uintptr_t>(cpu.stack_ + sizeof(cpu.stack_));
    }
}

/**
 * @brief Waits for a targeted dispatch IRQ while idle and acknowledges any late IRQ.
 * @param cpu Current worker's boot data and mailbox.
 * @return True to run the queued slice, or false if it was interrupted before entering EL0.
 */
bool WaitForSlice(const Cpu& cpu) noexcept {
    for (;;) {
        const auto phase = static_cast<Phase>(__atomic_load_n(&cpu.phase_, __ATOMIC_ACQUIRE));
        if (phase == Phase::QUEUED || phase == Phase::RECALL) {
            return phase == Phase::QUEUED;
        }
        // A late SGI from an old slice is only a wakeup, never a new recall request.
        asm volatile("wfi" ::: "memory");
        EndVirtInterrupt(BeginVirtInterrupt());
    }
}

/**
 * @brief Deasserts this CPU's virtual time-slice interrupt.
 */
void StopWorkerTimer() noexcept {
    asm volatile("msr cntv_ctl_el0, xzr; isb" ::: "memory");
}

/**
 * @brief Arms a ten-millisecond bound on a secondary CPU's EL0 slice.
 */
void ArmWorkerTimer() noexcept {
    asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                 :
                 : "r"(CounterInterval(1) / 100), "r"(1ull)
                 : "memory");
}

}  // namespace

/**
 * @brief Sizes and initializes the secondary boot records before the MMU starts.
 * @return True if the machine has enough RAM for all declared CPUs.
 */
bool InitializeCpuTopology() noexcept {
    if (!ReadVirtTopology()) {
        return false;
    }
    g_bootAffinity = HardwareCpuAffinity();
    VisitVirtCpus(CountCpu);
    const size_t bytes = g_cpuCount * sizeof(Cpu);
    uintptr_t    base  = kEarlyCpuRam;
    if (bytes > kEarlyCpuRamEnd - kEarlyCpuRam) {
        base = kExtraCpuRam;
    }
    if (base >= VirtRamEnd() || bytes > VirtRamEnd() - base) {
        return false;
    }
    g_cpus              = new (reinterpret_cast<void*>(base)) Cpu[g_cpuCount]{};
    g_cpus[0].affinity_ = g_bootAffinity;
    g_cpus[0].online_   = true;
    VisitVirtCpus(AddCpu);
    for (unsigned i = 0; i < g_cpuCount; ++i) {
        Cpu& bucket = AffinityBucket(g_cpus[i].affinity_);
        g_cpus[i].affinity_next_ = bucket.affinity_head_;
        bucket.affinity_head_ = i + 1;
    }
    return true;
}

/**
 * @brief Returns the number of logical CPU slots allocated by firmware discovery.
 * @return Count including the boot CPU and any offline CPU.
 */
unsigned CpuCount() noexcept {
    return g_cpuCount;
}

/** @brief Counts online CPUs without traversing the CPU array. */
unsigned OnlineCpuCount() noexcept {
    return __atomic_load_n(&g_onlineCount, __ATOMIC_ACQUIRE);
}

/** @brief Resolves a hardware affinity without scanning all CPUs for each GIC frame. */
unsigned CpuForAffinity(uint64_t affinity) noexcept {
    unsigned id = AffinityBucket(affinity).affinity_head_;
    while (id) {
        const Cpu& cpu = g_cpus[id - 1];
        if (cpu.affinity_ == affinity) {
            return id - 1;
        }
        id = cpu.affinity_next_;
    }
    return g_cpuCount;
}

/**
 * @brief Keeps the frame allocator above the framebuffer and any secondary CPU records.
 * @return Exclusive end of the reserved boot layout.
 */
uintptr_t CpuStorageEnd() noexcept {
    const uintptr_t end = reinterpret_cast<uintptr_t>(g_cpus + g_cpuCount);
    return end > kExtraCpuRam ? end : kExtraCpuRam;
}

/**
 * @brief Reads the logical CPU identifier installed by the assembly entry.
 * @return Dense index into the boot CPU table.
 */
unsigned CpuIndex() noexcept {
    uint64_t index;
    asm volatile("mrs %0, tpidrro_el0" : "=r"(index));
    return static_cast<unsigned>(index);
}

/**
 * @brief Starts every secondary before waiting for their independent initialization.
 */
void StartSecondaryCpus() noexcept {
    if (g_cpuCount == 1) {
        return;
    }
    if (!HasVirtPsci()) {
        WriteText("MiniOS: no PSCI CPU_ON for discovered CPUs\n");
        return;
    }
    asm volatile("dsb sy" ::: "memory");
    unsigned accepted = 1;
    for (unsigned cpu = 1; cpu < g_cpuCount; ++cpu) {
        const int status = StartVirtCpu(
            g_cpus[cpu].affinity_,
            reinterpret_cast<uintptr_t>(MiniOSSecondaryEntry),
            reinterpret_cast<uintptr_t>(&g_cpus[cpu]));
        if (status == 0) {
            ++accepted;
        }
    }
    const uint64_t deadline = CounterNow() + CounterInterval(2);
    for (;;) {
        const unsigned online = OnlineCpuCount();
        if (online >= accepted || CounterNow() >= deadline) {
            if (online != g_cpuCount) {
                WriteText("MiniOS: CPUs online ");
                WriteNumber(online);
                WriteCharacter('/');
                WriteNumber(g_cpuCount);
                WriteCharacter('\n');
            }
            return;
        }
        asm volatile("yield");
    }
}

/**
 * @brief Acquires a CPU's acknowledgement of private EL1 setup.
 * @param cpu Logical CPU index.
 * @return True when the CPU accepts work and interrupts.
 */
bool IsCpuOnline(unsigned cpu) noexcept {
    return __atomic_load_n(&g_cpus[cpu].online_, __ATOMIC_ACQUIRE);
}

/** @brief Imports newly online workers once and peeks at the next idle CPU in constant time. */
unsigned FindIdleCpu() noexcept {
    if (__atomic_load_n(&g_arrivals, __ATOMIC_ACQUIRE)) {
        unsigned cpu = __atomic_exchange_n(&g_arrivals, 0, __ATOMIC_ACQUIRE);
        while (cpu) {
            const unsigned next = g_cpus[cpu].next_idle_;
            AddIdleCpu(cpu);
            cpu = next;
        }
    }
    return g_idleHead;
}

void PrintWorkerStatistics() noexcept {
    unsigned online  = 0;
    unsigned slices  = 0;
    unsigned queries = 0;
    for (unsigned cpu = 1; cpu < g_cpuCount; ++cpu) {
        online += IsCpuOnline(cpu);
        slices += g_cpus[cpu].slices_;
        queries += __atomic_load_n(&g_cpus[cpu].queries_, __ATOMIC_RELAXED);
    }
    WriteText("workers online ");
    WriteNumber(online);
    WriteText(" slices ");
    WriteNumber(slices);
    WriteText(" local calls ");
    WriteNumber(queries);
    WriteCharacter('\n');
}

/**
 * @brief Reads the firmware address of a specific logical CPU.
 * @param cpu Logical CPU index.
 * @return Architecture-defined MPIDR affinity.
 */
uint64_t CpuAffinity(unsigned cpu) noexcept {
    return g_cpus[cpu].affinity_;
}

/**
 * @brief Stores the controller's routing target for a CPU before it comes online.
 * @param cpu Logical CPU index.
 * @param target Controller-specific target.
 */
void SetCpuInterruptTarget(unsigned cpu, uintptr_t target) noexcept {
    g_cpus[cpu].interrupt_target_ = target;
}

/**
 * @brief Returns the resolved interrupt target after CPU bring-up.
 * @param cpu Logical CPU index.
 * @return Target stored by GIC initialization.
 */
uintptr_t CpuInterruptTarget(unsigned cpu) noexcept {
    return g_cpus[cpu].interrupt_target_;
}

/**
 * @brief Requests worker preemption or wakes the boot scheduler.
 * @param cpu Logical destination.
 */
void RecallCpuWork(unsigned cpu) noexcept {
    unsigned expected = static_cast<unsigned>(Phase::QUEUED);
    if (__atomic_compare_exchange_n(&g_cpus[cpu].phase_, &expected,
            static_cast<unsigned>(Phase::RECALL), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
        SendVirtSgi(kWorkerInterrupt, cpu);
    }
}

/**
 * @brief Publishes work data before notifying the sleeping CPU.
 * @param cpu Secondary CPU index.
 * @param owner Scheduler context retained until collection.
 * @param space Stable borrowed user mappings.
 * @param frame Staged user registers.
 * @param fpsimd Staged FP and SIMD registers.
 * @param identity Stable ID and ABI information for local queries.
 */
void QueueCpuWork(
    unsigned                 cpu,
    Thread&                  owner,
    const AddressSpace&      space,
    const UserContext&       frame,
    const FpsimdContext&     fpsimd,
    const UserQueryIdentity& identity) noexcept {
    g_idleHead = g_cpus[cpu].next_idle_;
    if (!g_idleHead) {
        g_idleTail = 0;
    }
    ++g_cpus[cpu].slices_;
    CpuWork& work     = g_cpus[cpu].work_;
    work.owner_       = &owner;
    work.space_       = &space;
    work.identity_    = identity;
    __builtin_memcpy_inline(&work.frame_, &frame, sizeof(frame));
    work.fpsimd_      = fpsimd;
    work.run_ticks_   = 0;
    work.synchronous_ = false;
    work.expired_     = false;
    __atomic_store_n(&g_cpus[cpu].phase_, static_cast<unsigned>(Phase::QUEUED), __ATOMIC_RELEASE);
    SendVirtSgi(kDispatchInterrupt, cpu);
}

/**
 * @brief Detaches a batch with one acquire operation before reusing any CPU link.
 * @return Next completed CPU index, or zero.
 */
unsigned TakeCompletedCpu() noexcept {
    if (!g_collecting && __atomic_load_n(&g_completed, __ATOMIC_ACQUIRE)) {
        g_collecting = __atomic_exchange_n(&g_completed, 0, __ATOMIC_ACQUIRE);
    }
    const unsigned cpu = g_collecting;
    if (cpu) {
        g_collecting = g_cpus[cpu].next_idle_;
    }
    return cpu;
}

/**
 * @brief Exposes a completed work result only after the CPU stopped using its user mappings.
 * @param cpu Secondary CPU index.
 * @return Result or null while still in progress.
 */
const CpuWork* CompletedCpuWork(unsigned cpu) noexcept {
    return __atomic_load_n(&g_cpus[cpu].phase_, __ATOMIC_ACQUIRE) ==
                   static_cast<unsigned>(Phase::COMPLETE)
               ? &g_cpus[cpu].work_
               : nullptr;
}

/**
 * @brief Releases the mailbox after the scheduler has copied its contents.
 * @param cpu Secondary CPU whose slice was collected.
 */
void ReleaseCpuWork(unsigned cpu) noexcept {
    __atomic_store_n(&g_cpus[cpu].phase_, static_cast<unsigned>(Phase::IDLE), __ATOMIC_RELEASE);
    AddIdleCpu(cpu);
}

/**
 * @brief Handles a local syscall or captures the trap that finished a worker slice.
 * @param frame Interrupted user registers.
 * @param irq True for an interrupt rather than a synchronous exception.
 * @return True if the boot CPU needs the result of this slice.
 */
bool RecordWorkerTrap(UserContext& frame, bool irq) noexcept {
    CpuWork& work = g_cpus[CpuIndex()].work_;
    if (irq) {
        const unsigned token     = BeginVirtInterrupt();
        const unsigned interrupt = token & 0x3ff;
        const bool stale = interrupt == kWorkerInterrupt &&
            __atomic_load_n(&g_cpus[CpuIndex()].phase_, __ATOMIC_ACQUIRE) !=
                static_cast<unsigned>(Phase::RECALL);
        if (interrupt == kDispatchInterrupt || stale) {
            EndVirtInterrupt(token);
            return false;
        }
        StopWorkerTimer();
        work.expired_ = interrupt == kVirtualTimerIrq;
        EndVirtInterrupt(token);
    } else {
        uint64_t syndrome;
        asm volatile("mrs %0, esr_el1" : "=r"(syndrome));
        if ((syndrome >> 26) == 0x15 && TryUserQuery(work.identity_, *work.space_, frame)) {
            auto& queries = g_cpus[CpuIndex()].queries_;
            __atomic_store_n(
                &queries, __atomic_load_n(&queries, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
            // Retain the current time slice, page tables and FP register ownership.
            return false;
        }
        StopWorkerTimer();
        work.syndrome_ = syndrome;
        asm volatile("mrs %0, far_el1" : "=r"(work.fault_));
        work.synchronous_ = true;
    }
    work.run_ticks_ = CounterNow() - work.run_ticks_;
    __builtin_memcpy_inline(&work.frame_, &frame, sizeof(frame));
    CaptureFpsimd(work.fpsimd_);
    return true;
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Runs one leased user slice at a time and publishes its completion.
 */
extern "C" [[noreturn]] void MiniOSSecondaryMain() noexcept {
    using namespace XOS::MiniOS::Detail;

    const unsigned cpu = CpuIndex();
    if (cpu == 0 || cpu >= CpuCount()) {
        HaltCpu();
    }
    InitializeCpuMemory();
    if (!InitializeVirtCpuInterface()) {
        HaltCpu();
    }
    EnableVirtInterrupt(kVirtualTimerIrq);
    EnableVirtInterrupt(kWorkerInterrupt);
    EnableVirtInterrupt(kDispatchInterrupt);
    StopWorkerTimer();
    __atomic_store_n(&g_cpus[cpu].online_, true, __ATOMIC_RELEASE);
    Cpu&     local = g_cpus[cpu];
    PublishCpu(g_arrivals, cpu);
    __atomic_fetch_add(&g_onlineCount, 1u, __ATOMIC_RELEASE);
    for (;;) {
        if (WaitForSlice(local)) {
            CpuWork& work = local.work_;
            work.space_->Activate();
            InstallFpsimd(work.fpsimd_);
            ArmWorkerTimer();
            work.run_ticks_ = CounterNow();
            MiniOSEnterUser(&work.frame_);
            ActivateKernelMemory();
        }
        __atomic_store_n(&local.phase_, static_cast<unsigned>(Phase::COMPLETE), __ATOMIC_RELEASE);
        if (PublishCpu(g_completed, cpu)) {
            // One SGI wakes the consumer for the entire batch, including masked VM waits.
            SendVirtSgi(kWorkerInterrupt, 0);
        }
    }
}
