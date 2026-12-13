/**
 * @file smp.cc
 * @brief PSCI secondary bring-up and per-CPU EL0 scheduling on Arm virt.
 */

#include "arch/arm64/smp.h"

#include "kernel/placement.h"

#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/boot-system.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/fpsimd.h"
#include "arch/arm64/user-query.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/virt-topology.h"
#include "arch/platform.h"
#include "kernel/console.h"
#include "fs/file-system.h"
#include "abi/syscall.h"
#include "compat/aarch64/call.h"
#include "process/futex.h"
#include "process/idle-queue.h"
#include "process/signal.h"
#include "process/task.h"
#include "process/worker-queue.h"

/**
 * @brief PSCI entry. Firmware provides the private boot record in x0.
 */
extern "C" void MiniOSSecondaryEntry() noexcept;

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Workers run EL0, local queries and mailbox handoffs. CPU 0 uses the linker stack.
 */
constexpr size_t kSecondaryStack = 4096;

/*
 * Wake a worker without confusing dispatch with the SGI that requests preemption.
 */
constexpr unsigned kDispatchInterrupt = 2;

/*
 * This gap is between QEMU's first MiB reserved for the FDT and the linked image.
 */
constexpr uintptr_t kEarlyCpuRam    = 0x40100000;
constexpr uintptr_t kEarlyCpuRamEnd = 0x40200000;

/*
 * The first two MiB after the system slot are reserved for the graphical framebuffer.
 */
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

    /**
     * @brief This specific lease must leave user mode before the next dispatch.
     */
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

    /**
     * @brief Intrusive link for startup, staging and completion, never the idle ring.
     */
    unsigned next_idle_;

    /**
     * @brief Dispatched time slices, owned by the boot scheduler.
     */
    unsigned slices_;

    /**
     * @brief Local system calls completed without returning the slice.
     */
    unsigned queries_;

    /**
     * @brief Signal mask operations completed without handing back the queue.
     */
    unsigned masks_;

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

    /**
     * @brief One-based bucket and chain indices for MPIDR lookup during GIC setup.
     */
    unsigned affinity_head_;

    /**
     * @brief Next CPU index in the affinity lookup bucket.
     */
    unsigned affinity_next_;

    /**
     * @brief Runnable leases, local start tick and elapsed timer expirations in this batch.
     */
    WorkerQueue queue_;

    /**
     * @brief Counter value at the start of the current execution slice.
     */
    uint64_t started_;

    /**
     * @brief Number of time slices ended by timer expiration.
     */
    unsigned expirations_;

    /**
     * @brief Worker-owned cumulative switches on timer expiry and voluntary yield.
     */
    unsigned rotations_;

    /**
     * @brief Number of voluntary yields recorded on this CPU.
     */
    unsigned yields_;

    /**
     * @brief Completed yields returned to global scheduling without syscall replay.
     */
    unsigned returned_yields_;

    /**
     * @brief Private anonymous memory syscalls handled without leaving this CPU.
     */
    unsigned mappings_;

    /**
     * @brief Positioned reads completed from the read-only system volume.
     */
    unsigned reads_;

    /**
     * @brief Private futex waits queued on this CPU.
     */
    unsigned parks_;

    /**
     * @brief Contended batches handed back early to populate idle CPUs.
     */
    unsigned balances_;

    /**
     * @brief Idle FIFO slot independent of this CPU's own scheduling state.
     */
    unsigned idle_cpu_;

    /**
     * @brief Published by a donor after this CPU's mailbox has been queued.
     */
    Thread* incoming_;

    /**
     * @brief One reusable page, reclaimable by any CPU on memory pressure.
     */
    uintptr_t free_frame_;

    /**
     * @brief Kernel stack used by this worker with IRQs masked outside user mode.
     */
    alignas(16) unsigned char stack_[kSecondaryStack];
};

/*
 * Keep the first two fields in sync with MiniOSSecondaryEntry and the QEMU RAM allowance.
 */
static_assert(offsetof(Cpu, stack_top_) == 0 && offsetof(Cpu, index_) == 8);
static_assert(sizeof(Cpu) <= MINIOS_CPU_STATE_BYTES);

