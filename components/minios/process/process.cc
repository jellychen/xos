/**
 * @file process.cc
 * @brief AArch64 process creation, priority scheduling and syscall dispatch.
 */

#include "process/process.h"

#include "process/epoll.h"
#include "process/elf-reader.h"
#include "process/priority.h"
#include "process/profile.h"
#include "process/message-queue.h"
#include "process/named-ipc.h"
#include "process/kqueue.h"
#include "process/io-ring.h"
#include "process/event-fd.h"

#include "drivers/virtio-input.h"
#include "graphics/session.h"

#include "abi/file.h"
#if MINIOS_MODULE_identity
#include "abi/identity.h"
#endif
#include "abi/spawn-actions.h"
#include "abi/spawn-attributes.h"
#include "abi/syscall.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/fpsimd.h"
#include "arch/arm64/user-query.h"
#include "arch/arm64/physical-pages.h"
#include "arch/arm64/signal-frame.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/user-context.h"
#include "process/elf.h"
#include "compat/aarch64/call.h"
#include "compat/aarch64/startup-stack.h"
#include "compat/aarch64/syscall.h"
#include "compat/aarch64/thread.h"
#include "process/deadline-queue.h"
#include "process/event-wait.h"
#include "process/entropy.h"
#include "process/futex.h"
#include "abi/futex.h"
#include "process/io-wait.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/file-lock.h"
#include "process/pty.h"
#include "process/ready-queue.h"
#include "process/signal.h"
#include "process/startup.h"
#include "process/subscription-list.h"
#include "process/task.h"
#include "process/task-table.h"
#include "abi/terminal.h"
#include "process/terminal.h"
#include "process/thread.h"
#include "process/wait-queue.h"
#include "kernel/alarm.h"
#include "kernel/console.h"
#include "kernel/placement.h"
#include "kernel/text.h"
#include "arch/entry.h"
#include "arch/platform.h"
#include "arch/arm64/virt-devices.h"
#include "fs/file-system.h"
#include "net/socket.h"
#include "net/ipv4.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Fallback task counts and guarded native stack geometry for nested signal frames.
 */
constexpr unsigned  kSmallProcessCount = 6;
constexpr unsigned  kSmallThreadCount  = 16;
constexpr unsigned  kStackPages        = 4;
constexpr unsigned  kInterpreterPages  = 64;
constexpr uintptr_t kInterpreterStack  = kNativeStackStart;

constexpr unsigned kTimer   = kVirtualTimerIrq;
constexpr int64_t  kBlocked = -4096;

/*
 * CPU 0 owns and mutates the scheduler, address spaces and device state. Workers
 * borrow a user thread for one slice and return to CPU 0 for system calls.
 */
constexpr unsigned kMaxSlots =
    (kNativeStackEnd - kNativeStackStart) / ((kStackPages + 1) * kUserPage);
constinit TaskTable<Process, kSmallProcessCount, kMaxSlots> g_tasks{};
constinit TaskTable<Thread, kSmallThreadCount, kMaxSlots>   g_threads{};
constinit AddressSpace                                      g_exec_stage{};
constinit unsigned                                          g_nextTaskId    = 1;
constinit unsigned                                          g_current       = 0;
constinit unsigned                                          g_initialPid    = 0;
constinit unsigned                                          g_initialStatus = 0;
constinit unsigned                                          g_timerIrqs     = 0;

/*
 * Only the boot scheduler owns the launch window. Never carry it across a switch.
 */
constinit Thread* g_creator    = nullptr;
constinit bool    g_timerArmed = false;

/*
 * A direct handoff may share an existing short timer but must not extend it.
 */
constinit bool g_handoffTimer = false;

/*
 * A queue or mask change may allow a parked thread to accept a pending signal.
 */
constinit bool g_signalSelectionPending = false;

/*
 * Head of the contexts currently lent to secondary CPUs, owned by the boot CPU.
 */
constinit Thread* g_workerLeases = nullptr;

/*
 * A leased thread's accounted runtime stays constant until collection.
 */
constinit Thread* g_floorWorker = nullptr;

/*
 * Last scheduler deadline published to the timer shared with network events.
 */
constinit uint64_t g_armedThreadDeadline = 0;

/*
 * Boot CPU's current ordinary interval and the minimum lag for wakeup preemption.
 */
constinit uint64_t g_bootRunStart   = 0;
constinit uint64_t g_wakePreemptLag = 0;

/**
 * @brief Finds an unused process record and binds a tag when exposing a new slot.
 * @return Available record or null when the slot storage is exhausted.
 */
Process* AllocateProcessSlot() noexcept {
    for (Process& process : g_tasks) {
        if (process.id_ == 0) {
            return &process;
        }
    }
    Process* process = g_tasks.Grow();
    if (process != nullptr) {
        process->space_.BindIdentifier(g_tasks.Size() - 1);
    }
    return process;
}

/**
 * @brief Adds one thread slot with its permanent stack and scheduler index.
 */
Thread* GrowThreads() noexcept {
    Thread* slot = g_threads.Grow();
    if (slot) {
        slot->slot_index_ = g_threads.Size() - 1;
    }
    return slot;
}

/**
 * @brief Reclaims only removed slots at scheduler boundaries, never during traversal.
 */
void TrimTasks() noexcept {
    g_threads.Trim([](const Thread& thread) { return thread.state_ == ThreadState::FREE; });
    if (g_current >= g_threads.Size()) {
        g_current = 0;
    }
    g_tasks.Trim([](const Process& process) { return process.id_ == 0; });
}

/**
 * @brief Exposes an unused thread record for a new native or compatibility thread.
 * @return Available record or null when the slot storage is exhausted.
 */
Thread* AllocateThreadSlot() noexcept {
    for (Thread& thread : g_threads) {
        if (thread.state_ == ThreadState::FREE) {
            return &thread;
        }
    }
    return GrowThreads();
}

/**
 * @brief Checks whether a worker is still executing a thread's register context.
 * @param candidate Thread considered for scheduling.
 * @return True until CPU 0 acquires the worker's result.
 */
bool Leased(const Thread& candidate) noexcept {
    return candidate.leased_cpu_ != 0;
}

/**
 * @brief Advances the scheduling floor, including the last accounted time of worker leases.
 */
void UpdateFairClock() noexcept {
    if (!g_floorWorker) {
        for (Thread* thread = g_workerLeases; thread; thread = thread->next_lease_) {
            if (!thread->priority_ &&
                (!g_floorWorker || thread->virtual_runtime_ < g_floorWorker->virtual_runtime_)) {
                g_floorWorker = thread;
            }
        }
    }
    AdvanceFairClock(g_floorWorker ? g_floorWorker->virtual_runtime_ : UINT64_MAX);
}

bool QueueSchedulerSignal(SignalQueue& queue, SignalInfo info) noexcept;

bool TimedBudget(const Thread& thread) noexcept {
    const auto& limits = thread.process_->limits_;
    return limits.cpu_.rlim_cur != RLIM_INFINITY ||
           (thread.priority_ && limits.rttime_.rlim_cur != RLIM_INFINITY);
}

/**
 * @brief Apply soft warnings once a second and enforce the hard bound at a slice boundary.
 */
void ChargeCpu(Thread& thread, uint64_t ticks) noexcept {
    auto& process = *thread.process_;
    process.cpu_ticks_ += ticks;
    if (thread.priority_) {
        thread.realtime_ticks_ += ticks;
    }
    if (!TimedBudget(thread)) {
        return;
    }

    const auto frequency = CounterInterval(1);
    auto       check = [&](const rlimit& limit, uint64_t elapsed, uint64_t& next, uint64_t scale) {
        if (limit.rlim_cur == RLIM_INFINITY) {
            return;
        }

        const uint64_t units =
            elapsed / frequency * scale + elapsed % frequency * scale / frequency;
        if (units >= limit.rlim_max) {
            QueueSchedulerSignal(process.pending_signals_, {kSigKill, 128, 0, 0, 0});
        } else if (units >= limit.rlim_cur && elapsed >= next) {
            next = elapsed + frequency;
            if (!IgnoresSignal(process, kSigCpuTime)) {
                QueueSchedulerSignal(process.pending_signals_, {kSigCpuTime, 128, 0, 0, 0});
            }
        }
    };
    check(process.limits_.cpu_, process.cpu_ticks_, process.next_cpu_warning_, 1);
    if (thread.priority_) {
        check(process.limits_.rttime_, thread.realtime_ticks_, thread.next_rt_warning_, 1000000);
    }
}

/**
 * @brief Applies a fixed-point service cost only to measured execution time.
 * @param thread Thread owning the completed slice.
 * @param ticks Elapsed hardware counter ticks.
 * @return Virtual ticks with approximately twice the cost every four nice steps.
 */
uint64_t WeightedTicks(const Thread& thread, uint64_t ticks) noexcept {
    return thread.priority_ ? ticks : ServiceCost(thread.process_->nice_, ticks);
}

/**
 * @brief Accounts CPU 0 before changing which ordinary contexts can compete for it.
 */
void AccountBootRuntime() noexcept {
    if (g_bootRunStart != 0) {
        const uint64_t elapsed = CounterNow() - g_bootRunStart;
        g_bootRunStart         = 0;
        ChargeCpu(g_threads[g_current], elapsed);
        ChargeRuntime(g_threads[g_current], WeightedTicks(g_threads[g_current], elapsed));
        UpdateFairClock();
    }
}

/**
 * @brief Opens an accounting interval on return to user execution.
 */
void ResumeBootRuntime() noexcept {
    if (g_bootRunStart == 0) {
        g_bootRunStart = CounterNow();
    }
}

/**
 * @brief Reclaims all local queues whose worker published a completed dispatch.
 */
void CollectWorkers() noexcept {
    FinishWorkerMigration();
    while (const unsigned cpu = TakeCompletedCpu()) {
        while (Thread* thread = PopCpuWork(cpu)) {
            UnlinkSubscription<&Thread::next_lease_, &Thread::lease_link_>(*thread);
            UnlinkSubscription<&Thread::next_worker_, &Thread::worker_link_>(*thread);
            if (g_floorWorker == thread) {
                g_floorWorker = nullptr;
            }
            ChargeCpu(*thread, thread->slice_ticks_);
            ChargeRuntime(*thread, WeightedTicks(*thread, thread->slice_ticks_));
            thread->next_lease_      = nullptr;
            thread->leased_cpu_      = 0;
            thread->exclusive_space_ = false;
            thread->lease_page_      = 0;
            if (thread->worker_wait_) {
                thread->worker_wait_ = false;
                if (thread->futex_mask_) {
                    thread->parked_call_ = ThreadState::FUTEX;
                    SetThreadState(*thread, ThreadState::FUTEX);
                } else {
                    /*
                     * The scheduler already detached this waiter while the worker exited.
                     */
                    thread->frame_.registers_[0] = 0;
                }
            }
            RefreshReadyThread(*thread);
            if (thread->yielded_) {
                thread->yielded_ = false;
                YieldReadyThread(*thread);
            }
            g_signalSelectionPending |= PendingSignals(*thread) != 0;
        }
        g_timerIrqs += ReleaseCpuWork(cpu);
    }
}

/**
 * @brief Interrupts user threads in a process before changing its mappings or lifetime.
 * @param process Process whose threads must no longer execute remotely.
 */
void QuiesceProcess(const Process& process) noexcept {
    FinishWorkerMigration();
    for (const Thread* thread = process.workers_; thread; thread = thread->next_worker_) {
        if (!CompletedCpuWork(thread->leased_cpu_)) {
            RecallCpuWork(thread->leased_cpu_);
        }
    }

    /*
     * A worker publishes its result after leaving user mappings, before sending the wakeup.
     */
    while (process.workers_) {
        CollectWorkers();
        if (process.workers_) {
            asm volatile("wfi" ::: "memory");
        }
    }
}

/**
 * @brief Requests a yield from the lowest-priority worker outranked by ready work.
 * @param priority Highest eligible waiting priority.
 */
void PreemptLowerPriorityWorker(unsigned priority) noexcept {
    if (priority == 0) {
        return;
    }

    const Thread* lowest = nullptr;
    for (const Thread* thread = g_workerLeases; thread != nullptr; thread = thread->next_lease_) {
        if (thread->priority_ < priority && !CompletedCpuWork(thread->leased_cpu_)) {
            lowest   = thread;
            priority = thread->priority_;
        }
    }
    if (lowest != nullptr) {
        RecallCpuWork(lowest->leased_cpu_);
    }
}

/**
 * @brief Batches ordinary sibling starts only while a short deadline can be guaranteed.
 */
void GroupThreadLaunch(Thread& creator, Thread& child) noexcept {
    if (CpuCount() > 1 && !creator.priority_ && !child.priority_ &&
        (!g_timerArmed || g_handoffTimer)) {
        g_creator            = &creator;
        child.local_handoff_ = Handoff::START;
    }
}

/**
 * @brief Dispatches by priority on idle workers and requests preemption when all are busy.
 * @param groupWake Keep peers from a burst of same-process futex wakes together
 * until the waker blocks, yields or reaches the short handoff deadline.
 * @return True if a short local handoff needs an early timer.
 */
bool StartWorkerSlices(bool groupWake) noexcept {
    Thread& current        = g_threads[g_current];
    current.local_handoff_ = Handoff::NONE;
    if (CpuCount() == 1) {
        return false;
    }
    bool handoff = false;
    for (Thread* candidate = FirstReadyThread(); candidate != nullptr;) {
        Thread& thread = *candidate;
        candidate      = NextReadyThread(thread);
        if (&thread == &g_threads[g_current] || thread.remote_trap_ ||
            DeliverableSignals(thread) != 0) {
            continue;
        }

        const unsigned cpu = SelectWorker(thread.priority_);
        if (!cpu) {
            PreemptLowerPriorityWorker(thread.priority_);
            break;
        }

        /*
         * Repeated stack mappings during pthread_create would immediately recall
         * each new worker. Keep only the new siblings until the first short timer.
         */
        if (thread.local_handoff_ == Handoff::START && g_creator == &current &&
            thread.process_ == current.process_ && !thread.priority_ && !current.priority_ &&
            (!g_timerArmed || g_handoffTimer)) {
            handoff = true;
            continue;
        }

        const bool group      = groupWake && thread.local_handoff_ == Handoff::FUTEX;
        const bool pipe       = !handoff && thread.local_handoff_ == Handoff::PIPE;
        thread.local_handoff_ = Handoff::NONE;
        if ((group || pipe) && thread.process_ == current.process_ && !thread.priority_ &&
            !current.priority_ && (!g_timerArmed || g_handoffTimer)) {
            /*
             * The first wake arms one deadline. Later wakes cannot extend it.
             * A timer interrupt or blocking syscall ends the group unconditionally.
             */
            if (group) {
                thread.local_handoff_ = Handoff::FUTEX;
            }
            handoff = true;
            continue;
        }
        SaveMigratingFpsimd(thread.fpsimd_);
        thread.leased_cpu_      = cpu;
        thread.exclusive_space_ = thread.process_->threads_ == &thread && !thread.process_next_;
        InsertSubscription<&Thread::next_lease_, &Thread::lease_link_>(g_workerLeases, thread);
        InsertSubscription<&Thread::next_worker_, &Thread::worker_link_>(
            thread.process_->workers_, thread);
        if (g_floorWorker && !thread.priority_ &&
            thread.virtual_runtime_ < g_floorWorker->virtual_runtime_) {
            g_floorWorker = &thread;
        }
        RefreshReadyThread(thread);
        thread.process_->space_.PublishToWorker();
        QueueCpuWork(cpu, thread);
    }
    const Thread* first = FirstReadyThread();
    DispatchWorkers(first == &current ? NextReadyThread(current) != nullptr : first != nullptr);
    return handoff;
}

/**
 * @brief Turns off the virtual timer and deasserts its GIC interrupt line.
 */
void StopTimer() noexcept {
    asm volatile("msr cntv_ctl_el0, xzr; isb" ::: "memory");
    g_timerArmed = false;
}

/**
 * @brief Tests whether a thread can accept a pending signal without a resource wakeup.
 * @param thread Candidate scheduler slot.
 * @return True when return-to-user work is available.
 */
bool RunnableForSignal(const Thread& thread) noexcept {
    if (thread.state_ == ThreadState::FREE || thread.state_ == ThreadState::ZOMBIE ||
        thread.state_ == ThreadState::VFORK || Leased(thread)) {
        return false;
    }

    const bool accepting = thread.state_ == ThreadState::SIGNAL_WAIT &&
                           (PendingSignals(thread) & thread.wait_signals_) != 0;
    return (!thread.process_->stopped_ && accepting) || DeliverableSignals(thread) != 0;
}

/**
 * @brief Starts a one-shot slice if another thread is runnable.
 * @param handoff Start a short deadline of 200 microseconds for a launch group
 * or 50 microseconds for a pipe or futex handoff. Never extend an existing deadline.
 */
void ArmTimer(bool handoff) noexcept {
    if (g_timerArmed) {
        return;
    }

    const Thread& current = g_threads[g_current];
    const Thread* peer    = FirstReadyThread();
    if (peer == &current) {
        peer = NextReadyThread(current);
    }
    if (!TimedBudget(current) && !g_signalSelectionPending && !HasMappingWriteback() &&
        (peer == nullptr || peer->priority_ < current.priority_)) {
        return;
    }
    uint64_t frequency;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    constexpr unsigned kLaunchHz  = 5000;
    constexpr unsigned kHandoffHz = 20000;
    const unsigned     divisor    = handoff ? (g_creator ? kLaunchHz : kHandoffHz) : 100;
    asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                 :
                 : "r"(frequency / divisor), "r"(1ull)
                 : "memory");
    g_timerArmed   = true;
    g_handoffTimer = handoff;
}

/**
 * @brief Chooses the highest ready priority, including runnable signal deliveries.
 * @return Next context or null when all threads are parked or leased.
 */