/*
 * The boot CPU owns topology construction before publishing it to the workers.
 */
constinit Cpu*     g_cpus{};
constinit unsigned g_cpuCount    = 1;
constinit unsigned g_onlineCount = 1;
constinit unsigned g_nextCpu     = 1;
constinit uint64_t g_bootAffinity{};

/*
 * Workers publish themselves once. Only the boot scheduler mutates the idle FIFO.
 */
constinit unsigned g_arrivals{};

/*
 * A CPU cannot become idle again before the boot CPU removes its completion.
 */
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

alignas(64) constinit IdleQueue<Cpu> g_idle{};

/**
 * @brief Unpublished ordinary queues, linked with the temporarily unused idle link.
 * @details One ten-millisecond dispatch permits up to ten one-millisecond quanta.
 * Remaining work stays globally eligible. Real-time threads always get a whole interval.
 */
constexpr unsigned kDispatchMillis = 10;
constinit unsigned g_stagedHead{};
constinit unsigned g_stagedTail{};
constinit unsigned g_firstOrdinary{};
constinit unsigned g_nextQueue{};

/**
 * @brief A lone worker may retain its CPU on yield while the global queue has no peer.
 * @details A hint only. New higher priorities use recall and the timer remains armed.
 */
constinit bool g_backlog{};

/*
 * CPU 0 tracks the number of queued peers beyond the active contexts.
 */
constinit unsigned g_peers{};
constinit unsigned g_migrations{};
constinit unsigned g_recalls{};
constinit unsigned g_peakTransfers{};

/**
 * @brief Charges the current worker interval and preserves all user registers.
 * @param local Current CPU, with interrupts masked.
 * @param thread Running thread about to stop or rotate.
 * @param frame Interrupted user register bank.
 */
void SaveWorkerContext(Cpu& local, Thread& thread, const UserContext& frame) noexcept {
    const uint64_t now = CounterNow();
    thread.slice_ticks_ += now - local.started_;
    local.started_ = now;
    __builtin_memcpy_inline(&thread.frame_, &frame, sizeof(frame));
    CaptureFpsimd(thread.fpsimd_);
}

/**
 * @brief Reserves distinct idle CPUs for saved peers without moving the active bank.
 * @param local Donor with at least two ordinary contexts and interrupts masked.
 */
void DonatePeers(Cpu& local) noexcept {
    const auto range = g_idle.Claim(local.queue_.Size() - 1);
    for (unsigned i = 0; i < range.count_; ++i) {
        /*
         * Never wait for another CPU or allocate while holding a reservation.
         */
        const unsigned cpu    = g_idle.At(range.first_ + i);
        Cpu&           target = g_cpus[cpu];
        Thread&        peer   = local.queue_.TakePeer();
        peer.lease_page_      = 0;
        target.expirations_   = 0;
        target.queue_.Push(peer);
        __atomic_store_n(&target.phase_, static_cast<unsigned>(Phase::QUEUED), __ATOMIC_RELEASE);
        __atomic_store_n(&target.incoming_, &peer, __ATOMIC_RELEASE);
        SendVirtSgi(kDispatchInterrupt, cpu);
    }
}

/*
 * Only one contended queue should break its batch for each idle request.
 * The usual completion handoff still owns the registers, links and page tables.
 */
constinit bool g_idleRequest{};

/**
 * @brief Claims a request without writing the shared cache line in the common case.
 */