Thread* FindRunnable() noexcept {
    Thread* ready = FirstReadyThread();
    if (!g_signalSelectionPending) {
        return ready;
    }

    /*
     * Signal delivery can make a parked thread runnable or end a stopped process.
     */
    Thread* recipient = nullptr;
    for (unsigned offset = 1; offset <= g_threads.Size(); ++offset) {
        Thread& thread = g_threads[(g_current + offset) % g_threads.Size()];
        if (RunnableForSignal(thread) &&
            (recipient == nullptr || thread.priority_ > recipient->priority_)) {
            recipient = &thread;
        }
    }
    g_signalSelectionPending = recipient != nullptr;
    if (recipient != nullptr && (ready == nullptr || recipient->priority_ >= ready->priority_)) {
        return recipient;
    }

    return ready;
}

/**
 * @brief Queues a signal and requests a scheduler pass for parked recipients.
 * @param queue Target pending signal queue.
 * @param info Sender and delivered signal data.
 * @return True when queued or coalesced successfully.
 */
bool QueueSchedulerSignal(SignalQueue& queue, SignalInfo info) noexcept {
    const bool queued = QueueSignal(queue, info);
    g_signalSelectionPending |= queued;
    return queued;
}

/**
 * @brief Refreshes runnable membership when the whole process stops or resumes.
 * @param process Process whose stop state changed.
 */
void RefreshProcessThreads(const Process& process) noexcept {
    for (Thread* thread = process.threads_; thread != nullptr; thread = thread->process_next_) {
        if (thread->state_ == ThreadState::RUNNABLE) {
            RefreshReadyThread(*thread);
        }
    }
    g_signalSelectionPending = true;
}

/**
 * @brief Makes expired waiters runnable and installs the next application timeout.
 */
void RefreshDeadlines() noexcept {
    Thread* next = NextTimedWaiter();
    if (next != nullptr) {
        const uint64_t now = CounterNow();
        if (next->deadline_ <= now) {
            AccountBootRuntime();
        }
        while (next != nullptr && next->deadline_ <= now) {
            const bool futex = next->state_ == ThreadState::FUTEX;
            if (futex) {
                RemoveFutexWait(*next);
                next->frame_.registers_[0] = -kTimedOut;
                next->parked_call_         = ThreadState::FREE;
            }
            SetThreadState(*next, ThreadState::RUNNABLE);
            if (futex) {
                next->deadline_ = 0;
            }
            next = NextTimedWaiter();
        }
    }
    uint64_t earliest = next == nullptr ? 0 : next->deadline_;
    UpdateEventTimers();
#if MINIOS_MODULE_kqueue
    const uint64_t queueTimer = RefreshKqueues();
#else
    constexpr uint64_t queueTimer = 0;
#endif
#if MINIOS_MODULE_io_uring
    RefreshRingPolls();
#endif

    /*
     * A deferred timerfd read can rearm the only remaining periodic deadline.
     */
    const uint64_t timer = NextEventDeadline();
    if (queueTimer && (!earliest || queueTimer < earliest)) {
        earliest = queueTimer;
    }
    if (timer && (!earliest || timer < earliest)) {
        earliest = timer;
    }
    if (earliest != 0 || g_armedThreadDeadline != 0) {
        /*
         * An earlier network event may have acknowledged and disarmed the shared timer.
         */
        SetThreadDeadline(earliest);
        g_armedThreadDeadline = earliest;
    }
}

/**
 * @brief Checks whether an interrupt can make progress when no context is runnable.
 * @return True while an active worker or parked thread can wake the scheduler.
 */