bool TakeIdleRequest() noexcept {
    return __atomic_load_n(&g_idleRequest, __ATOMIC_RELAXED) &&
           __atomic_exchange_n(&g_idleRequest, false, __ATOMIC_RELAXED);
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

        /*
         * A late SGI from an old slice is only a wakeup, never a new recall request.
         */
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
 * @brief Arms the local one-shot timer for the smaller of a quantum and remaining budget.
 * @param ticks Physical counter ticks until preemption.
 */
void ArmWorkerTimer(uint64_t ticks) noexcept {
    asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                 :
                 : "r"(ticks), "r"(1ull)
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
    g_cpus = new (reinterpret_cast<void*>(base)) Cpu[g_cpuCount]{};
    g_idle.Initialize(g_cpus, g_cpuCount);
    g_cpus[0].affinity_ = g_bootAffinity;
    g_cpus[0].online_   = true;
    VisitVirtCpus(AddCpu);
    for (unsigned i = 0; i < g_cpuCount; ++i) {
        Cpu& bucket              = AffinityBucket(g_cpus[i].affinity_);
        g_cpus[i].affinity_next_ = bucket.affinity_head_;
        bucket.affinity_head_    = i + 1;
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

/**
 * @brief Counts online CPUs without traversing the CPU array.
 */
unsigned OnlineCpuCount() noexcept {
    return __atomic_load_n(&g_onlineCount, __ATOMIC_ACQUIRE);
}

/**
 * @brief Resolves a hardware affinity without scanning all CPUs for each GIC frame.
 */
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

/**
 * @brief Imports newly online workers once and peeks at the next idle CPU in constant time.
 */
unsigned FindIdleCpu() noexcept {
    if (__atomic_load_n(&g_arrivals, __ATOMIC_ACQUIRE)) {
        unsigned cpu = __atomic_exchange_n(&g_arrivals, 0, __ATOMIC_ACQUIRE);
        while (cpu) {
            const unsigned next = g_cpus[cpu].next_idle_;
            g_idle.Push(cpu);
            cpu = next;
        }
    }
    return g_idle.Front();
}

uintptr_t& CpuFrameSlot(unsigned cpu) noexcept {
    return g_cpus[cpu].free_frame_;
}

void PrintWorkerStatistics() noexcept {
    unsigned online    = 0;
    unsigned slices    = 0;
    unsigned queries   = 0;
    unsigned masks     = 0;
    unsigned rotations = 0;
    unsigned yields    = 0;
    unsigned returned  = 0;
    unsigned mappings  = 0;
    unsigned reads     = 0;
    unsigned parks     = 0;
    unsigned balances  = 0;
    for (unsigned cpu = 1; cpu < g_cpuCount; ++cpu) {
        online += IsCpuOnline(cpu);
        parks += __atomic_load_n(&g_cpus[cpu].parks_, __ATOMIC_RELAXED);
        reads += __atomic_load_n(&g_cpus[cpu].reads_, __ATOMIC_RELAXED);
        balances += __atomic_load_n(&g_cpus[cpu].balances_, __ATOMIC_RELAXED);
        mappings += __atomic_load_n(&g_cpus[cpu].mappings_, __ATOMIC_RELAXED);
        slices += g_cpus[cpu].slices_;
        queries += __atomic_load_n(&g_cpus[cpu].queries_, __ATOMIC_RELAXED);
        masks += __atomic_load_n(&g_cpus[cpu].masks_, __ATOMIC_RELAXED);
        rotations += __atomic_load_n(&g_cpus[cpu].rotations_, __ATOMIC_RELAXED);
        yields += __atomic_load_n(&g_cpus[cpu].yields_, __ATOMIC_RELAXED);
        returned += __atomic_load_n(&g_cpus[cpu].returned_yields_, __ATOMIC_RELAXED);
    }
    WriteText("workers online ");
    WriteNumber(online);
    WriteText(" slices ");
    WriteNumber(slices);
    WriteText(" rotations ");
    WriteNumber(rotations);
    WriteText(" yields ");
    WriteNumber(yields);
    WriteText(" returned ");
    WriteNumber(returned);
    WriteText(" balances ");
    WriteNumber(balances);
    WriteText(" migrations ");
    WriteNumber(g_migrations);
    WriteText(" batch-peak ");
    WriteNumber(g_peakTransfers);
    WriteText(" preads ");
    WriteNumber(reads);
    WriteText(" parks ");
    WriteNumber(parks);
    WriteText(" mappings ");
    WriteNumber(mappings);
    WriteText(" masks ");
    WriteNumber(masks);
    WriteText(" recalls ");
    WriteNumber(g_recalls);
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
    if (__atomic_compare_exchange_n(
            &g_cpus[cpu].phase_,
            &expected,
            static_cast<unsigned>(Phase::RECALL),
            false,
            __ATOMIC_ACQ_REL,
            __ATOMIC_RELAXED)) {
        ++g_recalls;
        SendVirtSgi(kWorkerInterrupt, cpu);
    }
}

/**
 * @brief Prefers any idle CPU before sharing a worker's time among ordinary threads.
 * @param priority Priority of the next runnable thread.
 * @return Eligible worker or zero when this dispatch interval is full.
 */
unsigned SelectWorker(unsigned priority) noexcept {
    if (const unsigned idle = FindIdleCpu()) {
        return idle;
    }
    if (priority || !g_nextQueue || g_cpus[g_nextQueue].queue_.Size() >= kDispatchMillis) {
        return 0;
    }

    return g_nextQueue;
}

/**
 * @brief Stages runnable threads in priority order and spreads overflow cyclically.
 * @param cpu Selected idle worker or the next staged ordinary queue.
 * @param thread Context removed from the global queue by the caller.
 */
void QueueCpuWork(unsigned cpu, Thread& thread) noexcept {
    Cpu& local = g_cpus[cpu];
    if (!local.queue_.Size()) {
        g_idle.Pop();
        local.next_idle_ = 0;
        if (g_stagedTail) {
            g_cpus[g_stagedTail].next_idle_ = cpu;
        } else {
            g_stagedHead = cpu;
        }
        g_stagedTail = cpu;
        if (!thread.priority_ && !g_nextQueue) {
            g_firstOrdinary = g_nextQueue = cpu;
        }
        local.expirations_ = 0;
    } else {
        /*
         * Priority order makes all ordinary queues one contiguous suffix.
         */
        g_nextQueue = local.next_idle_ ? local.next_idle_ : g_firstOrdinary;
    }
    thread.slice_ticks_ = 0;
    local.queue_.Push(thread);
}

/**
 * @brief Transfers ownership of complete queues before sending their wakeups.
 * @param backlog True if there is still a runnable peer on the scheduler CPU.
 * @param sleeping True when CPU 0 can also receive returned work.
 */
void DispatchWorkers(bool backlog, bool sleeping) noexcept {
    const bool idle = !backlog && sleeping && !g_idle.Front();
    if (__atomic_load_n(&g_idleRequest, __ATOMIC_RELAXED) != idle) {
        __atomic_store_n(&g_idleRequest, idle, __ATOMIC_RELAXED);
    }
    if (__atomic_load_n(&g_backlog, __ATOMIC_RELAXED) != backlog) {
        __atomic_store_n(&g_backlog, backlog, __ATOMIC_RELAXED);
    }
    while (g_stagedHead) {
        const unsigned cpu   = g_stagedHead;
        Cpu&           local = g_cpus[cpu];
        g_stagedHead         = local.next_idle_;
        ++local.slices_;
        g_peers += local.queue_.Size() - 1;
        __atomic_store_n(&local.phase_, static_cast<unsigned>(Phase::QUEUED), __ATOMIC_RELEASE);
        SendVirtSgi(kDispatchInterrupt, cpu);
    }
    g_firstOrdinary = g_nextQueue = g_stagedTail = 0;
    if (!backlog) {
        g_idle.Offer(g_peers);
    }
}

void FinishWorkerMigration() noexcept {
    const unsigned moved = g_idle.Close([](unsigned cpu) noexcept {
        Cpu&    target = g_cpus[cpu];
        Thread* peer;
        while (!(peer = __atomic_load_n(&target.incoming_, __ATOMIC_ACQUIRE))) {
            asm volatile("yield");
        }

        /*
         * Even an already completed destination must be reconciled before
         * collection or recall follows the lease to its current CPU.
         */
        peer->leased_cpu_ = cpu;
        __atomic_store_n(&target.incoming_, static_cast<Thread*>(nullptr), __ATOMIC_RELAXED);
        ++target.slices_;
    });
    g_peers -= moved;
    g_migrations += moved;
    if (moved > g_peakTransfers) {
        g_peakTransfers = moved;
    }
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
 * @brief Checks the worker publication flag without accessing borrowed registers.
 * @param cpu Secondary CPU index.
 * @return True when the queue can be acquired for collection.
 */
bool CompletedCpuWork(unsigned cpu) noexcept {
    return __atomic_load_n(&g_cpus[cpu].phase_, __ATOMIC_ACQUIRE) ==
           static_cast<unsigned>(Phase::COMPLETE);
}

/**
 * @brief Takes a returned thread from the completed CPU.
 * @param cpu CPU acquired through the completion stack.
 * @return Detached thread or null.
 */
Thread* PopCpuWork(unsigned cpu) noexcept {
    WorkerQueue& queue = g_cpus[cpu].queue_;
    if (queue.Size() > 1) {
        --g_peers;
    }
    return queue.Pop();
}

/**
 * @brief Recycles a CPU after its last context has been collected.
 * @param cpu Secondary CPU whose queue is empty.
 * @return Timer expirations to charge to the current foreground session.
 */
unsigned ReleaseCpuWork(unsigned cpu) noexcept {
    const unsigned expirations = g_cpus[cpu].expirations_;
    __atomic_store_n(&g_cpus[cpu].phase_, static_cast<unsigned>(Phase::IDLE), __ATOMIC_RELEASE);
    g_idle.Push(cpu);
    return expirations;
}

/**
 * @brief Handles a local syscall or captures the trap that finished a worker slice.
 * @param frame Interrupted user registers.
 * @param irq True for an interrupt rather than a synchronous exception.
 * @return Next register frame or null to leave user execution.
 */
const UserContext* RecordWorkerTrap(UserContext& frame, bool irq) noexcept {
    Cpu&    local  = g_cpus[CpuIndex()];
    Thread& thread = local.queue_.Current();
    if (irq) {
        const unsigned token     = BeginVirtInterrupt();
        const unsigned interrupt = token & 0x3ff;
        const bool     stale =
            interrupt == kWorkerInterrupt && __atomic_load_n(&local.phase_, __ATOMIC_ACQUIRE) !=
                                                 static_cast<unsigned>(Phase::RECALL);
        if (interrupt == kDispatchInterrupt || stale) {
            EndVirtInterrupt(token);
            return &frame;
        }
        StopWorkerTimer();
        local.expirations_ += interrupt == kVirtualTimerIrq;
        EndVirtInterrupt(token);
    } else {
        uint64_t syndrome;
        asm volatile("mrs %0, esr_el1" : "=r"(syndrome));
        const Process& process = *thread.process_;
        const bool     syscall = (syndrome >> 26) == 0x15;
        if (syscall && IsUserYield(process.compat_abi_, frame.registers_[8]) && !thread.priority_) {
            frame.registers_[0] = 0;
            __atomic_fetch_add(&local.yields_, 1u, __ATOMIC_RELAXED);
            if (local.queue_.Size() > 1) {
                DonatePeers(local);
            }
            if (local.queue_.Size() == 1) {
                if (!__atomic_load_n(&g_backlog, __ATOMIC_RELAXED)) {
                    return &frame;
                }

                /*
                 * No local peer. Return a completed syscall so this context
                 * can compete for any CPU without replaying the trap on CPU 0.
                 */
                StopWorkerTimer();
                thread.yielded_ = true;
                __atomic_fetch_add(&local.returned_yields_, 1u, __ATOMIC_RELAXED);
                SaveWorkerContext(local, thread, frame);
                return nullptr;
            }

            /*
             * Donate the rest of this quantum to the next context. The armed timer
             * and recall interrupt still bound execution even under repeated yields.
             */
            SaveWorkerContext(local, thread, frame);
            local.queue_.Rotate();
            __atomic_fetch_add(&local.rotations_, 1u, __ATOMIC_RELAXED);
            Thread& next = local.queue_.Current();
            if (next.process_ != thread.process_) {
                next.process_->space_.Activate();
            }
            InstallFpsimd(next.fpsimd_);
            return &next.frame_;
        }

        const auto mask = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::SIGMASK)
                                              : static_cast<uint64_t>(Abi::Syscall::SIGMASK);
        if (syscall && frame.registers_[8] == mask &&
            TryWorkerSignalMask(thread, frame.registers_)) {
            __atomic_fetch_add(&local.masks_, 1u, __ATOMIC_RELAXED);
            return &frame;
        }
        if (syscall && TryUserQuery(thread, frame)) {
            __atomic_fetch_add(&local.queries_, 1u, __ATOMIC_RELAXED);
            return &frame;
        }

        const auto pread = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::PREAD)
                                               : static_cast<uint64_t>(Abi::Syscall::PREAD);
        if (syscall && !thread.cancel_pc_ && frame.registers_[8] == pread &&
            TryReadRom(process, frame.registers_)) {
            __atomic_fetch_add(&local.reads_, 1u, __ATOMIC_RELAXED);
            return &frame;
        }
        if (syscall && IsUserFutex(process.compat_abi_, frame.registers_[8]) &&
            TryWorkerFutex(thread, frame.registers_)) {
            if (!thread.worker_wait_) {
                return &frame;
            }
            __atomic_fetch_add(&local.parks_, 1u, __ATOMIC_RELAXED);
            StopWorkerTimer();
            SaveWorkerContext(local, thread, frame);
            return nullptr;
        }
        if (syscall && !process.space_.NeedsPager() && TryWorkerMapping(thread, frame)) {
            __atomic_fetch_add(&local.mappings_, 1u, __ATOMIC_RELAXED);
            return &frame;
        }
        StopWorkerTimer();
        thread.remote_syndrome_ = syndrome;
        asm volatile("mrs %0, far_el1" : "=r"(thread.remote_fault_));
        thread.remote_trap_ = true;
    }
    SaveWorkerContext(local, thread, frame);
    return nullptr;
}

/**
 * @brief Executes a bounded local round robin before returning ownership to CPU 0.
 * @param local Worker with a nonempty queue and an acquired dispatch.
 */
void RunWorkerQueue(Cpu& local) noexcept {
    const uint64_t budget    = CounterInterval(1) * kDispatchMillis / 1000;
    const uint64_t quantum   = budget / local.queue_.Size();
    const uint64_t deadline  = CounterNow() + budget;
    uint64_t       remaining = budget;
    for (;;) {
        Thread& thread = local.queue_.Current();
        thread.process_->space_.Activate();
        InstallFpsimd(thread.fpsimd_);
        ArmWorkerTimer(remaining < quantum ? remaining : quantum);
        local.started_ = CounterNow();
        MiniOSEnterUser(&thread.frame_);

        /*
         * A nonlocal syscall, a fault or a recall must hand back every borrowed mapping.
         * A yield never renews the batch deadline, even under continuous contention.
         */
        const uint64_t now = CounterNow();
        if (local.queue_.Size() < 2 || local.queue_.Current().remote_trap_ ||
            local.queue_.Current().worker_wait_ || now >= deadline ||
            __atomic_load_n(&local.phase_, __ATOMIC_ACQUIRE) !=
                static_cast<unsigned>(Phase::QUEUED)) {
            break;
        }

        /*
         * Rebalance at a quantum boundary without an extra interrupt. The boot
         * scheduler can then split the returned queue across the available CPUs.
         */
        if (TakeIdleRequest()) {
            __atomic_fetch_add(&local.balances_, 1u, __ATOMIC_RELAXED);
            break;
        }
        DonatePeers(local);
        remaining = deadline - now;
        if (local.queue_.Size() == 1) {
            continue;
        }
        local.queue_.Rotate();
        __atomic_fetch_add(&local.rotations_, 1u, __ATOMIC_RELAXED);
    }
    ActivateKernelMemory();
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Runs an exclusive local queue and publishes one completion per batch.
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
    Cpu& local = g_cpus[cpu];
    PublishCpu(g_arrivals, cpu);
    __atomic_fetch_add(&g_onlineCount, 1u, __ATOMIC_RELEASE);
    for (;;) {
        if (WaitForSlice(local)) {
            RunWorkerQueue(local);
        }
        __atomic_store_n(&local.phase_, static_cast<unsigned>(Phase::COMPLETE), __ATOMIC_RELEASE);
        if (PublishCpu(g_completed, cpu)) {
            /*
             * One SGI wakes the consumer for the entire batch, including masked VM waits.
             */
            SendVirtSgi(kWorkerInterrupt, 0);
        }
    }
}