bool HasWaitingThread() noexcept {
    if (g_workerLeases != nullptr) {
        return true;
    }
    for (const Thread& thread : g_threads) {
        if (thread.state_ == ThreadState::IO || thread.state_ == ThreadState::SLEEP ||
            thread.state_ == ThreadState::FUTEX || thread.state_ == ThreadState::SIGNAL ||
            thread.state_ == ThreadState::SIGNAL_WAIT ||
            (thread.state_ != ThreadState::FREE && thread.process_->stopped_)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Returns the first mapped address of the stack dedicated to a thread slot.
 * @param index Thread-table index.
 * @return User stack base, with one unmapped guard page below it.
 */
uintptr_t StackBase(unsigned index) noexcept {
    return kNativeStackEnd - kUserPage * ((kStackPages + 1) * index + kStackPages);
}

/**
 * @brief Validates and installs the initial execution state of a thread.
 * @param process Owner of the new stack and executable code.
 * @param entry Aligned address of an EL0 function.
 * @param arg0 First register argument.
 * @param arg1 Second register argument.
 * @return Borrowed scheduler slot, or null when allocation fails.
 */
Thread* NewThread(Process& process, uintptr_t entry, uintptr_t arg0, uintptr_t arg1) noexcept {
    if (entry % 4 != 0 || !process.space_.Allows(entry, 4, MemoryAccess::EXECUTE)) {
        return nullptr;
    }

    const unsigned existing = g_threads.Size();
    for (unsigned index = 0; index <= existing; ++index) {
        Thread* slot = index == existing ? GrowThreads() : &g_threads[index];
        if (slot == nullptr) {
            break;
        }
        Thread& thread = *slot;
        if (thread.state_ != ThreadState::FREE) {
            continue;
        }

        const uintptr_t stack = StackBase(index);
        if (!process.space_.Map(stack, kStackPages, MemoryAccess::READ_WRITE)) {
            continue;
        }
        thread.ResetSlot();
        thread.process_             = &process;
        thread.id_                  = g_nextTaskId++;
        thread.frame_.pc_           = entry;
        thread.frame_.stack_        = stack + kStackPages * kUserPage;
        thread.frame_.tls_          = stack;
        thread.managed_stack_       = stack;
        thread.frame_.registers_[0] = arg0;
        thread.frame_.registers_[1] = arg1;
        return &thread;
    }

    return nullptr;
}

/**
 * @brief Releases one thread's user stack and preserves the specified collection state.
 * @param thread Thread owned by a live process.
 * @param state FREE to recycle the slot or ZOMBIE to retain its result.
 */
void ReleaseStack(Thread& thread, ThreadState state) noexcept {
    DiscardFpsimd(thread.fpsimd_);
    if (thread.managed_stack_ != 0) {
        thread.process_->space_.Unmap(
            thread.managed_stack_,
            thread.managed_stack_ == kInterpreterStack ? kInterpreterPages : kStackPages);
    }
    SetThreadState(thread, state);
}

/*
 * Advice enrolls donors without allocating storage. Unmapping a cold page
 * on a worker can only shrink this set, so stale hints can be pruned lazily.
 */
constinit Process* g_nextDonor  = nullptr;
constinit unsigned g_donorCount = 0;

/**
 * @brief Refreshes the reclaim queue after a change to a quiescent address space.
 */
void UpdateDonor(Process& process) noexcept {
    if (process.idle_since_ || process.space_.HasColdPair()) {
        if (process.next_donor_) {
            return;
        }
        if (!g_nextDonor) {
            g_nextDonor             = &process;
            process.previous_donor_ = &process;
            process.next_donor_     = &process;
        } else {
            Process* tail                = g_nextDonor->previous_donor_;
            process.previous_donor_      = tail;
            process.next_donor_          = g_nextDonor;
            tail->next_donor_            = &process;
            g_nextDonor->previous_donor_ = &process;
        }
        ++g_donorCount;
    } else if (process.next_donor_) {
        if (g_nextDonor == &process) {
            g_nextDonor = process.next_donor_ == &process ? nullptr : process.next_donor_;
        }
        process.previous_donor_->next_donor_ = process.next_donor_;
        process.next_donor_->previous_donor_ = process.previous_donor_;
        process.previous_donor_              = nullptr;
        process.next_donor_                  = nullptr;
        --g_donorCount;
    }
}

/**
 * @brief Returns the shared address space to the suspended parent of a vfork child.
 * @param child Process about to exit or commit a new executable.
 */
void ResumeVforkParent(Process& child) noexcept {
    Process* parent     = child.vfork_parent_;
    child.vfork_parent_ = nullptr;
    if (parent == nullptr || parent->id_ == 0 || parent->exited_) {
        return;
    }
    ActivateKernelMemory();
    parent->space_.ReplaceWith(child.space_);
    UpdateDonor(*parent);
    parent->heap_break_ = child.heap_break_;
    for (Thread* thread = parent->threads_; thread != nullptr; thread = thread->process_next_) {
        if (thread->state_ == ThreadState::VFORK) {
            SetThreadState(*thread, ThreadState::RUNNABLE);
            break;
        }
    }
}

/**
 * @brief Finds a published process, including a zombie awaiting waitpid.
 * @param id Requested process ID.
 * @return Matching slot or null.
 */
Process* FindProcess(const Process& caller, unsigned id) noexcept {
    for (Process& process : g_tasks) {
        if (id && process.id_ && caller.CanSee(process) && caller.LocalId(process.id_) == id) {
            return &process;
        }
    }
    return nullptr;
}

/**
 * @brief Publishes a newly created child's relationship after creation can no longer fail.
 * @param child New process without any previous parent.
 * @param parent Live creator, or null for a kernel launch.
 */
void LinkChild(Process& child, Process* parent) noexcept {
    if (parent == nullptr) {
        return;
    }

    child.parent_       = parent;
    child.next_sibling_ = parent->first_child_;
    if (parent->first_child_ != nullptr) {
        parent->first_child_->previous_sibling_ = &child;
    }
    parent->first_child_ = &child;
}

/**
 * @brief Removes a child from its parent before reaping or kernel adoption.
 * @param child Live or exited child whose parent relationship is ending.
 */
void UnlinkChild(Process& child) noexcept {
    if (child.previous_sibling_ != nullptr) {
        child.previous_sibling_->next_sibling_ = child.next_sibling_;
    } else if (child.parent_ != nullptr) {
        child.parent_->first_child_ = child.next_sibling_;
    }
    if (child.next_sibling_ != nullptr) {
        child.next_sibling_->previous_sibling_ = child.previous_sibling_;
    }
    child.parent_           = nullptr;
    child.previous_sibling_ = nullptr;
    child.next_sibling_     = nullptr;
}

/**
 * @brief Publishes a child state notification to interested signal handlers and waiters.
 * @param child Child whose observable state changed.
 * @param code CLD_* reason.
 * @param detail Exit code or terminating/stopping signal.
 * @return True if the parent opted out of exit zombies.
 */
bool NotifyChild(Process& child, int code, unsigned detail) noexcept {
    Process* parent = child.parent_;
    if (parent == nullptr || parent->exited_) {
        return false;
    }

    const SignalAction& action     = parent->signals_[kSigChild - 1];
    const bool          transition = code == 5 || code == 6;
    if ((!transition || (action.flags_ & kSaNoChildStop) == 0) &&
        !IgnoresSignal(*parent, kSigChild)) {
        QueueSchedulerSignal(
            parent->pending_signals_, {kSigChild, code, parent->LocalId(child.id_), detail, 0});
    }
    WakeWaiters(child.status_waiters_);
    WakeWaiters(parent->child_waiters_);
    return !transition && (action.handler_ == kSigIgnore || (action.flags_ & kSaNoChildWait) != 0);
}

/**
 * @brief Exits a process and releases all of its threads, pages and unreaped children.
 * @param process Exiting process.
 * @param status Encoded waitpid status.
 */
void ExitProcess(Process& process, unsigned status) noexcept {
    if (process.limits_.core_.rlim_cur &&
        (status == 4 || status == 5 || status == 6 || status == 7 || status == 8 ||
         status == kSigSegv) &&
        process.threads_) {
        const auto* current = &g_threads[g_current];
        const auto* thread  = current->process_ == &process ? current : process.threads_;
        if (WriteCore(process, thread->frame_, status)) {
            status |= 0x80;
        }
    }

    ResumeVforkParent(process);
#if MINIOS_MODULE_desktop
    ReleaseGraphicalSession(process.id_);
#endif
    process.status_ = status;
    process.exited_ = true;
    const bool init = process.namespace_id_ && process.id_ == process.namespace_id_;
    if (init) {
        /*
         * No nested namespaces. Tear down members on CPU 0 after collecting
         * every worker using their address spaces. The outer parent only
         * observes the init exit after all member resources have been retired.
         */
        for (Process& member : g_tasks) {
            if (member.id_ && !member.exited_ && member.namespace_id_ == process.id_) {
                if (member.workers_) {
                    QuiesceProcess(member);
                }
                ExitProcess(member, kSigKill);
            }
        }
    }
#if MINIOS_MODULE_named_semaphore
    ForgetSemaphoreMappings(process);
#endif
#if MINIOS_MODULE_pty
    ReleasePtySession(process.id_);
#endif
#if MINIOS_MODULE_io_uring
    ForgetRingOwner(process);
#endif
    CloseDescriptors(process);

    /*
     * Switch roots before releasing frames belonging to the outgoing translation table.
     */
    ActivateKernelMemory();
    process.space_.Reset();
    process.idle_since_ = 0;
    UpdateDonor(process);

    while (process.threads_ != nullptr) {
        Thread& thread = *process.threads_;
        DiscardFpsimd(thread.fpsimd_);
        SetThreadState(thread, ThreadState::FREE);
    }
    while (process.first_child_ != nullptr) {
        Process& child = *process.first_child_;
        UnlinkChild(child);
        if (!init && process.namespace_id_) {
            Process* reaper = FindProcess(process, 1);
            if (reaper && !reaper->exited_) {
                LinkChild(child, reaper);
                WakeWaiters(reaper->child_waiters_);
                continue;
            }
        }
        if (child.exited_) {
            child.id_ = 0;
        }
    }
    if (init) {
        RemoveNamedIpc(process.mount_root_);
        ReleaseMountView(process.mount_root_);
    }
    const unsigned terminating = status & 0x7f;
    const bool     autoReap    = NotifyChild(
        process,
        terminating == 0  ? 1
        : (status & 0x80) ? 3
                          : 2,
        terminating == 0 ? status >> 8 : terminating);
    if (process.id_ == g_initialPid) {
        g_initialStatus = status;
    }
    if (process.parent_ == nullptr || autoReap) {
        UnlinkChild(process);
        process.id_ = 0;
    }
}

/**
 * @brief Copies a bounded, terminated vector of user strings.
 * @param space Address space containing pointers and strings.
 * @param address Address of the vector, or zero for an empty vector.
 * @param strings Writable kernel array of string records.
 * @param count Output string count.
 * @return Zero or a negative ABI error.
 */
int ReadVector(
    const AddressSpace& space,
    uintptr_t           address,
    char (&strings)[kStartupStrings][kStartupBytes],
    unsigned& count) noexcept {
    count = 0;
    if (address == 0) {
        return 0;
    }
    for (; count <= kStartupStrings; ++count) {
        uintptr_t string;
        if (!space.Read(&string, address + count * sizeof(string), sizeof(string))) {
            return -kFault;
        }
        if (string == 0) {
            return 0;
        }
        if (count == kStartupStrings) {
            return -kArgsTooBig;
        }

        const int result = space.ReadString(string, strings[count], kStartupBytes, kArgsTooBig);
        if (result != 0) {
            return result;
        }
    }
    return -kArgsTooBig;
}

/**
 * @brief Writes a pointer vector and its target strings to the inactive process stack.
 * @param space Destination address space.
 * @param sp In/out stack cursor which moves downward after a successful copy.
 * @param strings Copied kernel strings.
 * @param count Number of non-null pointers.
 * @return True if the complete vector was written.
 */
bool StoreVector(
    AddressSpace& space,
    uintptr_t&    sp,
    const char (&strings)[kStartupStrings][kStartupBytes],
    unsigned count) noexcept {
    const uintptr_t text = sp - count * kStartupBytes;
    uintptr_t       pointers[kStartupStrings + 1]{};
    for (unsigned index = 0; index < count; ++index) {
        pointers[index] = text + index * kStartupBytes;
    }
    const size_t    bytes  = (count + 1) * sizeof(uintptr_t);
    const uintptr_t vector = (text - bytes) & ~static_cast<uintptr_t>(15);
    if (!space.Write(text, strings, count * kStartupBytes) ||
        !space.Write(vector, pointers, bytes)) {
        return false;
    }
    sp = vector;
    return true;
}

/**
 * @brief Select the trusted native interpreter only for a bounded PIE with a valid entry.
 */
const RomFile* NativeInterpreter(const RomFile& program) noexcept {
    ElfReader reader{};
    if (!reader.Open(program.bytes_, program.Size(), 183, true, true, true) ||
        reader.count_ > 128) {
        return nullptr;
    }

    constexpr char path[]      = "/bin/ld-mini";
    bool           interpreter = false;
    bool           entry       = false;
    for (size_t i = 0; i < reader.count_; ++i) {
        ElfSegment segment{};
        if (!reader.Read(i, segment)) {
            return nullptr;
        }
        if (segment.type_ == 3) {
            if (interpreter || segment.bytes_ != sizeof(path) ||
                !MatchesText(
                    reinterpret_cast<const char*>(program.bytes_ + segment.offset_), path)) {
                return nullptr;
            }
            interpreter = true;
        }
        if (segment.type_ == 1 && segment.flags_ == 5 && reader.entry_ >= segment.address_ &&
            reader.entry_ - segment.address_ < segment.bytes_) {
            entry = true;
        }
    }
    if (!entry || !interpreter) {
        return nullptr;
    }

    const int   index  = FindRomFile(path + 5);
    const auto* loader = index >= 0 ? GetRomFile(index) : nullptr;
    return loader && loader->executable_ && !loader->compat_abi_ ? loader : nullptr;
}

/**
 * @brief Loads a clean ELF address space and prepares a fresh process startup frame.
 * @param space Unused address space with no outstanding mappings.
 * @param frame Output context to enter after the load commits.
 * @param slot Thread slot supplying the reserved stack location.
 * @param executable Borrowed executable bytes.
 * @param startup Copied argument and environment data.
 * @return Zero or a negative error with partial mappings released.
 */
int PrepareProgram(
    AddressSpace&  space,
    UserContext&   frame,
    unsigned       slot,
    const RomFile& executable,
    const Startup& startup) noexcept {
    ElfImage    image{};
    const auto* target = &executable;
    if (!executable.compat_abi_ && executable.Size() >= 64 && executable.bytes_[16] == 3) {
        target = NativeInterpreter(executable);
        if (!target) {
            return -kExecFormat;
        }
    }
    const int loaded = LoadElf(space, target->bytes_, target->Size(), target->compat_abi_, image);
    if (loaded != 0) {
        return loaded;
    }
    if (!InstallSignalTrampoline(space, executable.compat_abi_)) {
        space.Reset();
        return -kNoMemory;
    }

    const bool      large = executable.compat_abi_ && image.entry_ >= kLargeImageBase;
    const uintptr_t base  = large ? kInterpreterStack : StackBase(slot);
    const unsigned  pages = large ? kInterpreterPages : kStackPages;

    /*
     * Keep the old image live until exec commits. Compatibility startup writes only the
     * argument pages, so back untouched stack pages with the same copy-on-write zero page
     * used by the interpreter. Native stacks keep private storage for their TLS blocks.
     */
    const auto mode =
        executable.compat_abi_ ? AddressSpace::Mapping::DEFERRED : AddressSpace::Mapping::PRIVATE;
    if (!space.Map(base, pages, MemoryAccess::READ_WRITE, 0, mode)) {
        space.Reset();
        return -kNoMemory;
    }
    uintptr_t sp = base + pages * kUserPage;
    if (executable.compat_abi_) {
        const int ready = BuildCompatStack(space, frame, sp, image, startup);
        if (ready != 0) {
            space.Reset();
        }
        return ready;
    }
    uintptr_t programPath = 0;
    if (target != &executable) {
        char path[kStartupBytes] = "/bin/";
        CopyText(path + 5, executable.name_);
        sp -= sizeof(path);
        if (!space.Write(sp, path, sizeof(path))) {
            space.Reset();
            return -kNoMemory;
        }
        programPath = sp;
    }
    if (!StoreVector(space, sp, startup.environment_, startup.environment_count_)) {
        space.Reset();
        return -kNoMemory;
    }

    const uintptr_t env = sp;
    if (!StoreVector(space, sp, startup.arguments_, startup.arguments_count_)) {
        space.Reset();
        return -kNoMemory;
    }

    frame               = {};
    frame.pc_           = image.entry_;
    frame.stack_        = sp;
    frame.tls_          = base;
    frame.registers_[0] = startup.arguments_count_;
    frame.registers_[1] = sp;
    frame.registers_[2] = env;
    frame.registers_[3] = static_cast<unsigned>(executable.launch_);
    frame.registers_[4] = programPath;
    return 0;
}

/**
 * @brief Applies one descriptor action before a child is made runnable.
 * @param process Child context with its inherited descriptors.
 * @param action Copied action validated by the spawning syscall.
 * @return Zero or a negative error.
 */
int ApplyAction(Process& process, const MiniOSSpawnAction& action) noexcept {
    if (action.operation_ == MINIOS_SPAWN_CLOSE) {
        return CloseDescriptor(process, action.fd_);
    }
    if (action.target_ < 0 ||
        static_cast<unsigned>(action.target_) >= process.limits_.descriptors_.rlim_cur) {
        return -kBadDescriptor;
    }
    if (action.operation_ == MINIOS_SPAWN_DUP2) {
        const int result = CopyDescriptor(process, action.fd_, action.target_);
        if (result < 0) {
            return result;
        }
        process.descriptors_[result].SetFlags(0);
        return 0;
    }
    if (action.operation_ != MINIOS_SPAWN_OPEN || action.path_[sizeof(action.path_) - 1] != '\0') {
        return -kInvalid;
    }

    static_cast<void>(CloseDescriptor(process, action.target_));
    const int opened = OpenForProcess(process, action.path_, action.flags_, action.mode_);
    if (opened < 0) {
        return opened;
    }
    if (opened == action.target_) {
        return 0;
    }

    const int result = CopyDescriptor(process, opened, action.target_);
    static_cast<void>(CloseDescriptor(process, opened));
    return result < 0 ? result : 0;
}

/**
 * @brief Initializes a fresh process's dispositions from its parent.
 * @param child New slot without published user execution.
 * @param parent Optional signal inheritance source.
 * @param exec True to keep inherited ignores and reset caught handlers.
 */
void InitializeSignals(Process& child, const Process* parent, bool exec) noexcept {
    DiscardSignals(child.pending_signals_, UINT64_MAX);
    child.stopped_    = false;
    child.wait_event_ = 0;
    for (unsigned index = 0; index < kSignalCount; ++index) {
        SignalAction action   = parent == nullptr ? SignalAction{} : parent->signals_[index];
        child.signals_[index] = exec && action.handler_ != kSigIgnore ? SignalAction{} : action;
    }
}

/**
 * @brief Checks for a process group in the specified session.
 * @param session ID of the session containing the group.
 * @param group Candidate group ID.
 * @return True if a process slot still belongs to that group.
 */
bool HasProcessGroup(unsigned session, unsigned group) noexcept {
    for (const Process& member : g_tasks) {
        if (member.id_ != 0 && member.session_ == session && member.group_ == group) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Without user accounts the task budget includes live threads and direct children.
 */
bool TaskLimitReached(const Process& process) noexcept {
    const auto limit = process.limits_.nproc_.rlim_cur;
    if (limit == RLIM_INFINITY) {
        return false;
    }
    rlim_t count = 0;
    for (auto* peer = process.threads_; peer; peer = peer->process_next_) {
        if (peer->state_ != ThreadState::ZOMBIE && ++count >= limit) {
            return true;
        }
    }
    for (auto* child = process.first_child_; child; child = child->next_sibling_) {
        if (++count >= limit) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Creates an independent process with inherited descriptions and a new ELF image.
 * @param parent Parent process, or null for a kernel launch.
 * @param executable Resolved file to load.
 * @param startup Copied arguments and environment.
 * @param actions Optional descriptor actions, applied in order.
 * @param signalMask Signal mask inherited from the caller.
 * @param priority Scheduling priority inherited from the caller.
 * @param attributes Optional checked process creation attributes.
 * @return New PID or a negative error without a published child.
 */
int64_t Spawn(
    Process*                     parent,
    const RomFile&               executable,
    const Startup&               startup,
    const MiniOSSpawnActions*    actions    = nullptr,
    uint64_t                     signalMask = 0,
    unsigned                     priority   = 0,
    const MiniOSSpawnAttributes* attributes = nullptr) noexcept {
    if (parent &&
        (TaskLimitReached(*parent) || parent->limits_.stack_.rlim_cur < kStackPages * kUserPage)) {
        return -kAgain;
    }
    Thread*  reserved = AllocateThreadSlot();
    Process* process  = AllocateProcessSlot();
    if (reserved == nullptr || process == nullptr) {
        return -kAgain;
    }

    const auto slot   = reserved->slot_index_;
    Thread&    thread = *reserved;
    Process&   child  = *process;
    thread.ResetSlot();
    child.cpu_ticks_ = child.next_cpu_warning_ = 0;
    child.limits_                              = parent ? parent->limits_ : kInitialLimits;
    child.nice_                                = parent ? parent->nice_ : 0;
    child.file_locks_                          = 0;
    child.pinned_pages_                        = 0;
    child.space_.SetResidentLimit(child.limits_.rss_.rlim_cur);
    child.space_.SetLimit(child.limits_.address_space_.rlim_cur);
    const int prepared = PrepareProgram(child.space_, thread.frame_, slot, executable, startup);
    if (prepared != 0) {
        return prepared;
    }

    const unsigned flags      = attributes == nullptr ? 0 : attributes->flags_;
    const bool     newSession = parent == nullptr || (flags & MINIOS_SPAWN_SET_SESSION) != 0;

    /*
     * File actions can use /dev/tty or open a controlling terminal for a new session.
     * The scheduler cannot see the child until its saved thread is made runnable.
     */
    child.id_                = g_nextTaskId;
    child.namespace_id_      = parent ? parent->namespace_id_ : 0;
    child.mount_root_        = parent ? parent->mount_root_ : 0;
    child.working_directory_ = parent == nullptr ? 0 : parent->working_directory_;
    child.group_             = newSession ? child.id_ : parent->group_;
    child.session_           = newSession ? child.id_ : parent->session_;
    if ((flags & MINIOS_SPAWN_SET_GROUP) != 0) {
        child.group_ = attributes->group_ == 0 ? child.id_ : attributes->group_;
    }
    if (!InitializeDescriptors(child, parent)) {
        child.id_ = 0;
        child.space_.Reset();
        return -kNoMemory;
    }
    if (actions != nullptr) {
        for (unsigned index = 0; index < actions->count_; ++index) {
            const int status = ApplyAction(child, actions->values_[index]);
            if (status != 0) {
                child.id_ = 0;
#if MINIOS_MODULE_pty
                if (newSession) {
                    ReleasePtySession(child.session_);
                }
#endif
                CloseDescriptors(child);
                child.space_.Reset();
                return status;
            }
        }
    }
    CloseDescriptors(child, true);
    InitializeSignals(child, parent, true);
    if ((flags & MINIOS_SPAWN_SET_DEFAULT) != 0) {
        for (unsigned signal = 1; signal <= kSignalCount; ++signal) {
            if ((attributes->defaults_ & SignalBit(signal)) != 0) {
                child.signals_[signal - 1] = {};
            }
        }
    }

    /*
     * Real and effective user/group IDs are equal in the single-user model.
     */
    ++g_nextTaskId;
    child.executed_     = true;
    child.exited_       = false;
    child.status_       = 0;
    child.compat_abi_   = executable.compat_abi_;
    child.heap_break_   = 0;
    child.vfork_parent_ = nullptr;
    thread.process_     = &child;
    thread.signal_mask_ = (flags & MINIOS_SPAWN_SET_MASK) != 0
                              ? attributes->mask_ & ~kUnblockableSignals
                              : signalMask;
    thread.managed_stack_ =
        thread.frame_.pc_ >= kLargeImageBase ? kInterpreterStack : StackBase(slot);
    thread.id_       = child.id_;
    thread.result_   = 0;
    thread.priority_ = priority;
    LinkChild(child, parent);
    SetThreadState(thread, ThreadState::RUNNABLE);
    return child.LocalId(child.id_);
}

/**
 * @brief Resolves and copies the inputs shared by spawn and execve.
 * @param process Requesting process.
 * @param path User pointer to the executable path.
 * @param argv User argument vector.
 * @param envp User environment vector.
 * @param executable Output borrowed executable view.
 * @param startup Output copied string vectors.
 * @return Zero or a negative ABI error.
 */
int ReadLaunch(
    const Process& process,
    uintptr_t      path,
    uintptr_t      argv,
    uintptr_t      envp,
    RomFile&       executable,
    Startup&       startup) noexcept {
    char name[kExecutablePath];
    int  status = process.space_.ReadString(path, name, sizeof(name), kNameTooLong);
    if (status == 0) {
        status = FindExecutable(process.working_directory_, name, executable);
    }
    if (status == 0) {
        status = ReadVector(process.space_, argv, startup.arguments_, startup.arguments_count_);
    }
    if (status == 0) {
        status = ReadVector(process.space_, envp, startup.environment_, startup.environment_count_);
    }
    return status;
}

/**
 * @brief Starts a child only after checking all arguments, actions and PID output.
 * @param thread Caller and parent of the new process.
 * @param args Saved POSIX spawn argument registers.
 * @param call Spawn syscall selecting the layout of the optional attribute record.
 * @return Zero or a negative error. Candidate lookup errors are positive.
 */
int64_t SpawnFromUser(Thread& thread, const uint64_t* args, Syscall call) noexcept {
    Process&        process = *thread.process_;
    const uintptr_t output  = args[0];
    if (!process.space_.PrepareWrite(output, sizeof(int))) {
        return -kFault;
    }
    MiniOSSpawnAttributes attributes{};
    const bool            candidate     = call == Syscall::SPAWN_CANDIDATE;
    const bool            hasAttributes = candidate ? args[5] != 0 : call != Syscall::SPAWN;
    unsigned              priority      = thread.priority_;
    if (hasAttributes) {
        const bool   extended = candidate || call == Syscall::SPAWN_WITH_SCHEDULING;
        const size_t size     = extended ? sizeof(attributes)
                                         : __builtin_offsetof(MiniOSSpawnAttributes, sched_policy_);
        if (!process.space_.Read(&attributes, args[5], size)) {
            return -kFault;
        }

        const unsigned validFlags = extended ? MINIOS_SPAWN_VALID_FLAGS
                                             : MINIOS_SPAWN_VALID_FLAGS & ~MINIOS_SPAWN_SCHED_FLAGS;
        if ((attributes.flags_ & ~validFlags) != 0) {
            return -kInvalid;
        }
        if ((attributes.flags_ & MINIOS_SPAWN_SCHED_FLAGS) != 0) {
            const int policy = (attributes.flags_ & MINIOS_SPAWN_SET_SCHED_POLICY) != 0
                                   ? attributes.sched_policy_
                                   : SchedulingPolicy(priority);
            if (!IsSchedulingPriority(policy, attributes.sched_priority_)) {
                return -kInvalid;
            }
            priority = static_cast<unsigned>(attributes.sched_priority_);
            if (priority > thread.priority_ &&
                priority > thread.process_->limits_.rtprio_.rlim_cur) {
                return -kPermission;
            }
        }
        if ((attributes.flags_ & MINIOS_SPAWN_SET_GROUP) != 0) {
            if (attributes.group_ < 0 || (attributes.flags_ & MINIOS_SPAWN_SET_SESSION) != 0) {
                return -kInvalid;
            }
            if (attributes.group_ != 0 && !HasProcessGroup(process.session_, attributes.group_)) {
                return -kPermission;
            }
        }
    }
    RomFile   executable{};
    Startup   startup{};
    const int status = ReadLaunch(process, args[1], args[2], args[3], executable, startup);
    if (status != 0) {
        /*
         * Only lookup failures may advance PATH. Replaying file actions could
         * truncate files twice or hide the error from a failed redirection.
         */
        return candidate ? -status : status;
    }
    MiniOSSpawnActions        data{};
    const MiniOSSpawnActions* actions = nullptr;
    if (args[4] != 0) {
        if (!process.space_.Read(&data, args[4], sizeof(data))) {
            return -kFault;
        }
        if (data.count_ > MINIOS_SPAWN_ACTION_LIMIT) {
            return -kInvalid;
        }
        actions = &data;
    }
    const int pid = static_cast<int>(Spawn(
        &process,
        executable,
        startup,
        actions,
        thread.signal_mask_,
        priority,
        hasAttributes ? &attributes : nullptr));
    if (pid < 0) {
        return pid;
    }
    static_cast<void>(process.space_.WriteDirect(output, &pid, sizeof(pid)));
    return 0;
}

/**
 * @brief Stages a replacement ELF, keeping the caller intact until validation succeeds.
 * @param thread Calling thread and owner of the current context.
 * @param args Saved execve argument registers.
 * @return Zero when the new frame is ready, or a negative error in the old program.
 */
int ReplaceProgram(Thread& thread, const uint64_t* args) noexcept {
    Process&  process = *thread.process_;
    RomFile   executable{};
    Startup   startup{};
    const int loaded = ReadLaunch(process, args[0], args[1], args[2], executable, startup);
    if (loaded != 0) {
        return loaded;
    }

    if (process.limits_.stack_.rlim_cur < kStackPages * kUserPage) {
        return -kNoMemory;
    }

    UserContext frame{};
    const auto  slot = thread.slot_index_;
    g_exec_stage.SetResidentLimit(process.limits_.rss_.rlim_cur);
    g_exec_stage.SetLimit(process.limits_.address_space_.rlim_cur);
    const int prepared = PrepareProgram(g_exec_stage, frame, slot, executable, startup);
    if (prepared != 0) {
        return prepared;
    }

    for (Thread* peer = process.threads_; peer != nullptr;) {
        Thread* next = peer->process_next_;
        if (peer != &thread) {
            SetThreadState(*peer, ThreadState::FREE);
        }
        peer = next;
    }
#if MINIOS_MODULE_io_uring
    ForgetRingOwner(process);
#endif
    CloseDescriptors(process, true);
    ResumeVforkParent(process);
    ActivateKernelMemory();
#if MINIOS_MODULE_named_semaphore
    ForgetSemaphoreMappings(process);
#endif
    process.space_.ReplaceWith(g_exec_stage);
    UpdateDonor(process);
    DiscardFpsimd(thread.fpsimd_);
    thread.fpsimd_      = {};
    thread.frame_       = frame;
    process.compat_abi_ = executable.compat_abi_;
    process.executed_   = true;
    process.heap_break_ = 0;
    thread.id_          = process.id_;
    thread.clear_tid_   = 0;
    thread.managed_stack_ =
        thread.frame_.pc_ >= kLargeImageBase ? kInterpreterStack : StackBase(slot);
    ResetSignalHandlersOnExec(thread);
    return 0;
}

/**
 * @brief Matches a POSIX process selection against a candidate.
 * @param candidate Process in the calling namespace.
 * @param selector Positive ID, zero for caller's group, -1 for all, or negative group ID.
 * @param group Caller's group.
 * @return True when the process is selected.
 */
bool MatchesProcess(const Process& candidate, int selector, const Process& caller) noexcept {
    if (selector > 0) {
        return caller.LocalId(candidate.id_) == static_cast<unsigned>(selector);
    }
    if (selector == -1) {
        return true;
    }

    return selector == 0 ? candidate.group_ == caller.group_
                         : caller.LocalId(candidate.group_) ==
                               static_cast<unsigned>(-static_cast<int64_t>(selector));
}

/**
 * @brief Moves the caller or a direct child within the caller's session.
 * @param caller Requesting process.
 * @param pid Target PID, or zero for the caller.
 * @param group New group, or zero for the target PID.
 * @return Zero or a negative ABI error.
 */
int ChangeProcessGroup(Process& caller, int pid, int group) noexcept {
    if (pid < 0 || group < 0) {
        return -kInvalid;
    }
    Process* target = pid == 0 ? &caller : FindProcess(caller, static_cast<unsigned>(pid));
    if (target == nullptr || target->exited_ || (target != &caller && target->parent_ != &caller)) {
        return -kNoThread;
    }
    if (target != &caller && target->executed_) {
        return -kAccess;
    }
    if (target->session_ != caller.session_ || target->id_ == target->session_) {
        return -kPermission;
    }

    const unsigned desired = group == 0 ? target->id_
                                        : static_cast<unsigned>(group) +
                                              (caller.namespace_id_ ? caller.namespace_id_ - 1 : 0);
    if (desired != target->id_ && !HasProcessGroup(caller.session_, desired)) {
        return -kPermission;
    }

    target->group_ = desired;
    return 0;
}

/**
 * @brief Queries the group or session of a process.
 * @param caller Requesting process.
 * @param pid Target PID, or zero for caller.
 * @param session True for a session ID and false for a process group.
 * @return ID or a negative ABI error.
 */
int64_t ReadProcessGroup(const Process& caller, int pid, bool session) noexcept {
    const Process* target = pid == 0 ? &caller : FindProcess(caller, static_cast<unsigned>(pid));
    if (pid < 0 || target == nullptr) {
        return -kNoThread;
    }

    return caller.LocalId(session ? target->session_ : target->group_);
}

/**
 * @brief Creates a new session and process group for a process that is not a group leader.
 * @param caller Requesting process.
 * @return New session ID or EPERM if a matching group exists.
 */
int64_t CreateSession(Process& caller) noexcept {
    for (const Process& member : g_tasks) {
        if (member.id_ != 0 && member.group_ == caller.id_) {
            return -kPermission;
        }
    }
    caller.session_ = caller.id_;
    caller.group_   = caller.id_;
    return caller.LocalId(caller.session_);
}

/**
 * @brief Checks child exit state and reaps exactly one matching child when available.
 * @param process Calling parent.
 * @param pid Child or group selector.
 * @param status Optional writable address for the wait status.
 * @param options WNOHANG, WUNTRACED and WCONTINUED bits.
 * @param waitQueue Receives the resource to watch if the wait would block.
 * @return PID, zero for WNOHANG, a negated error or kBlocked.
 */
int64_t WaitChild(
    Process&    process,
    int         pid,
    uintptr_t   status,
    unsigned    options,
    WaitQueue*& waitQueue) noexcept {
    if ((options & ~(kWaitNoHang | kWaitStopped | kWaitContinued)) != 0) {
        return -kInvalid;
    }
    WaitQueue* eligible = nullptr;
    for (Process* entry = process.first_child_; entry != nullptr; entry = entry->next_sibling_) {
        Process& child = *entry;
        if (!MatchesProcess(child, pid, process)) {
            continue;
        }
        if (child.exited_) {
            if (status != 0 &&
                !process.space_.Write(status, &child.status_, sizeof(child.status_))) {
                return -kFault;
            }

            const unsigned result = process.LocalId(child.id_);
            UnlinkChild(child);
            child.id_ = 0;
            return result;
        }

        const bool continued = child.wait_event_ == 0xffff;
        if (child.wait_event_ != 0 &&
            (options & (continued ? kWaitContinued : kWaitStopped)) != 0) {
            if (status != 0 &&
                !process.space_.Write(status, &child.wait_event_, sizeof(child.wait_event_))) {
                return -kFault;
            }

            child.wait_event_ = 0;
            return process.LocalId(child.id_);
        }
        if (pid > 0) {
            eligible = &child.status_waiters_;
            break;
        }
        eligible = &process.child_waiters_;
    }
    if (eligible == nullptr) {
        return -kNoChild;
    }
    if ((options & kWaitNoHang) != 0) {
        return 0;
    }
    waitQueue = eligible;
    return kBlocked;
}

/**
 * @brief Creates a native thread in the calling process.
 * @param caller Thread whose address space and signal mask are inherited.
 * @param args Registers containing the output pointer, entry, callback and optional attributes.
 * @param call ABI operation selecting inherited or explicit scheduling.
 * @return Zero or a negated ABI error.
 */
int64_t CreateThread(Thread& caller, const uint64_t* args, Syscall call) noexcept {
    const bool explicitPriority = call == Syscall::CREATE_THREAD_SCHEDULED;
    if (explicitPriority && (args[4] > kSchedMaximumPriority || args[5] > 1)) {
        return -kInvalid;
    }

    const uintptr_t output   = args[0];
    const uintptr_t entry    = args[1];
    const uintptr_t function = args[2];
    Process&        process  = *caller.process_;
    if (!process.space_.PrepareWrite(output, sizeof(uint64_t))) {
        return -kFault;
    }
    if (!process.space_.Allows(entry, 4, MemoryAccess::EXECUTE) ||
        !process.space_.Allows(function, 4, MemoryAccess::EXECUTE) || entry % 4 || function % 4) {
        return -kInvalid;
    }
    if (explicitPriority && args[4] > process.limits_.rtprio_.rlim_cur &&
        args[4] > caller.priority_) {
        return -kPermission;
    }
    if (process.limits_.stack_.rlim_cur < kStackPages * kUserPage) {
        return -kAgain;
    }
    if (TaskLimitReached(process)) {
        return -kAgain;
    }
    Thread* thread = NewThread(process, entry, function, args[3]);
    if (thread == nullptr) {
        return -kAgain;
    }
    InheritFloatingEnvironment(thread->fpsimd_);
    thread->priority_    = explicitPriority ? static_cast<unsigned>(args[4]) : caller.priority_;
    thread->signal_mask_ = caller.signal_mask_;
    thread->detached_ = explicitPriority ? args[5] != 0 : call == Syscall::CREATE_DETACHED_THREAD;
    const uint64_t id = thread->id_;
    static_cast<void>(process.space_.WriteDirect(output, &id, sizeof(id)));
    SetThreadState(*thread, ThreadState::RUNNABLE);
    GroupThreadLaunch(caller, *thread);
    return 0;
}

/**
 * @brief Collects a terminated thread of the same process.
 * @param caller Calling thread.
 * @param id Target thread ID.
 * @param output Optional destination for the return pointer value.
 * @param waitQueue Receives the target's queue if the join would block.
 * @return Zero, kBlocked or a negated ABI error.
 */
int64_t JoinThread(Thread& caller, uint64_t id, uintptr_t output, WaitQueue*& waitQueue) noexcept {
    if (id == caller.id_) {
        return -kDeadlock;
    }
    for (Thread* entry = caller.process_->threads_; entry != nullptr;
         entry         = entry->process_next_) {
        Thread& target = *entry;
        if (target.id_ != id) {
            continue;
        }
        if (target.detached_) {
            return -kInvalid;
        }
        if (target.state_ != ThreadState::ZOMBIE) {
            waitQueue = &target.join_waiters_;
            return kBlocked;
        }
        if (output != 0 &&
            !caller.process_->space_.Write(output, &target.result_, sizeof(target.result_))) {
            return -kFault;
        }
        SetThreadState(target, ThreadState::FREE);
        return 0;
    }

    return -kNoThread;
}

/**
 * @brief Transfers responsibility for collecting a native thread to the kernel.
 * @param process Calling process that owns the target thread.
 * @param id Target thread ID.
 * @return Zero or a negative ABI error.
 */
int DetachThread(Process& process, uint64_t id) noexcept {
    for (Thread* entry = process.threads_; entry != nullptr; entry = entry->process_next_) {
        Thread& target = *entry;
        if (target.id_ != id) {
            continue;
        }
        if (target.detached_) {
            return -kInvalid;
        }

        target.detached_ = true;
        WakeWaiters(target.join_waiters_);
        if (target.state_ == ThreadState::ZOMBIE) {
            SetThreadState(target, ThreadState::FREE);
        }
        return 0;
    }

    return -kNoThread;
}

/**
 * @brief Finishes the current thread and reaps its process if no thread can continue.
 * @param thread Exiting thread.
 * @param value Opaque result used by pthread_join.
 */
void ExitThread(Thread& thread, uintptr_t value) noexcept {
    thread.result_ = value;
    WakeWaiters(thread.join_waiters_);
    ReleaseStack(thread, thread.detached_ ? ThreadState::FREE : ThreadState::ZOMBIE);
    for (const Thread* peer = thread.process_->threads_; peer != nullptr;
         peer               = peer->process_next_) {
        if (peer->state_ != ThreadState::ZOMBIE) {
            return;
        }
    }
    ExitProcess(*thread.process_, 0);
}

/**
 * @brief Maps anonymous memory or a shared or private view of a readable object.
 * @param process Descriptor owner and recipient of the mapping.
 * @param args Address, length, protection, flags, descriptor and byte offset.
 * @return Allocated address or a negated ABI error.
 */
int64_t MapMemory(Process& process, const uint64_t* args) noexcept {
#if MINIOS_MODULE_io_uring
    if (!(args[3] & kMapAnonymous) && GetDescriptor(process, args[4]) == DescriptorKind::RING) {
        return MapRing(process, args);
    }
#endif

    const bool shared    = args[3] == (kMapShared | kMapAnonymous);
    const bool deferred  = args[3] == (kMapPrivate | kMapAnonymous | kMapNoReserve);
    const bool anonymous = shared || deferred || args[3] == (kMapPrivate | kMapAnonymous);
    const bool guard     = anonymous && !shared && !args[2];
    if (args[1] == 0 || args[1] > kExtendedMapEnd - kExtendedMapStart || args[0] != 0 ||
        (args[2] && args[2] != kProtRead && args[2] != (kProtRead | kProtWrite)) ||
        (!anonymous && args[3] != kMapPrivate && args[3] != kMapShared) ||
        (anonymous && (args[4] != UINT64_MAX || args[5] != 0)) ||
        (!anonymous && (args[5] > INT64_MAX || args[5] % kUserPage != 0))) {
        return -kInvalid;
    }

    const auto     access      = !args[2]                 ? MemoryAccess::NONE
                                 : (args[2] & kProtWrite) ? MemoryAccess::READ_WRITE
                                                          : MemoryAccess::READ_ONLY;
    const uint8_t* source      = nullptr;
    const size_t   pages       = (args[1] + kUserPage - 1) / kUserPage;
    size_t         initialized = 0;
    size_t         pastEnd     = 0;
    if (!anonymous) {
        size_t    fileSize = 0;
        const int status   = GetFileMapping(process, args[4], source, fileSize);
        if (status != 0) {
            return status;
        }
        if (args[3] == kMapShared) {
            return MapSharedFile(process, args[4], args[5], pages, access);
        }

        const size_t offset    = args[5];
        const size_t available = offset < fileSize ? fileSize - offset : 0;
        const size_t capacity  = pages * kUserPage;
        initialized            = available < capacity ? available : capacity;
        if (initialized != 0) {
            source += offset;
        }

        /*
         * The final partial file page is zero-filled. Whole pages beyond it fault with SIGBUS.
         */
        pastEnd = pages - (initialized + kUserPage - 1) / kUserPage;
    }

    AddressSpace&   space = process.space_;
    const uintptr_t start = space.FindFree(pages);
    using Mapping         = AddressSpace::Mapping;
    const auto mode       = shared      ? Mapping::SHARED
                            : guard     ? Mapping::DEFERRED
                            : deferred  ? Mapping::LAZY_ANONYMOUS
                            : anonymous ? Mapping::ANONYMOUS
                                        : Mapping::PRIVATE;
    if (anonymous && !shared && !guard &&
        space.AnonymousPages() + pages > process.limits_.data_.rlim_cur / kUserPage) {
        return -kNoMemory;
    }
    /*
     * Populate the private snapshot through its supervisor alias in a single pass.
     * The requested user permissions, including PROT_NONE, remain in effect.
     */
    const ImageRange bytes{source, initialized, 0};
    if (start == 0 ||
        !space.Map(start, pages, access, pastEnd, mode, true, initialized ? &bytes : nullptr)) {
        return -kNoMemory;
    }
    if (!anonymous) {
        const unsigned inode = FileInode(*process.descriptors_[args[4]].Get());
        if (!space.TrackFile(start, pages, inode, args[5])) {
            space.Unmap(start, pages);
            return -kNoMemory;
        }
    }

    return start;
}

/**
 * @brief Removes pages from the private allocation region.
 * @param space Caller address space.
 * @param address Page-aligned user virtual start.
 * @param length Number of bytes in the interval.
 * @return Zero on success or a negated ABI error.
 */
int64_t UnmapMemory(AddressSpace& space, uintptr_t address, size_t length) noexcept {
    if (address % kUserPage != 0 || length == 0 || !space.ContainsMapping(address, length)) {
        return -kInvalid;
    }
    space.Unmap(address, (length + kUserPage - 1) / kUserPage);
    return 0;
}

/**
 * @brief Runs read or write against the caller's open description.
 * @param thread Caller and owner of terminal timeout state.
 * @param call Read or write operation.
 * @param args System call registers.
 * @return Bytes transferred, an error, or the I/O wait marker.
 */
int64_t DispatchIo(Thread& thread, Syscall call, const uint64_t* args) noexcept {
    Process&   process = *thread.process_;
    const bool reading = call == Syscall::READ;
    switch (GetDescriptor(process, args[0])) {
    case DescriptorKind::EVENT:
    case DescriptorKind::TIMER:
        return TransferEventFd(
            process, *process.descriptors_[args[0]].Get(), args[1], args[2], reading);
    case DescriptorKind::EPOLL:       return -kInvalid;
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::CONSOLE_OUT: {
        const auto flags = process.descriptors_[args[0]].Get()->status_;
        if ((flags & kAccessMask) == (reading ? kWriteOnly : kReadOnly)) {
            return -kBadDescriptor;
        }
        const bool nonblocking = (flags & kOpenNonblock) != 0;
        return reading ? ReadTerminal(thread, args[1], args[2], nonblocking)
                       : WriteTerminal(thread, args[1], args[2], nonblocking);
    }
#if MINIOS_MODULE_pty
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:  return TransferPty(thread, args, reading);
#endif
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE: {
        auto&           endpoint = *process.descriptors_[args[0]].Get();
        const IoVectors vector{args[1], args[2]};
        return reading == (endpoint.kind_ == DescriptorKind::PIPE_READ)
                   ? TransferPipe(process, endpoint, vector, 1, args[2])
                   : -kBadDescriptor;
    }
    case DescriptorKind::LOCAL_SOCKET:
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:       return DispatchSocket(process, call, args);
    case DescriptorKind::MEDIA:
    case DescriptorKind::FILE:         return DispatchFile(process, call, args);
    default:                           return -kBadDescriptor;
    }
}

/**
 * @brief Snapshots vector metadata once and preserves record and atomic-write boundaries.
 * @param thread Current I/O owner.
 * @param call Native or translated READV or WRITEV.
 * @param args Descriptor, user iovec array and number of entries.
 * @return Bytes transferred, a negative error, or a wait marker before any progress.
 */
int64_t DispatchVectorIo(Thread& thread, Syscall call, const uint64_t* args) noexcept {
    Process&    process = *thread.process_;
    Descriptor* slot    = ResolveDescriptor(process, args[0]);
    if (!slot) {
        return -kBadDescriptor;
    }
    if (args[2] > IoVectors::kLimit || (!args[2] && !process.compat_abi_)) {
        return -kInvalid;
    }

    const unsigned entries = static_cast<unsigned>(args[2]);
    IoVectors      vectors;
    if (const int error = vectors.Import(process.space_, args[1], entries)) {
        return error;
    }
    size_t length = 0;
    for (unsigned i = 0; i < entries; ++i) {
        if (vectors[i].size_ > INT64_MAX - length) {
            return -kInvalid;
        }
        length += vectors[i].size_;
    }
    const bool       reading     = call == Syscall::READV;
    OpenDescription& description = *slot->Get();
    if ((description.status_ & kAccessMask) == (reading ? kWriteOnly : kReadOnly)) {
        return -kBadDescriptor;
    }
    if (!length) {
        return 0;
    }

#if MINIOS_MODULE_local_sockets
    if (description.kind_ == DescriptorKind::LOCAL_SOCKET) {
        return TransferLocal(process, description, vectors, entries, length, reading);
    }
#endif
    if (description.kind_ == DescriptorKind::PIPE_READ ||
        description.kind_ == DescriptorKind::PIPE_WRITE) {
        return reading == (description.kind_ == DescriptorKind::PIPE_READ)
                   ? TransferPipe(process, description, vectors, entries, length)
                   : -kBadDescriptor;
    }
    if (reading && (description.kind_ == DescriptorKind::EVENT ||
                    description.kind_ == DescriptorKind::TIMER)) {
        return TransferEventFd(process, description, 0, length, true, &vectors, entries);
    }
    if (reading && description.kind_ == DescriptorKind::SOCKET) {
        return ReadDatagram(process, description, vectors, entries, length);
    }
    if (reading && description.kind_ == DescriptorKind::CONSOLE_IN) {
        return ReadTerminal(
            thread, 0, length, (description.status_ & kOpenNonblock) != 0, &vectors, entries);
    }
#if MINIOS_MODULE_pty
    if (reading && description.kind_ == DescriptorKind::PTY_SLAVE) {
        const uint64_t request[] = {args[0], 0, length};
        return TransferPty(thread, request, true, &vectors, entries);
    }
#endif

    /*
     * CPU 0 serializes the shared offset. Once progress is visible a later wait or
     * error must return the prefix instead of restarting the entire system call.
     */
    const Syscall scalar = reading ? Syscall::READ : Syscall::WRITE;
    int64_t       total  = 0;
    for (unsigned i = 0; i < entries; ++i) {
        if (!vectors[i].size_) {
            continue;
        }

        const uint64_t request[] = {args[0], vectors[i].address_, vectors[i].size_, 0, 0, 0};
        const int64_t  count     = DispatchIo(thread, scalar, request);
        if (count < 0) {
            return total ? total : count;
        }
        total += count;
        if (static_cast<size_t>(count) != vectors[i].size_) {
            break;
        }
    }
    return total;
}

/**
 * @brief Handles per-slot flags, shared status flags and descriptor duplication.
 * @param process Descriptor owner.
 * @param args Descriptor, command and optional argument.
 * @return Command result or a negative error.
 */
int ControlDescriptor(Process& process, const uint64_t* args) noexcept {
    Descriptor* slot = ResolveDescriptor(process, args[0]);
    if (slot == nullptr) {
        return -kBadDescriptor;
    }
    switch (args[1]) {
#if MINIOS_MODULE_file_locks
    case kFcntlGetLock:
    case kFcntlSetLock:
        return ControlFileLock(process, *slot->Get(), args[2], args[1] == kFcntlGetLock);
#endif
    case kFcntlGetPipeSize:
    case kFcntlSetPipeSize:
        return ControlPipeSize(*slot->Get(), args[1] == kFcntlSetPipeSize, args[2]);
    case kFcntlGetFd: return slot->Flags();
    case kFcntlSetFd:
        if ((args[2] & ~static_cast<uint64_t>(kCloseOnExec | kCloseOnFork)) != 0) {
            return -kInvalid;
        }
        slot->SetFlags(args[2]);
        return 0;
    case kFcntlGetFl: return slot->Get()->status_;
    case kFcntlSetFl: {
        OpenDescription& description = *slot->Get();
        description.status_          = (description.status_ & ~kMutableStatus) |
                                       (static_cast<unsigned>(args[2]) & kMutableStatus);
        if (description.ring_source_) {
#if MINIOS_MODULE_io_uring
            NotifyRingSource(description);
#endif
        }
        if (auto* local = LocalWaitQueue(description)) {
            WakeIoWaiters(*local);
            WakeIoWaiters(MultiplexedIoWaitQueue());
        } else if (auto* counter = CounterWaitQueue(description)) {
            WakeIoWaiters(*counter);
        } else if (WaitQueue* pipe = PipeWaitQueue(description); pipe != nullptr) {
            WakeIoWaiters(*pipe);
            WakeIoWaiters(MultiplexedIoWaitQueue());
        } else {
            WakeIo();
        }
        return 0;
    }
    case kFcntlDuplicate:
    case kFcntlDuplicateClofork:
    case kFcntlDuplicateCloexec:
        return args[2] >= process.limits_.descriptors_.rlim_cur
                   ? -kInvalid
                   : ClaimDescriptor(process, *slot->Get(), DuplicateFlags(args[1]), args[2]);
    default: return -kInvalid;
    }
}

/**
 * @brief Forks a process, optionally lending its memory to a vfork child until exec or exit.
 * @param parent Calling thread and process resources.
 * @param slot Available scheduler slot for the child.
 * @param stack Nonzero child stack for a single-threaded, parent-suspending vfork.
 * @return Child PID or a negative ABI error without a published child.
 */
int ForkProcess(Thread& parent, Thread& slot, uintptr_t stack = 0, unsigned root = 0) noexcept {
    Process& source = *parent.process_;
    if (source.vfork_parent_ != nullptr) {
        return -kNotImplemented;
    }
    if (stack != 0) {
        if (stack % 16 != 0 || stack < 16 ||
            !source.space_.Allows(stack - 16, 16, MemoryAccess::READ_WRITE)) {
            return -kFault;
        }
        if (source.threads_ != &parent || parent.process_next_ != nullptr) {
            return -kNotImplemented;
        }
    }
    if (TaskLimitReached(source)) {
        return -kAgain;
    }
    Process* process = AllocateProcessSlot();
    if (process == nullptr) {
        return -kAgain;
    }
    Process& child   = *process;
    child.cpu_ticks_ = child.next_cpu_warning_ = 0;
    child.limits_                              = source.limits_;
    child.nice_                                = source.nice_;
    child.file_locks_                          = 0;
    child.pinned_pages_                        = 0;
    child.space_.SetResidentLimit(child.limits_.rss_.rlim_cur);
    child.space_.SetLimit(child.limits_.address_space_.rlim_cur);

    /*
     * Descriptor inheritance may allocate frames. Complete it before vfork moves the parent MMU.
     */
    if (!InitializeDescriptors(child, &source, root != 0)) {
        return -kNoMemory;
    }
    if (stack == 0) {
        if (!child.space_.ShareFrom(source.space_)) {
            CloseDescriptors(child);
            return -kNoMemory;
        }

        /*
         * The native runtime stores errno at the bottom of its managed stack.
         * Separate TLS and the active stack before publishing the child. Both
         * errno and a subsequent call frame must remain writable at exhaustion.
         */
        if (!source.compat_abi_) {
            /*
             * Leave room for the caller's first private data write (e.g. storing the PID).
             */
            const uintptr_t spare = ClaimPhysicalPage();
            const bool      ready = spare &&
                                    child.space_.PrepareWrite(parent.managed_stack_, sizeof(int)) &&
                                    child.space_.PrepareWrite(parent.frame_.stack_ - 1, 1);
            if (spare) {
                ReleasePhysicalPage(spare);
            }
            if (!ready) {
                child.space_.Reset();
                CloseDescriptors(child);
                return -kNoMemory;
            }
        }
    } else {
        /*
         * The only parent thread will be parked. Moving the same pages retains memory sharing.
         */
        ActivateKernelMemory();
        child.space_.Initialize(source.space_.UserBase());
#if MINIOS_MODULE_io_uring
        ForgetRingOwner(source);
#endif
        child.space_.ReplaceWith(source.space_);
        UpdateDonor(source);
    }
#if MINIOS_MODULE_named_semaphore
    if (!stack && !CopySemaphoreMappings(child, source)) {
        child.space_.Reset();
        CloseDescriptors(child);
        return -kNoMemory;
    }
#endif
    UpdateDonor(child);

    InitializeSignals(child, &source, false);
    child.id_                = g_nextTaskId++;
    child.namespace_id_      = root ? child.id_ : source.namespace_id_;
    child.mount_root_        = root ? root : source.mount_root_;
    child.group_             = root ? child.id_ : source.group_;
    child.session_           = root ? child.id_ : source.session_;
    child.executed_          = false;
    child.working_directory_ = root ? root : source.working_directory_;
    child.status_            = 0;
    child.exited_            = false;
    child.compat_abi_        = source.compat_abi_;
    child.heap_break_        = source.heap_break_;
    child.vfork_parent_      = stack != 0 ? &source : nullptr;

    slot.ResetSlot();
    slot.process_             = &child;
    slot.id_                  = child.id_;
    slot.frame_               = parent.frame_;
    slot.frame_.registers_[0] = 0;
    slot.signal_mask_         = parent.signal_mask_;
    slot.priority_            = parent.priority_;
    slot.signal_stack_        = parent.signal_stack_;
    slot.signal_depth_        = parent.signal_depth_;
    slot.managed_stack_       = parent.managed_stack_;
    for (unsigned index = 0; index < slot.signal_depth_; ++index) {
        slot.signal_frames_[index] = parent.signal_frames_[index];
    }
    if (stack != 0) {
        slot.frame_.stack_          = stack;
        parent.frame_.registers_[0] = source.LocalId(child.id_);
        SetThreadState(parent, ThreadState::VFORK);
    }
    CaptureFpsimd(slot.fpsimd_);
    LinkChild(child, &source);
    SetThreadState(slot, ThreadState::RUNNABLE);
    return static_cast<int>(source.LocalId(child.id_));
}

#if MINIOS_MODULE_select
/**
 * @brief Decodes compatibility pselect6's sixth argument containing a signal pointer and mask
 * width.
 * @param thread Calling compatibility ABI thread.
 * @param args Six saved syscall arguments.
 * @return Multiplexer result or a negative ABI error.
 */
int64_t SelectCompatDescriptors(Thread& thread, const uint64_t* args) noexcept {
    uint64_t maskArguments[2]{};
    if (args[5] != 0 &&
        !thread.process_->space_.Read(maskArguments, args[5], sizeof(maskArguments))) {
        return -kFault;
    }

    return SelectDescriptors(thread, args, maskArguments[0], maskArguments[1]);
}
#endif

/**
 * @brief Delivers one validated process or thread signal request.
 * @param caller Sending thread or null for a kernel-generated signal.
 * @param process Destination process.
 * @param recipient Optional destination thread.
 * @param number Signal number or zero for an existence check.
 * @param queued True when supplied by sigqueue.
 * @param value Sender's opaque sigval.
 * @return Zero, or EAGAIN when a real-time occurrence cannot be queued.
 */
int SendToProcess(
    const Thread* caller,
    Process&      process,
    Thread*       recipient,
    unsigned      number,
    bool          queued = false,
    uint64_t      value  = 0,
    int           origin = kSiQueue) noexcept {
    if (number == 0 || process.exited_) {
        return 0;
    }

    if (number == kSigContinue || IsStopSignal(number)) {
        const uint64_t stopMask  = SignalBit(19) | SignalBit(20) | SignalBit(21) | SignalBit(22);
        const uint64_t cancelled = number == kSigContinue ? stopMask : SignalBit(kSigContinue);
        DiscardSignals(process.pending_signals_, cancelled);
        for (Thread* thread = process.threads_; thread != nullptr; thread = thread->process_next_) {
            DiscardSignals(thread->pending_signals_, cancelled);
        }
        if (number == kSigContinue && process.stopped_) {
            process.stopped_    = false;
            process.wait_event_ = 0xffff;
            RefreshProcessThreads(process);
            static_cast<void>(NotifyChild(process, 6, kSigContinue));
        }
    }
    if (!IgnoresSignal(process, number)) {
        SignalQueue& pending =
            recipient == nullptr ? process.pending_signals_ : recipient->pending_signals_;
        const int code =
            caller == nullptr ? 128 : (queued ? origin : (recipient == nullptr ? 0 : kSiThread));
        const unsigned sender = caller == nullptr ? 0 : process.LocalId(caller->process_->id_);
        if (queued && number >= kFirstRealtimeSignal &&
            process.limits_.sigpending_.rlim_cur != RLIM_INFINITY) {
            rlim_t used = process.pending_signals_.realtime_count_;
            for (auto* peer = process.threads_; peer; peer = peer->process_next_) {
                used += peer->pending_signals_.realtime_count_;
            }
            if (used >= process.limits_.sigpending_.rlim_cur) {
                return -kAgain;
            }
        }
        if (!QueueSchedulerSignal(pending, {number, code, sender, 0, 0, value})) {
            return -kAgain;
        }
    }
    return 0;
}

/**
 * @brief Sends a signal to a PID, a process group or a thread of a specified process.
 * @param caller Sending thread.
 * @param pid Process or group selector.
 * @param tid Positive destination TID, or zero for process-directed delivery.
 * @param number Signal number or zero for an existence check.
 * @return Zero or a negative ABI error.
 */
int SendSignal(Thread& caller, int pid, int tid, uint64_t number) noexcept {
    if (number > kSignalCount || tid < 0 || (tid != 0 && pid <= 0)) {
        return -kInvalid;
    }
    if (tid != 0) {
        for (Thread& recipient : g_threads) {
            if (recipient.state_ != ThreadState::FREE &&
                recipient.id_ == static_cast<unsigned>(tid) &&
                caller.process_->CanSee(*recipient.process_) &&
                caller.process_->LocalId(recipient.process_->id_) == static_cast<unsigned>(pid)) {
                if (recipient.state_ == ThreadState::ZOMBIE) {
                    return caller.process_->compat_abi_ ? -kNoThread : 0;
                }
                return SendToProcess(&caller, *recipient.process_, &recipient, number);
            }
        }
        return -kNoThread;
    }

    bool matched   = false;
    bool delivered = false;
    for (Process& process : g_tasks) {
        if (process.id_ == 0 || !caller.process_->CanSee(process) ||
            !MatchesProcess(process, pid, *caller.process_) ||
            (pid == -1 && caller.process_->compat_abi_ && &process == caller.process_)) {
            continue;
        }
        matched = true;
        delivered |= SendToProcess(&caller, process, nullptr, number) == 0;
    }
    return !matched ? -kNoThread : (delivered ? 0 : -kAgain);
}

/**
 * @brief Sends sigqueue metadata to a positive PID using the caller's actual identity.
 * @param thread Calling thread.
 * @param args PID, signal number and native value or compatibility siginfo_t pointer.
 * @param compat True for compatibility rt_sigqueueinfo.
 * @return Zero or a negative ABI error.
 */
int SendQueuedSignal(Thread& thread, const uint64_t* args, bool compat) noexcept {
    const int pid = static_cast<int>(args[0]);
    if (pid <= 0 || args[1] > kSignalCount) {
        return -kInvalid;
    }
    uint64_t value = args[2];
    if (compat && args[1] != 0) {
        const AddressSpace& space = thread.process_->space_;
        int32_t             code;
        if (!space.Allows(args[2], kSignalInfoSize, MemoryAccess::READ_ONLY) ||
            !space.Read(&code, args[2] + 8, sizeof(code)) ||
            !space.Read(&value, args[2] + kQueuedValueOffset, sizeof(value))) {
            return -kFault;
        }
        if (code != kSiQueue) {
            return -kPermission;
        }
    }
    for (Process& target : g_tasks) {
        if (thread.process_->CanSee(target) &&
            thread.process_->LocalId(target.id_) == static_cast<unsigned>(pid)) {
            return SendToProcess(
                &thread, target, nullptr, static_cast<unsigned>(args[1]), true, value);
        }
    }
    return -kNoThread;
}

/**
 * @brief Installs a disposition and clears signals made ignorable by the new action.
 * @param thread Calling thread.
 * @param args Four common sigaction registers.
 * @return Zero or a negative ABI error.
 */
int InstallSignalAction(Thread& thread, const uint64_t* args) noexcept {
    Process&  process = *thread.process_;
    const int result  = ChangeSignalAction(process, args);
    if (result == 0 && args[1] != 0 && IgnoresSignal(process, args[0])) {
        const uint64_t bit = SignalBit(args[0]);
        DiscardSignals(process.pending_signals_, bit);
        for (Thread* peer = process.threads_; peer != nullptr; peer = peer->process_next_) {
            DiscardSignals(peer->pending_signals_, bit);
        }
    }
    return result;
}

/**
 * @brief Applies one pending signal just before returning to EL0.
 * @param thread Selected scheduling slot with its floating-point state installed.
 * @return True if the scheduler must select another context.
 */
bool DeliverSignals(Thread& thread) noexcept {
    Process& process = *thread.process_;
    for (;;) {
        const SignalInfo info = TakeSignal(thread);
        if (info.number_ == 0) {
            return false;
        }
        if (IgnoresSignal(process, info.number_)) {
            continue;
        }

        const SignalAction action = process.signals_[info.number_ - 1];
        if (action.handler_ == 0) {
            if (IsStopSignal(info.number_)) {
                if (info.number_ != kSigStop && IsOrphanedGroup(process)) {
                    continue;
                }

                process.stopped_    = true;
                process.wait_event_ = (info.number_ << 8) | 0x7f;
                RefreshProcessThreads(process);
                static_cast<void>(NotifyChild(process, 5, info.number_));
            } else {
                ExitProcess(process, info.number_);
            }
            return true;
        }

        const uint64_t resumeMask = InterruptForSignal(thread, action);
        if (!EnterSignalHandler(thread, action, info, resumeMask)) {
            ExitProcess(process, kSigSegv);
            return true;
        }
        if ((action.flags_ & kSaResetHand) != 0) {
            process.signals_[info.number_ - 1] = {};
        }
        thread.signal_mask_ |= action.mask_;
        if ((action.flags_ & kSaNodefer) == 0) {
            thread.signal_mask_ |= SignalBit(info.number_);
        }
        return false;
    }
}

/**
 * @brief Restores a handler's interrupted context or exits the process on a bad frame.
 * @param thread Calling thread.
 */
void FinishSignalHandler(Thread& thread) noexcept {
    if (!ReturnFromSignal(thread)) {
        ExitProcess(*thread.process_, kSigSegv);
    } else {
        g_signalSelectionPending |= PendingSignals(thread) != 0;
    }
}

/**
 * @brief Dispatches ABI operations requiring scheduler access instead of process-only metadata.
 * @param thread Current thread.
 * @param number Original AArch64 syscall number.
 * @param args Compatibility ABI arguments.
 * @param result Output for calls which return in the same thread.
 * @return True when the caller must switch without returning through the generic path.
 */
bool DispatchCompatThread(
    Thread&         thread,
    uint64_t        number,
    const uint64_t* args,
    int64_t&        result) noexcept {
    switch (static_cast<CompatCall>(number)) {
#if MINIOS_MODULE_select
    case CompatCall::PSELECT6: result = SelectCompatDescriptors(thread, args); return false;
#endif
    case CompatCall::PPOLL: result = PollSignalDescriptors(thread, args); return false;
    case CompatCall::EXIT:  {
        DiscardFpsimd(thread.fpsimd_);
        SetThreadState(thread, ThreadState::FREE);
        if (thread.process_->threads_ == nullptr) {
            ExitProcess(*thread.process_, (args[0] & 0xff) << 8);
        } else if (!ClearChildThreadId(thread)) {
            /*
             * An uncleared TID would leave the remaining musl threads unable to join this one.
             */
            ExitProcess(*thread.process_, kSigKill);
        }
        return true;
    }
    case CompatCall::SET_TID_ADDRESS:
        thread.clear_tid_ = args[0];
        result            = thread.id_;
        return false;
    case CompatCall::KILL:
        result = SendSignal(thread, static_cast<int>(args[0]), 0, args[1]);
        return false;
    case CompatCall::TKILL:
        result = -kNoThread;
        for (Thread& recipient : g_threads) {
            if (recipient.state_ != ThreadState::FREE && recipient.state_ != ThreadState::ZOMBIE &&
                recipient.id_ == args[0]) {
                result = SendSignal(
                    thread,
                    thread.process_->LocalId(recipient.process_->id_),
                    recipient.id_,
                    args[1]);
                break;
            }
        }
        return false;
    case CompatCall::TGKILL:
        result = SendSignal(thread, static_cast<int>(args[0]), static_cast<int>(args[1]), args[2]);
        return false;
    case CompatCall::SIGALTSTACK:
        result = ChangeSignalStack(thread, args[0], args[1]);
        return false;
    case CompatCall::SIGSUSPEND:
        result = SuspendForSignal(thread, args[0], args[1]);
        g_signalSelectionPending |= result == 0 && PendingSignals(thread) != 0;
        return result == 0;
    case CompatCall::SIGACTION: result = InstallSignalAction(thread, args); return false;
    case CompatCall::SIGMASK:   result = ChangeSignalMask(thread, args); return false;
    case CompatCall::SIGPENDING:
        result = ReadPendingSignals(thread, args[0], args[1]);
        return false;
    case CompatCall::SIGTIMEDWAIT: result = WaitForQueuedSignal(thread, args); return false;
    case CompatCall::SIGQUEUEINFO: result = SendQueuedSignal(thread, args, true); return false;
    case CompatCall::SIGRETURN:    FinishSignalHandler(thread); return true;
    case CompatCall::SETPGID:
        result = ChangeProcessGroup(*thread.process_, args[0], args[1]);
        return false;
    case CompatCall::GETPGID:
        result = ReadProcessGroup(*thread.process_, args[0], false);
        return false;
    case CompatCall::GETSID:
        result = ReadProcessGroup(*thread.process_, args[0], true);
        return false;
    case CompatCall::SETSID:  result = CreateSession(*thread.process_); return false;
    case CompatCall::GETPPID: result = thread.process_->ParentId(); return false;
    case CompatCall::CLONE:
        if (Thread* child = AllocateThreadSlot(); child != nullptr) {
            if (args[0] == kCloneProcess && args[1] == 0) {
                result = ForkProcess(thread, *child);
                return false;
            }
            if (args[0] == kCloneBorrowAddressSpace && args[1] != 0) {
                result = ForkProcess(thread, *child, args[1]);
                return result > 0;
            }
            result = CloneCompatThread(thread, *child, g_nextTaskId, args);
            if (result > 0) {
                GroupThreadLaunch(thread, *child);
                ++g_nextTaskId;
            }
            return false;
        }
        result = -kAgain;
        return false;
    default: result = DispatchCompatSyscall(*thread.process_, number, args); return false;
    }
}

/**
 * @brief Gets or updates an ordinary or round-robin scheduling policy and priority.
 * @param caller User thread issuing the operation.
 * @param call Scheduling operation common to the native and compatibility ABIs.
 * @param args Registers containing the policy or thread selector and user pointers.
 * @return Scheduling value, zero or a negative ABI error.
 */
int DispatchScheduling(Thread& caller, Syscall call, const uint64_t* args) noexcept {
    const int selector = static_cast<int>(args[0]);
    if (call == Syscall::SCHED_GET_PRIORITY_MIN || call == Syscall::SCHED_GET_PRIORITY_MAX) {
        if (selector == kSchedOther) {
            return 0;
        }
        if (selector != kSchedRoundRobin) {
            return -kInvalid;
        }

        return call == Syscall::SCHED_GET_PRIORITY_MIN ? kSchedMinimumPriority
                                                       : kSchedMaximumPriority;
    }
    if (selector < 0) {
        return -kInvalid;
    }

    Process&   process       = *caller.process_;
    const bool withinProcess = !process.compat_abi_ && args[3] != 0;
    Thread*    target        = selector == 0 ? &caller : nullptr;
    if (target == nullptr) {
        for (Thread& thread : g_threads) {
            if (thread.id_ == static_cast<unsigned>(selector) &&
                thread.state_ != ThreadState::FREE && thread.state_ != ThreadState::ZOMBIE &&
                process.CanSee(*thread.process_) &&
                (!withinProcess || thread.process_ == &process)) {
                target = &thread;
                break;
            }
        }
        if (target == nullptr) {
            return -kNoThread;
        }
    }

    const int policy = SchedulingPolicy(target->priority_);
    switch (call) {
    case Syscall::SCHED_GETSCHEDULER: return policy;
    case Syscall::SCHED_GETPARAM:     {
        const int       priority     = static_cast<int>(target->priority_);
        const uintptr_t policyOutput = process.compat_abi_ ? 0 : args[2];
        if (!process.space_.PrepareWrite(args[1], sizeof(priority)) ||
            (policyOutput != 0 && !process.space_.PrepareWrite(policyOutput, sizeof(policy)))) {
            return -kFault;
        }
        static_cast<void>(process.space_.WriteDirect(args[1], &priority, sizeof(priority)));
        if (policyOutput != 0) {
            static_cast<void>(process.space_.WriteDirect(policyOutput, &policy, sizeof(policy)));
        }
        return 0;
    }
    case Syscall::SCHED_RR_GET_INTERVAL: {
        const TimeValue interval{0, kThreadSliceNanoseconds};
        return process.space_.Write(args[1], &interval, sizeof(interval)) ? 0 : -kFault;
    }
    case Syscall::SCHED_SETPARAM:
    case Syscall::SCHED_SETSCHEDULER: {
        const bool changesPolicy = call == Syscall::SCHED_SETSCHEDULER;
        const int  requested     = changesPolicy ? static_cast<int>(args[1]) : policy;
        int        priority      = 0;
        if (!process.space_.Read(&priority, args[changesPolicy ? 2 : 1], sizeof(priority))) {
            return -kFault;
        }
        if (!IsSchedulingPriority(requested, priority)) {
            return -kInvalid;
        }
        if (static_cast<unsigned>(priority) > target->priority_ &&
            static_cast<unsigned>(priority) > target->process_->limits_.rtprio_.rlim_cur) {
            return -kPermission;
        }
        if (target->priority_ != static_cast<unsigned>(priority)) {
            if (target->leased_cpu_) {
                QuiesceProcess(*target->process_);
            }
            SetThreadPriority(*target, static_cast<unsigned>(priority));
            ReorderFutexWait(*target);
        }
        g_signalSelectionPending |= PendingSignals(*target) != 0;
        /*
         * The native process API returns the previous policy. The pthread
         * and compatibility entry points retain their zero success result.
         */
        return changesPolicy && !withinProcess && !process.compat_abi_ ? policy : 0;
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Enrolls the caller in the queue for its blocked descriptor operation.
 * @param thread Caller with a saved restart context.
 * @param native True when the call uses a native syscall selector.
 * @param call Translated syscall selector, valid for native dispatch.
 * @param number Original syscall number, used for compatibility ABI passes without translation.
 * @param fd First syscall argument, a descriptor number for direct transfers.
 */
void ParkDescriptorCall(
    Thread&  thread,
    bool     native,
    Syscall  call,
    uint64_t number,
    uint64_t fd) noexcept {
#if MINIOS_MODULE_mqueue
    if (native && (call == Syscall::MQ_SEND || call == Syscall::MQ_RECEIVE)) {
        ParkIo(thread, MessageWaiters(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
#endif
    if (native && call == Syscall::DISPLAY_INPUT) {
        ParkIo(thread, DisplayIoWaitQueue());
        return;
    }
#if MINIOS_MODULE_io_uring
    if (native && call == Syscall::IO_URING_ENTER) {
        ParkIo(thread, RingWaitQueue(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
#endif
#if MINIOS_MODULE_kqueue
    if (native && call == Syscall::KEVENT) {
        ParkIo(thread, KqueueWaitQueue(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
#endif
#if MINIOS_MODULE_epoll
    if (native && (call == Syscall::EPOLL_PWAIT || call == Syscall::EPOLL_PWAIT2)) {
        ParkIo(thread, EpollWaitQueue(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
#endif

    const bool transfer = native && (call == Syscall::READ || call == Syscall::WRITE ||
                                     call == Syscall::READV || call == Syscall::WRITEV);
    if (transfer || (native && (call == Syscall::SEND || call == Syscall::SENDTO ||
                                call == Syscall::RECV || call == Syscall::RECVFROM ||
                                call == Syscall::SENDMSG || call == Syscall::RECVMSG ||
                                call == Syscall::ACCEPT || call == Syscall::ACCEPT4))) {
        if (Descriptor* slot = ResolveDescriptor(*thread.process_, fd); slot != nullptr) {
            if (auto* local = LocalWaitQueue(*slot->Get())) {
                ParkIo(thread, *local, fd);
                return;
            }
            WaitQueue* queue = PipeWaitQueue(*slot->Get());
            if (!queue) {
                queue = CounterWaitQueue(*slot->Get());
            }
            if (queue) {
                ParkIo(thread, *queue, fd);
                return;
            }
        }
    }
    const auto compat = static_cast<CompatCall>(number);
    const bool multiplexed =
        native ? (call == Syscall::POLL || call == Syscall::PPOLL || call == Syscall::PSELECT ||
                  call == Syscall::SPLICE || call == Syscall::TEE ||
                  (call == Syscall::CONNECT &&
                   GetDescriptor(*thread.process_, fd) == DescriptorKind::LOCAL_SOCKET))
               : (compat == CompatCall::PPOLL || compat == CompatCall::PSELECT6);
    ParkIo(thread, multiplexed ? MultiplexedIoWaitQueue() : DeviceIoWaitQueue());
}

/**
 * @brief Native cancellation points. Mutex futex waits do not opt in.
 */
bool CancellationPoint(Syscall call, const uint64_t* args) noexcept {
    switch (call) {
    case Syscall::TERMINAL: return args[1] == Abi::kTcBreak;
    case Syscall::READ:
    case Syscall::WRITE:
    case Syscall::READV:
    case Syscall::WRITEV:
    case Syscall::PREAD:
    case Syscall::PWRITE:
    case Syscall::OPEN:
    case Syscall::OPENAT:
    case Syscall::CLOSE:
    case Syscall::FSYNC:
    case Syscall::MSYNC:
    case Syscall::POLL:
    case Syscall::PPOLL:
    case Syscall::PSELECT:
    case Syscall::EPOLL_PWAIT:
    case Syscall::EPOLL_PWAIT2:
    case Syscall::SEND:
    case Syscall::SENDTO:
    case Syscall::SENDMSG:
    case Syscall::RECV:
    case Syscall::RECVFROM:
    case Syscall::RECVMSG:
    case Syscall::CONNECT:
    case Syscall::ACCEPT:
    case Syscall::ACCEPT4:
    case Syscall::CLOCK_NANOSLEEP:
#if MINIOS_MODULE_mqueue
    case Syscall::MQ_SEND:
    case Syscall::MQ_RECEIVE:
#endif
    case Syscall::SIGTIMEDWAIT:
    case Syscall::SIGSUSPEND:
    case Syscall::WAITPID:
    case Syscall::JOIN_THREAD:  return true;
    case Syscall::FUTEX:
        return args[4] == 1 && (args[1] & ~(kFutexPrivate | kFutexRealtime)) == kFutexWaitBitset;
    default: return false;
    }
}

/**
 * @brief Unlink any parked wait and run cleanup in the target's own EL0 context.
 */
void StartCancellation(Thread& target) noexcept {
    if (target.futex_mask_) {
        RemoveFutexWait(target);
    }
    if (target.io_begin_) {
#if MINIOS_MODULE_profile
        CompleteProfileIo(target, true);
#endif
    }
    RestoreTemporarySignalMask(target);
    target.parked_call_     = ThreadState::FREE;
    target.received_        = 0;
    target.timed_socket_    = false;
    target.remote_trap_     = false;
    target.deadline_        = 0;
    target.wait_signals_    = 0;
    target.cancel_disabled_ = true;
    target.frame_.pc_       = target.cancel_pc_;
    target.cancel_pc_       = 0;
    SetThreadState(target, ThreadState::RUNNABLE);
}

/**
 * @brief Send a same-process request or exchange the caller's cancellation policy.
 */
int64_t ChangeCancellation(Thread& caller, const uint64_t* args) noexcept {
    if (args[0] == 0) {
        if (!args[2] || args[2] % 4 ||
            !caller.process_->space_.Allows(args[2], 4, MemoryAccess::EXECUTE)) {
            return -kInvalid;
        }
        for (auto* peer = caller.process_->threads_; peer; peer = peer->process_next_) {
            if (peer->id_ != args[1]) {
                continue;
            }
            /*
             * An uncollected exit still owns its identity but has no live TLS.
             */
            if (peer->state_ == ThreadState::ZOMBIE) {
                return 0;
            }

            const uint8_t pending = 1;
            if (!caller.process_->space_.Write(
                    peer->frame_.tls_ + kCancellationPendingOffset, &pending, 1)) {
                return -kFault;
            }

            peer->cancel_pc_ = args[2];
            if (!peer->cancel_disabled_ && peer->state_ != ThreadState::VFORK &&
                (peer->cancel_async_ || (peer->state_ != ThreadState::RUNNABLE &&
                                         CancellationPoint(
                                             static_cast<Syscall>(peer->frame_.registers_[8]),
                                             peer->frame_.registers_)))) {
                StartCancellation(*peer);
            }
            return 0;
        }

        return -kNoThread;
    }
    if (args[0] > 3 || args[1] > 1) {
        return -kInvalid;
    }
    int previous = 0;
    if (args[0] != 3) {
        bool& setting = args[0] == 1 ? caller.cancel_disabled_ : caller.cancel_async_;
        previous      = setting;
        setting       = args[1];
    }
    if (caller.cancel_pc_ && !caller.cancel_disabled_ && (args[0] == 3 || caller.cancel_async_)) {
        StartCancellation(caller);
    }
    return previous;
}

/**
 * @brief Performs the current system call and updates the scheduler state when needed.
 * @param thread User caller with saved registers.
 * @param groupWake Set when a futex operation affected one or more waiters.
 * @return True if the caller requested a switch or can no longer run.
 */
bool Dispatch(Thread& thread, bool& groupWake) noexcept {
    [[maybe_unused]] const bool retry = thread.parked_call_ == ThreadState::IO;
    thread.parked_call_               = ThreadState::FREE;
    uint64_t*      registers          = thread.frame_.registers_;
    const uint64_t number             = registers[8];
    Process&       process            = *thread.process_;
    int64_t        result             = 0;
    ThreadState    blocked            = ThreadState::FREE;
    WaitQueue*     waitQueue          = nullptr;
    Syscall        call               = static_cast<Syscall>(number);
    uint64_t       normalized[6]      = {
        registers[0], registers[1], registers[2], registers[3], registers[4], registers[5]};
    const uint64_t* args = process.compat_abi_ ? normalized : registers;
    const bool      native =
        !process.compat_abi_ || TranslateCompatSyscall(process, number, normalized, call);
    MountScope mount(process.mount_root_);
#if MINIOS_MODULE_profile
    DispatchSample sample(thread, call, native, retry);
#endif
    if (!process.compat_abi_ && thread.cancel_pc_ && !thread.cancel_disabled_ &&
        CancellationPoint(call, args)) {
        StartCancellation(thread);
        return true;
    }
    if (!native) {
        if (DispatchCompatThread(thread, number, args, result)) {
            return true;
        }
    } else {
        switch (call) {
        case Syscall::WRITE:
        case Syscall::READ:       result = DispatchIo(thread, call, args); break;
        case Syscall::READV:
        case Syscall::WRITEV:     result = DispatchVectorIo(thread, call, args); break;
        case Syscall::TERMINAL:   result = ControlTerminal(thread, args); break;
        case Syscall::OPEN:
        case Syscall::LSEEK:
        case Syscall::MKDIR:
        case Syscall::UNLINK:
        case Syscall::RMDIR:
        case Syscall::STAT:
        case Syscall::FSTAT:
        case Syscall::READDIR:
        case Syscall::CHDIR:
        case Syscall::FCHDIR:
        case Syscall::GETCWD:
        case Syscall::OPENAT:
        case Syscall::MKDIRAT:
        case Syscall::SYMLINKAT:
        case Syscall::READLINKAT:
        case Syscall::FSTATAT:
        case Syscall::UNLINKAT:
        case Syscall::MOUNT:
        case Syscall::UMOUNT:
        case Syscall::RENAMEAT:
        case Syscall::TRUNCATE:
        case Syscall::FTRUNCATE:
        case Syscall::PREAD:
        case Syscall::PWRITE:
        case Syscall::FSYNC:      result = DispatchFile(process, call, args); break;
        case Syscall::GETENTROPY:
            result = CopyEntropyToUser(process.space_, args[0], args[1], true, true);
            if (result >= 0) {
                result = 0;
            }
            break;
        case Syscall::YIELD:
            YieldReadyThread(thread);
            registers[0] = 0;
            return true;
        case Syscall::SCHED_GETSCHEDULER:
        case Syscall::SCHED_SETSCHEDULER:
        case Syscall::SCHED_SETPARAM:
        case Syscall::SCHED_GETPARAM:
        case Syscall::SCHED_GET_PRIORITY_MAX:
        case Syscall::SCHED_GET_PRIORITY_MIN:
        case Syscall::SCHED_RR_GET_INTERVAL:  result = DispatchScheduling(thread, call, args); break;
        case Syscall::EXIT_PROCESS:           ExitProcess(process, (args[0] & 0xff) << 8); return true;
        case Syscall::SPAWN:
        case Syscall::SPAWN_WITH_ATTRIBUTES:
        case Syscall::SPAWN_CANDIDATE:
        case Syscall::SPAWN_WITH_SCHEDULING:  result = SpawnFromUser(thread, args, call); break;
#if MINIOS_MODULE_named_semaphore
        case Syscall::SEM_OPEN:
        case Syscall::SEM_CLOSE:
        case Syscall::SEM_UNLINK:
#endif
        case Syscall::SHM_OPEN:
        case Syscall::SHM_UNLINK: result = DispatchNamedIpc(thread, call, args); break;
#if MINIOS_MODULE_mqueue
        case Syscall::MQ_OPEN:
        case Syscall::MQ_UNLINK:
        case Syscall::MQ_SEND:
        case Syscall::MQ_RECEIVE:
        case Syscall::MQ_NOTIFY:
        case Syscall::MQ_CLOSE:
        case Syscall::MQ_ATTR:    result = DispatchMessages(thread, call, args); break;
#endif
        case Syscall::SYSTEM_SUSPEND: {
            if (process.namespace_id_ || !args[0] || args[0] > 60000) {
                result = process.namespace_id_ ? -kPermission : -kInvalid;
                break;
            }

            /*
             * No remote execution may cross a transport reset, even in other processes.
             */
            for (Process& task : g_tasks) {
                if (task.workers_) {
                    QuiesceProcess(task);
                }
            }
            if (VirtDevices().Suspended()) {
                result = SuspendVirtDevices(0) ? 0 : -kIo;
                break;
            }
            result = SyncFileSystem();
            if (!result) {
                StopTimer();
                result = SuspendVirtDevices(static_cast<unsigned>(args[0])) ? 0 : -kIo;
            }
            break;
        }
        case Syscall::CONTAINER_FORK: {
            if (process.namespace_id_ || process.space_.HasFileViews()) {
                result = -kUnsupported;
                break;
            }

            const int root = CreateMountView();
            if (root < 0) {
                result = root;
                break;
            }
            Thread* child = AllocateThreadSlot();
            result        = child ? ForkProcess(thread, *child, 0, root) : -kAgain;
            if (result < 0) {
                ReleaseMountView(root);
            }
            break;
        }
        case Syscall::FORK:
            if (Thread* child = AllocateThreadSlot(); child != nullptr) {
                result = ForkProcess(thread, *child);
            } else {
                result = -kAgain;
            }
            break;
        case Syscall::GETPPID: result = process.ParentId(); break;
        case Syscall::GETPGID: result = ReadProcessGroup(process, args[0], false); break;
        case Syscall::SETPGID: result = ChangeProcessGroup(process, args[0], args[1]); break;
        case Syscall::GETSID:  result = ReadProcessGroup(process, args[0], true); break;
        case Syscall::SETSID:  result = CreateSession(process); break;
        case Syscall::KILL:
            result = SendSignal(thread, static_cast<int>(args[0]), 0, args[1]);
            break;
        case Syscall::TGKILL:
            result =
                SendSignal(thread, static_cast<int>(args[0]), static_cast<int>(args[1]), args[2]);
            break;
        case Syscall::SIGACTION:    result = InstallSignalAction(thread, args); break;
        case Syscall::SIGMASK:      result = ChangeSignalMask(thread, args); break;
        case Syscall::SIGPENDING:   result = ReadPendingSignals(thread, args[0], args[1]); break;
        case Syscall::SIGQUEUE:     result = SendQueuedSignal(thread, args, false); break;
        case Syscall::SIGTIMEDWAIT: result = WaitForQueuedSignal(thread, args); break;
        case Syscall::SIGALTSTACK:  result = ChangeSignalStack(thread, args[0], args[1]); break;
        case Syscall::SIGRETURN:    FinishSignalHandler(thread); return true;
        case Syscall::SIGSUSPEND:
            result = SuspendForSignal(thread, args[0], args[1]);
            if (result == 0) {
                g_signalSelectionPending |= PendingSignals(thread) != 0;
                return true;
            }
            break;
        case Syscall::EXECVE:
            result = ReplaceProgram(thread, args);
            if (result == 0) {
                return true;
            }
            break;
        case Syscall::WAITPID:
            result  = WaitChild(process, args[0], args[1], args[2], waitQueue);
            blocked = ThreadState::CHILD;
            break;
        case Syscall::CREATE_THREAD:
        case Syscall::CREATE_DETACHED_THREAD:
        case Syscall::CREATE_THREAD_SCHEDULED: result = CreateThread(thread, args, call); break;
        case Syscall::THREAD_CANCEL:           result = ChangeCancellation(thread, args); break;
        case Syscall::DETACH_THREAD:           result = DetachThread(process, args[0]); break;
        case Syscall::JOIN_THREAD:
            result  = JoinThread(thread, args[0], args[1], waitQueue);
            blocked = ThreadState::JOIN;
            break;
        case Syscall::EXIT_THREAD: ExitThread(thread, args[0]); return true;
        case Syscall::FUTEX:
            result    = WaitOnFutex(thread, args);
            groupWake = result > 0;
            if (result == kParkOnFutex) {
                thread.parked_call_ = ThreadState::FUTEX;
                g_signalSelectionPending |= PendingSignals(thread) != 0;
                return true;
            }
            break;
        case Syscall::MLOCK:
        case Syscall::MUNLOCK: {
            const size_t limit = process.limits_.memlock_.rlim_cur / kUserPage;
            const size_t pins  = process.pinned_pages_;
            result             = process.space_.LockPages(
                args[0], args[1], call == Syscall::MLOCK, pins < limit ? limit - pins : 0);
            UpdateDonor(process);
            break;
        }
        case Syscall::MADVISE:
            result = process.space_.Advise(args[0], args[1], args[2]);
            UpdateDonor(process);
            break;
        case Syscall::MPROTECT: {
            if (args[0] % kUserPage ||
                (args[1] && !process.space_.ContainsMapping(args[0], args[1])) || args[2] > 5) {
                result = -kInvalid;
                break;
            }

            const auto access = !args[2]               ? MemoryAccess::NONE
                                : args[2] & 4          ? MemoryAccess::EXECUTE
                                : args[2] & kProtWrite ? MemoryAccess::READ_WRITE
                                                       : MemoryAccess::READ_ONLY;
            result = args[1] ? process.space_.Protect(
                                   args[0], (args[1] + kUserPage - 1) / kUserPage, access)
                             : 0;
            break;
        }
        case Syscall::MSYNC:  result = SyncMapping(process, args); break;
        case Syscall::MMAP:   result = MapMemory(process, args); break;
        case Syscall::MUNMAP: result = UnmapMemory(process.space_, args[0], args[1]); break;
#if MINIOS_MODULE_local_sockets
        case Syscall::SOCKETPAIR: result = OpenLocalPair(process, args); break;
#endif
        case Syscall::SOCKET:
        case Syscall::BIND:
        case Syscall::SENDTO:
        case Syscall::SENDFILETO:
        case Syscall::RECVFROM:
        case Syscall::CONNECT:
        case Syscall::LISTEN:
        case Syscall::ACCEPT:
        case Syscall::ACCEPT4:
        case Syscall::SENDMSG:
        case Syscall::RECVMSG:
        case Syscall::SEND:
        case Syscall::RECV:
        case Syscall::SETSOCKOPT:
        case Syscall::GETSOCKOPT:
        case Syscall::GETSOCKNAME:
        case Syscall::GETPEERNAME:
        case Syscall::SHUTDOWN:    {
            const bool receiving =
                call == Syscall::RECV || call == Syscall::RECVFROM || call == Syscall::RECVMSG;
            const bool all = receiving && (args[call == Syscall::RECVMSG ? 2 : 3] & kWaitAll);
            result         = DispatchSocket(process, call, args, all ? &thread.received_ : nullptr);
            break;
        }
        case Syscall::EVENTFD:
        case Syscall::TIMERFD_CREATE:
        case Syscall::TIMERFD_SETTIME:
        case Syscall::TIMERFD_GETTIME: result = ControlEventFd(process, call, args); break;
#if MINIOS_MODULE_epoll
        case Syscall::EPOLL_CREATE:
        case Syscall::EPOLL_CTL:
        case Syscall::EPOLL_PWAIT:
        case Syscall::EPOLL_PWAIT2: result = DispatchEpoll(thread, call, args); break;
#endif
        case Syscall::POLL:
            result = PollDescriptors(thread, args[0], args[1], static_cast<int>(args[2]));
            break;
        case Syscall::PPOLL: result = PollSignalDescriptors(thread, args); break;
#if MINIOS_MODULE_select
        case Syscall::PSELECT:
            result = SelectDescriptors(thread, args, args[5], sizeof(uint64_t));
            break;
#endif
        case Syscall::CLOCK_GETTIME:
        case Syscall::CLOCK_GETRES:
            result = WriteUserClock(
                process.space_, static_cast<int>(args[0]), args[1], call == Syscall::CLOCK_GETRES);
            break;
        case Syscall::CLOCK_NANOSLEEP:
            result = SleepUntil(thread, args);
            if (result == kWaitForIo) {
                result  = kBlocked;
                blocked = ThreadState::SLEEP;
            }
            break;
#if MINIOS_MODULE_kqueue
        case Syscall::KQUEUE: result = CreateKqueue(process); break;
        case Syscall::KEVENT: result = WaitKqueue(thread, args, retry); break;
#endif
#if MINIOS_MODULE_io_uring
        case Syscall::IO_URING_SETUP:    result = CreateRing(process, args[0], args[1]); break;
        case Syscall::IO_URING_REGISTER: result = RegisterRing(process, args); break;
        case Syscall::IO_URING_ENTER:    result = EnterRing(thread, args, retry); break;
#endif
#if MINIOS_MODULE_splice
        case Syscall::SPLICE:
        case Syscall::TEE:    result = SplicePipes(process, args, call == Syscall::TEE); break;
#endif
        case Syscall::PIPE2: result = OpenPipe(process, args[0], args[1]); break;
        case Syscall::DUP:
            if (Descriptor* slot = ResolveDescriptor(process, args[0]); slot != nullptr) {
                result = ClaimDescriptor(process, *slot->Get());
            } else {
                result = -kBadDescriptor;
            }
            break;
        case Syscall::DUP2:  result = CopyDescriptor(process, args[0], args[1]); break;
        case Syscall::FCNTL: result = ControlDescriptor(process, args); break;
#if MINIOS_MODULE_desktop
        case Syscall::DISPLAY_ACQUIRE:
        case Syscall::DISPLAY_PRESENT:
        case Syscall::DISPLAY_INPUT:   result = DispatchGraphics(process, call, args); break;
#endif
#if MINIOS_MODULE_identity
        case Syscall::GET_HOST_NAME:
            result =
                !args[1] || process.space_.Write(
                                args[0], kSystemIdentity.native_.nodename, HostNameBytes(args[1]))
                    ? 0
                    : -kFault;
            break;
        case Syscall::UNAME:
            result = process.space_.Write(
                         args[0], &kSystemIdentity.native_, sizeof(kSystemIdentity.native_))
                         ? 0
                         : -kFault;
            break;
#endif
        case Syscall::NICE:
        case Syscall::GET_PRIORITY:
        case Syscall::SET_PRIORITY: {
            const auto visit = [&](auto apply) {
                if (args[0] == PRIO_PROCESS) {
                    auto* target =
                        args[1] ? FindProcess(process, static_cast<unsigned>(args[1])) : &process;
                    if (target && !target->exited_) {
                        apply(*target);
                    }
                    return;
                }
                for (auto& target : g_tasks) {
                    if (target.id_ && !target.exited_ && process.CanSee(target) &&
                        MatchesPriority(
                            args[0],
                            args[1],
                            process.LocalId(target.group_),
                            process.LocalId(process.group_))) {
                        apply(target);
                    }
                }
            };
            result = ChangePriority(call, args[0], args[1], static_cast<int>(args[2]), visit);
            break;
        }
        case Syscall::PRLIMIT: {
            Process* target = &process;
            if (args[0] && args[0] != process.LocalId(process.id_)) {
                target = args[0] <= UINT32_MAX
                             ? FindProcess(process, static_cast<unsigned>(args[0]))
                             : nullptr;
                if (!target || target->exited_) {
                    result = -kNoThread;
                    break;
                }

                /*
                 * Workers can read descriptor bounds and claim private pages
                 * directly. Stop those readers before changing the target.
                 */
                if (args[2] && target->workers_) {
                    QuiesceProcess(*target);
                }
            }
            result = ChangeResourceLimit(process, *target, args);
            break;
        }
        case Syscall::SYSCTLBYNAME: {
            char name[64]{};
            result = process.space_.ReadString(args[0], name, sizeof(name), kNameTooLong);
            if (!result) {
                result = ConfigureReceiveBuffers(process.space_, name, args);
            }
            break;
        }
        case Syscall::CLOSE_RANGE: result = CloseRange(process, args[0], args[1], args[2]); break;
        case Syscall::CLOSE:       result = CloseDescriptor(process, args[0]); break;
        default:                   result = -kNotImplemented; break;
        }
    }
    if (native && result == kWaitForIo) {
        result = SocketWait(thread, call, args[0]);
    }
    if (thread.received_ && result != kWaitForIo) {
        /*
         * A timeout, later error or EOF cannot invalidate a delivered prefix.
         */
        result           = thread.received_ + (result > 0 ? result : 0);
        thread.received_ = 0;
    }
    if (process.file_limit_signal_) {
        process.file_limit_signal_ = false;
        static_cast<void>(
            SendSignal(thread, process.LocalId(process.id_), thread.id_, kSigFileSize));
    }
    if (result == -kBrokenPipe &&
        (call == Syscall::SENDMSG ? !(registers[2] & kNoSignal)
                                  : ((call != Syscall::SEND && call != Syscall::SENDTO) ||
                                     !(registers[3] & kNoSignal)))) {
        static_cast<void>(SendSignal(thread, process.LocalId(process.id_), thread.id_, kSigPipe));
    }
    if (result == kWaitForSignal) {
        result  = kBlocked;
        blocked = ThreadState::SIGNAL_WAIT;
    } else if (result == kWaitForIo) {
        result  = kBlocked;
        blocked = ThreadState::IO;
    }
    if (result == kBlocked) {
        /*
         * Restart the SVC with the original arguments once its resource state changes.
         */
        thread.frame_.pc_ -= 4;
        thread.parked_call_ = blocked;
        if (blocked == ThreadState::IO) {
            if (thread.io_begin_) {
#if MINIOS_MODULE_profile
                RecordProfilePark(thread);
#endif
            }
            ParkDescriptorCall(thread, native, call, number, args[0]);
        } else if (waitQueue != nullptr) {
            ParkOnQueue(thread, *waitQueue, blocked);
        } else {
            SetThreadState(thread, blocked);
        }
        g_signalSelectionPending |= PendingSignals(thread) != 0;
        return true;
    }
    if (thread.io_begin_) {
#if MINIOS_MODULE_profile
        CompleteProfileIo(thread, result < 0);
#endif
    }
    RestoreTemporarySignalMask(thread);
    thread.wait_signals_ = 0;
    thread.deadline_     = 0;
    thread.timed_socket_ = false;
    registers[0]         = result;
    return false;
}

/**
 * @brief Keeps sibling CPUs running across yields, futex calls and stable scalar I/O.
 * @details Descriptor state stays on the scheduler CPU. A read requiring copy-on-write
 * or a write that could raise SIGPIPE falls back to the full process barrier.
 */
bool CanKeepWorkers(const Thread& thread, const uint64_t* args) noexcept {
    Process& process = *thread.process_;

    /*
     * An unrelated file view or compressed page must not serialize an
     * ordinary wait/wake on a resident private word.
     */
    if (process.space_.NeedsPager()) {
        return IsUserFutex(process.compat_abi_, args[8]) && ResidentFutex(process.space_, args);
    }

    /*
     * A leased sibling keeps the process alive. Only the boot CPU removes the
     * exiting slot, and ClearTidDirect publishes the word before waking joiners.
     */
    if (process.compat_abi_ && args[8] == static_cast<uint64_t>(CompatCall::EXIT)) {
        const uintptr_t tid = thread.clear_tid_;
        return !tid ||
               (!(tid % sizeof(uint32_t)) && process.space_.CanWriteDirect(tid, sizeof(uint32_t)));
    }
    const auto mask = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::SIGMASK)
                                          : static_cast<uint64_t>(Syscall::SIGMASK);
    if (args[8] == mask) {
        return !args[2] || process.space_.CanWriteDirect(args[2], sizeof(thread.signal_mask_));
    }

    /*
     * Each futex bucket serializes the word comparison with waiter publication.
     */
    if (IsUserFutex(process.compat_abi_, args[8]) || IsUserYield(process.compat_abi_, args[8])) {
        return true;
    }

    const bool read = args[8] == (process.compat_abi_ ? 63 : static_cast<uint64_t>(Syscall::READ));
    if (!read && args[8] != (process.compat_abi_ ? 64 : static_cast<uint64_t>(Syscall::WRITE))) {
        return false;
    }

    const auto kind = GetDescriptor(process, args[0]);
    if (read) {
        return (kind == DescriptorKind::PIPE_READ || kind == DescriptorKind::EVENT ||
                kind == DescriptorKind::TIMER) &&
               process.space_.CanWriteDirect(args[1], args[2]);
    }
    return kind == DescriptorKind::EVENT ||
           (kind == DescriptorKind::PIPE_WRITE &&
            !(PipeEvents(*process.descriptors_[args[0]].Get()) & kPollError));
}

/**
 * @brief Complete nonblocking file calls on the device CPU without changing scheduling state.
 * @details All mappings and mutable metadata are stable for the duration of this call.
 * Calls requiring event delivery, profiling, disk I/O or fault handling use Dispatch.
 */
bool TryResidentIo(const Thread& thread, uint64_t* args) noexcept {
    const auto& process = *thread.process_;
    const auto  sync    = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::MSYNC)
                                              : static_cast<uint64_t>(Syscall::MSYNC);
    const auto  read    = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::PREAD)
                                              : static_cast<uint64_t>(Syscall::PREAD);
    if ((args[8] != sync && args[8] != read) || thread.cancel_pc_ || g_profile || g_workerLeases ||
        thread.parked_call_ != ThreadState::FREE || thread.suspended_for_signal_) {
        return false;
    }
    if (args[8] == read) {
        return TryReadResident(process, args);
    }

    const int status = SyncMapping(process, args, true);
    if (status == -kAgain) {
        return false;
    }
    args[0] = status;
    return true;
}

/**
 * @brief Handles an EL0 synchronous exception after installing its context on the boot CPU.
 * @param thread Caller or faulting user thread.
 * @param syndrome ESR_EL1 from the CPU on which the exception happened.
 * @param fault FAR_EL1 from the same exception.
 * @param groupWake Output hint shared by local and forwarded futex calls.
 * @return True when the caller must return through the scheduler.
 */
bool HandleUserSynchronous(
    Thread&   thread,
    uint64_t  syndrome,
    uintptr_t fault,
    bool&     groupWake) noexcept {
    const uint64_t exceptionClass = syndrome >> 26;
    Process&       process        = *thread.process_;
    const auto     pread          = process.compat_abi_ ? static_cast<uint64_t>(CompatCall::PREAD)
                                                        : static_cast<uint64_t>(Syscall::PREAD);
    auto*          args           = thread.frame_.registers_;
    if (exceptionClass == 0x15 &&
        (TryUserQuery(thread, thread.frame_) ||
         (!thread.cancel_pc_ && args[8] == pread && TryReadRom(process, args)))) {
        RestoreTemporarySignalMask(thread);
        thread.parked_call_  = ThreadState::FREE;
        thread.wait_signals_ = 0;
        thread.deadline_     = 0;
        return false;
    }

    AccountBootRuntime();
    if (process.workers_ && (exceptionClass != 0x15 || !CanKeepWorkers(thread, args))) {
        QuiesceProcess(process);
    }
    if (exceptionClass == 0x15) {
        return Dispatch(thread, groupWake);
    }

    /*
     * Permission faults and instruction fetches must never instantiate a file page.
     */
    if (exceptionClass == 0x24 && (syndrome & (0x3c | (1u << 10))) == 0x04 &&
        process.space_.ResolveDataPage(fault, syndrome & (1u << 6), true)) {
        return false;
    }

    /*
     * A user store to a copy-on-write leaf raises a data permission fault with a valid FAR.
     */
    constexpr uint64_t kindMask             = 0x3c | (1u << 6) | (1u << 8) | (1u << 10);
    constexpr uint64_t writePermissionFault = 0x0c | (1u << 6);
    if (exceptionClass == 0x24 && (syndrome & kindMask) == writePermissionFault &&
        process.space_.ResolveCopyOnWrite(fault, true)) {
        return false;
    }

    uintptr_t address = thread.frame_.pc_;
    unsigned  signal  = kSigSegv;
    int       cause   = 1;
    if ((exceptionClass == 0x20 || exceptionClass == 0x24) && (syndrome & (1u << 10)) == 0) {
        address = fault;
        if (exceptionClass == 0x24 && process.space_.IsPastFileEnd(address, syndrome & (1u << 6))) {
            signal = kSigBus;
            cause  = 2;
        } else if ((syndrome & 0x3c) == 0x0c) {
            cause = 2;
        }
    } else if (exceptionClass == 0 || exceptionClass == 0x0e) {
        signal = 4;
    } else if (exceptionClass == 0x2c) {
        signal = 8;
    } else if (exceptionClass == 0x3c) {
        signal = 5;
    }
    const uint64_t handler = thread.process_->signals_[signal - 1].handler_;
    if (handler <= kSigIgnore || (thread.signal_mask_ & SignalBit(signal)) != 0) {
        WriteText("posix: user fault pid ");
        WriteNumber(thread.process_->id_);
        WriteCharacter('\n');
        ExitProcess(*thread.process_, signal);
    } else {
        QueueSchedulerSignal(thread.pending_signals_, {signal, cause, 0, 0, address});
    }
    return true;
}

/**
 * @brief Selects a runnable context or returns to the kernel if the process tree has stopped.
 * @param donate Preserve the running ordinary timer across a voluntary handoff.
 * @return Context with its user mappings installed, or null for the invoking shell.
 */
const UserContext* Schedule(bool donate = false) noexcept {
    g_creator = nullptr;
    if (g_timerArmed && !donate) {
        /*
         * A sender can block on its reply before the receiver runs. Reuse
         * the unexpired timer only when that receiver is already first in line.
         */
        const Thread& previous = g_threads[g_current];
        const Thread* next     = FirstReadyThread();
        const bool    waiting =
            previous.state_ == ThreadState::IO || previous.state_ == ThreadState::FUTEX;
        if (!waiting || previous.priority_ || !next || next->local_handoff_ == Handoff::NONE ||
            (!g_handoffTimer && CpuCount() > 1)) {
            StopTimer();
        }
    }
    AccountBootRuntime();
    if (donate) {
        YieldReadyThread(g_threads[g_current]);
    }
    RotateReadyThread(g_threads[g_current]);
    for (;;) {
        TrimTasks();
        CollectWorkers();
        ServiceMappingWriteback();
        UpdateFairClock();
        if (PollNetwork()) {
            WakeIo();
        }
        RefreshDeadlines();
        if (Thread* next = FindRunnable(); next != nullptr) {
            /*
             * An ordinary yield with no local peer can retain the current
             * register bank. The checks above still collect worker returns,
             * poll devices and process deadlines before making this decision.
             */
            if (donate && next == &g_threads[g_current] && !next->ready_next_ &&
                !g_signalSelectionPending && !DeliverableSignals(*next)) {
                DispatchWorkers(false);
                if (TimedBudget(*next)) {
                    ArmTimer(false);
                }
                ResumeBootRuntime();
                return &next->frame_;
            }
            donate         = false;
            g_current      = next->slot_index_;
            Thread& thread = *next;
            if (g_timerArmed && thread.priority_) {
                /*
                 * Real-time threads always start with their own full quantum.
                 */
                StopTimer();
            }
            thread.process_->space_.Activate();
            SwitchFpsimd(thread.fpsimd_);
            bool groupWake = false;
            if (thread.remote_trap_) {
                thread.remote_trap_ = false;
                if (HandleUserSynchronous(
                        thread, thread.remote_syndrome_, thread.remote_fault_, groupWake)) {
                    RotateReadyThread(thread);
                    continue;
                }
            }
            if (DeliverableSignals(thread) != 0) {
                QuiesceProcess(*thread.process_);
            }
            if (DeliverSignals(thread)) {
                continue;
            }
            SetThreadState(thread, ThreadState::RUNNABLE);
            ArmTimer(StartWorkerSlices(groupWake));
            ResumeBootRuntime();
            return &thread.frame_;
        }
        if (g_timerArmed) {
            StopTimer();
        }
        ActivateKernelMemory();

        if (!HasWaitingThread()) {
            return nullptr;
        }
        if (g_workerLeases) {
            DispatchWorkers(false, true);
        }
        MiniOSWaitForInterrupt();
    }
}

}  // namespace

#if MINIOS_MODULE_mqueue
/**
 * @brief Delivers an arrival after publishing the first queued record.
 * @param sender Current sending thread.
 * @param owner Subscriber process.
 * @param number Requested signal.
 * @param value Registered payload.
 */
void SignalMessageArrival(
    Thread&   sender,
    Process&  owner,
    unsigned  number,
    uintptr_t value) noexcept {
    static_cast<void>(
        SendToProcess(&sender, owner, nullptr, number, true, value, Abi::kSiMessageQueue));
}
#endif

void UpdateProcessIdle(Process& process, bool idle) noexcept {
    if (idle && !process.space_.BeginIdleScan()) {
        return;
    }

    process.idle_since_ = idle ? CounterNow() : 0;
    UpdateDonor(process);
}

uintptr_t ReclaimOtherFrame(const AddressSpace& requester) noexcept {
    if (!g_nextDonor) {
        return 0;
    }

    const uint64_t start = CounterNow();

    /*
     * Explicit cold hints always take precedence. Wait at least one full
     * scheduling quantum before using an entirely blocked process as a donor.
     */
    const uint64_t minimumIdle = CounterInterval(1) / 100;
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (unsigned remaining = g_donorCount; remaining; --remaining) {
            Process& donor = *g_nextDonor;
            g_nextDonor    = donor.next_donor_;

            /*
             * No callbacks or recalls while holding an unfinished allocation.
             */
            if (donor.workers_ || &donor.space_ == &requester) {
                continue;
            }
            uintptr_t frame;
            if (!pass) {
                frame = donor.space_.ReclaimColdFrame();
            } else {
                if (!donor.idle_since_ || donor.runnable_threads_ ||
                    start - donor.idle_since_ < minimumIdle) {
                    continue;
                }
                frame = donor.space_.ReclaimIdleFrame();
                if (!frame) {
                    donor.idle_since_ = 0;
                }
            }
            UpdateDonor(donor);
            if (frame) {
                ++g_paging.remote_;
                g_paging.remote_ticks_ += CounterNow() - start;
                return frame;
            }
        }
    }
    return 0;
}

void RevokeFilePages(unsigned inode, unsigned length) noexcept {
    for (Process& process : g_tasks) {
        if (process.id_ && process.space_.HasFileViews()) {
            if (process.workers_) {
                QuiesceProcess(process);
            }
            process.space_.RevokeFilePages(inode, length);
        }
    }
}

/**
 * @brief Returns the timer heap entry provisioned alongside this thread index.
 */
Thread*& DeadlineSlot(unsigned index) noexcept {
    return g_threads.Timer(index);
}

/**
 * @brief Ensures that an asynchronous transfer observes a stable user address space.
 */
void PrepareRingTransfer(Process& process) noexcept {
    if (process.workers_) {
        QuiesceProcess(process);
    }
}

/**
 * @brief Enables EL1 translation and routes the virtual timer to the boot CPU.
 */
void InitializeProcesses() noexcept {
    InitializeMemory();
    InitializePhysicalPages();

    /*
     * Scale only the wait hash at boot. Task records follow actual demand.
     */
    const size_t estimate = AvailableBootRam() / 12 / sizeof(Thread);
    InitializeFutexQueues(estimate < kMaxSlots ? static_cast<unsigned>(estimate) : kMaxSlots);
    StopTimer();
    EnableVirtInterrupt(kTimer);
    InitializeClock();
    const uint64_t ticksPerMillisecond = CounterInterval(1) / 1000;
    InitializeFairScheduling(ticksPerMillisecond * 3);
    g_wakePreemptLag = ticksPerMillisecond;
    InitializeVirtDevices();
    InitializeFileSystem();
#if MINIOS_MODULE_desktop
    InitializeGraphicalSession();
#endif
    StartSecondaryCpus();
}

/**
 * @brief Checks active process slots for a working directory reference.
 * @param inode Directory in the mounted namespace.
 * @return True while a live process uses the directory.
 */
bool IsWorkingDirectory(unsigned inode) noexcept {
    for (const Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_ && process.working_directory_ == inode) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Checks that the requested group belongs to the controlling terminal session.
 * @param session Active session.
 * @param group Group being made foreground.
 * @return True when a live process in the session belongs to the group.
 */
bool TerminalGroupExists(unsigned session, unsigned group) noexcept {
    for (const Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_ && process.session_ == session &&
            process.group_ == group) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Checks for a member's live same-session parent outside the process group.
 * @param process Member of the group being tested.
 * @return True if no such parent exists.
 */
bool IsOrphanedGroup(const Process& process) noexcept {
    for (const Process& member : g_tasks) {
        if (member.id_ == 0 || member.exited_ || member.group_ != process.group_ ||
            member.session_ != process.session_) {
            continue;
        }

        const Process* parent = member.parent_;
        if (parent != nullptr && !parent->exited_ && parent->session_ == process.session_ &&
            parent->group_ != process.group_) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Sends a line discipline signal to all live members of the selected group.
 * @param session Terminal session.
 * @param group Destination group.
 * @param number Signal number.
 */
void SignalTerminalGroup(unsigned session, unsigned group, unsigned number) noexcept {
    for (Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_ && process.session_ == session &&
            process.group_ == group) {
            static_cast<void>(SendToProcess(nullptr, process, nullptr, number));
        }
    }
}

/**
 * @brief Clears the virtual timer interrupt source and records preemption.
 * @param interrupt IRQ ID returned by the interrupt controller.
 */
void HandleProcessInterrupt(unsigned interrupt) noexcept {
    if (interrupt == kTimer) {
        StopTimer();
        if (!CompleteKernelAlarm()) {
            ++g_timerIrqs;
        }
    } else if (interrupt == kVirtConsoleInterrupt) {
        ReceiveTerminalInterrupt();
    } else if (interrupt == kDeadlineTimerIrq) {
        AcknowledgeDeadline();
    } else if (Device* device = VirtInterruptDevice(interrupt)) {
#if MINIOS_MODULE_desktop
        if (device->Dispatch() && device->Owner() == &kVirtioInput) {
            WakeIoWaiters(DisplayIoWaitQueue());
        }
#else
        static_cast<void>(device->Dispatch());
#endif
    }
}

/**
 * @brief Starts a registered user program and reports its exit when the shell resumes.
 * @param path Path in the embedded executable catalog.
 * @param argument Optional shell argument.
 */
void RunPosixProgram(const char* path, const char* argument) noexcept {
    RomFile executable{};
    if (FindExecutable(0, path, executable) != 0) {
        WriteText("posix: executable not found\n");
        return;
    }

    Startup startup{};
    CopyText(startup.arguments_[0], path);
    startup.arguments_count_ = 1;
    if (argument != nullptr) {
        size_t length = 0;
        while (length < kStartupBytes && argument[length] != '\0') {
            ++length;
        }
        if (length == kStartupBytes) {
            WriteText("posix: argument too long\n");
            return;
        }
        CopyText(startup.arguments_[startup.arguments_count_++], argument);
    }
    CopyText(startup.environment_[0], "PATH=/bin");
    CopyText(startup.environment_[1], "HOME=/");
    startup.environment_count_ = 2;
    g_timerIrqs                = 0;
    g_initialStatus            = 0;
    const int64_t pid          = Spawn(nullptr, executable, startup);
    if (pid <= 0) {
        WriteText("posix: spawn failed\n");
        return;
    }
    g_initialPid = pid;
    BeginTerminalSession(g_initialPid);

    const UserContext* context = Schedule();
    if (context != nullptr) {
        MiniOSEnterUser(context);
    }
    EndTerminalSession();

    /*
     * A blocked join cycle has no way forward in a single foreground session.
     */
    for (Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_) {
            ExitProcess(process, 9);
        }
    }
    TrimTasks();
    g_armedThreadDeadline    = 0;
    g_signalSelectionPending = false;
    SetThreadDeadline(0);
    WriteText("posix: status ");
    WriteNumber(g_initialStatus);
    WriteText(", timer preemptions ");
    WriteNumber(g_timerIrqs);
    WriteCharacter('\n');
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Dispatches syscall and IRQ exceptions from EL0 and isolates user faults.
 * @param frame Snapshot of the interrupted user context.
 * @param irq True when the vector represents an interrupt.
 * @return Next user context or null to leave the foreground session.
 */
extern "C" const XOS::MiniOS::Detail::UserContext* MiniOSUserTrap(
    XOS::MiniOS::Detail::UserContext* frame,
    bool                              irq) noexcept {
    using namespace XOS::MiniOS::Detail;

    if (CpuIndex() != 0) {
        return RecordWorkerTrap(*frame, irq);
    }

    Thread& thread        = g_threads[g_current];
    bool    groupWake     = false;
    bool    launchExpired = false;
    bool    resident      = false;
    if (irq) {
        __builtin_memcpy_inline(&thread.frame_, frame, sizeof(*frame));
        AccountBootRuntime();
        const unsigned interrupt = DispatchVirtInterrupt();
        if (PollNetwork()) {
            WakeIo();
            return Schedule();
        }

#if MINIOS_MODULE_desktop
        const Device* device = VirtInterruptDevice(interrupt);
        const bool    input  = device && device->Owner() == &kVirtioInput;
#else
        constexpr bool input = false;
#endif
        if (interrupt == kTimer && g_creator == &thread) {
            /*
             * The launch deadline flushes new siblings, not the creator's slice.
             */
            g_creator     = nullptr;
            launchExpired = true;
        } else if (
            interrupt == kTimer || interrupt == kDeadlineTimerIrq ||
            interrupt == kWorkerInterrupt || interrupt == kVirtConsoleInterrupt || input) {
            return Schedule();
        }
    } else {
        uint64_t  syndrome;
        uintptr_t fault;
        asm volatile("mrs %0, esr_el1; mrs %1, far_el1" : "=r"(syndrome), "=r"(fault));
        resident = (syndrome >> 26) == 0x15 && TryResidentIo(thread, frame->registers_);
        if (!resident) {
            __builtin_memcpy_inline(&thread.frame_, frame, sizeof(*frame));
        }

        /*
         * Donate the rest of an ordinary time slice without disarming and
         * reprogramming the timer. The usual wakeup and signal checks still run.
         */
        if (!resident && (syndrome >> 26) == 0x15 && !thread.priority_ &&
            IsUserYield(thread.process_->compat_abi_, frame->registers_[8])) {
            thread.frame_.registers_[0] = 0;
            thread.parked_call_         = ThreadState::FREE;
            return Schedule(true);
        }
        if (!resident && HandleUserSynchronous(thread, syndrome, fault, groupWake)) {
            return Schedule();
        }
    }
    if (PollNetwork()) {
        AccountBootRuntime();
        WakeIo();
    }
    RefreshDeadlines();
    if (resident) {
        /*
         * Polling and deadline processing can wake another task. Keep the live
         * exception frame only if this is still the sole runnable thread.
         */
        if (!g_timerArmed && !g_creator && !g_signalSelectionPending && !g_workerLeases &&
            FirstReadyThread() == &thread && !NextReadyThread(thread) &&
            !DeliverableSignals(thread)) {
            ResumeBootRuntime();
            return frame;
        }
        __builtin_memcpy_inline(&thread.frame_, frame, sizeof(*frame));
    }
    TrimTasks();
    CollectWorkers();
    if (DeliverableSignals(thread) != 0) {
        g_signalSelectionPending = true;
        return Schedule();
    }

    const Thread* ready = FirstReadyThread();
    if (ready && ready->priority_ > thread.priority_) {
        return Schedule();
    }

    /*
     * At a launch deadline, offer idle CPUs to siblings before deciding if
     * they must displace the creator. Never bypass signal or priority checks.
     */
    bool handoff = false;
    if (launchExpired) {
        handoff = StartWorkerSlices(false);
        ready   = FirstReadyThread();
    }
    if (ready && !thread.priority_ && thread.virtual_runtime_ > ready->virtual_runtime_ &&
        thread.virtual_runtime_ - ready->virtual_runtime_ >= g_wakePreemptLag) {
        return Schedule();
    }
    ArmTimer(launchExpired ? handoff : StartWorkerSlices(groupWake));
    ResumeBootRuntime();
    return &thread.frame_;
}
