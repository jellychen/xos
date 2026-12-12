/**
 * @file process.cc
 * @brief AArch64 process creation, priority scheduling and syscall dispatch.
 */

#include "process/epoll.h"
#include "process/kqueue.h"
#include "process/io-ring.h"
#include "process/event-fd.h"
#include "process/process.h"

#include "drivers/virtio-input.h"
#include "graphics/session.h"

#include "abi/file.h"
#include "abi/spawn-actions.h"
#include "abi/spawn-attributes.h"
#include "abi/syscall.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/clock.h"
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
#include "process/io-wait.h"
#include "process/pipe.h"
#include "process/pty.h"
#include "process/ready-queue.h"
#include "process/signal.h"
#include "process/startup.h"
#include "process/subscription-list.h"
#include "process/task.h"
#include "process/task-table.h"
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

// Fallback task counts and guarded native stack geometry for nested signal frames.
constexpr unsigned kSmallProcessCount = 6;
constexpr unsigned kSmallThreadCount = 16;
constexpr unsigned kStackPages   = 4;
constexpr unsigned kTimer        = kVirtualTimerIrq;
constexpr int64_t  kBlocked      = -4096;

// CPU 0 owns and mutates the scheduler, address spaces and device state. Workers
// borrow a user thread for one slice and return to CPU 0 for system calls.
constinit Process g_smallTasks[kSmallProcessCount]{};
constinit TaskTable<Process> g_tasks{};
constinit Thread g_smallThreads[kSmallThreadCount]{};
constinit TaskTable<Thread> g_threads{};
constinit Thread* g_smallDeadlines[kSmallThreadCount]{};
constinit AddressSpace g_exec_stage{};
constinit unsigned     g_nextTaskId    = 1;
constinit unsigned     g_current       = 0;
constinit unsigned     g_initialPid    = 0;
constinit unsigned     g_initialStatus = 0;
constinit unsigned     g_timerIrqs     = 0;
constinit bool         g_timerArmed    = false;

// A queue or mask change may allow a parked thread to accept a pending signal.
constinit bool g_signalSelectionPending = false;

// Head of the contexts currently lent to secondary CPUs, owned by the boot CPU.
constinit Thread* g_workerLeases = nullptr;
// A leased thread's accounted runtime stays constant until collection.
constinit Thread* g_floorWorker = nullptr;

// Last scheduler deadline published to the timer shared with network events.
constinit uint64_t g_armedThreadDeadline = 0;

// Boot CPU's current ordinary interval and the minimum lag for wakeup preemption.
constinit uint64_t g_bootRunStart   = 0;
constinit uint64_t g_wakePreemptLag = 0;

/**
 * @brief Finds an unused process record and binds a tag when exposing a new slot.
 * @return Available record or null when the memory-sized table is full.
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
 * @brief Exposes an unused thread record for a new native or Linux thread.
 * @return Available record or null when the memory-sized table is full.
 */
Thread* AllocateThreadSlot() noexcept {
    for (Thread& thread : g_threads) {
        if (thread.state_ == ThreadState::FREE) {
            return &thread;
        }
    }
    return g_threads.Grow();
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

/**
 * @brief Accounts CPU 0 before changing which ordinary contexts can compete for it.
 */
void AccountBootRuntime() noexcept {
    if (g_bootRunStart != 0) {
        const uint64_t elapsed = CounterNow() - g_bootRunStart;
        g_bootRunStart         = 0;
        ChargeRuntime(g_threads[g_current], elapsed);
        UpdateFairClock();
    }
}

/**
 * @brief Opens an ordinary CPU interval on return to user execution.
 * @param thread Context selected on the boot CPU.
 */
void ResumeBootRuntime(const Thread& thread) noexcept {
    if (thread.priority_ == 0 && g_bootRunStart == 0) {
        g_bootRunStart = CounterNow();
    }
}

/**
 * @brief Copies remotely saved registers into their scheduler slots.
 */
void CollectWorkers() noexcept {
    while (const unsigned cpu = TakeCompletedCpu()) {
        const CpuWork* result = CompletedCpuWork(cpu);
        Thread& thread = *result->owner_;
        UnlinkSubscription<&Thread::next_lease_, &Thread::lease_link_>(thread);
        UnlinkSubscription<&Thread::next_worker_, &Thread::worker_link_>(thread);
        if (g_floorWorker == &thread) {
            g_floorWorker = nullptr;
        }
        __builtin_memcpy_inline(&thread.frame_, &result->frame_, sizeof(thread.frame_));
        thread.fpsimd_          = result->fpsimd_;
        thread.remote_trap_     = result->synchronous_;
        thread.remote_syndrome_ = result->syndrome_;
        thread.remote_fault_    = result->fault_;
        g_timerIrqs += result->expired_;
        ChargeRuntime(thread, result->run_ticks_);
        thread.next_lease_ = nullptr;
        thread.leased_cpu_ = 0;
        RefreshReadyThread(thread);
        g_signalSelectionPending |= PendingSignals(thread) != 0;
        ReleaseCpuWork(cpu);
    }
}

/**
 * @brief Interrupts user threads in a process before changing its mappings or lifetime.
 * @param process Process whose threads must no longer execute remotely.
 */
void QuiesceProcess(const Process& process) noexcept {
    for (const Thread* thread = process.workers_; thread; thread = thread->next_worker_) {
        if (!CompletedCpuWork(thread->leased_cpu_)) {
            RecallCpuWork(thread->leased_cpu_);
        }
    }
    // A worker publishes its result after leaving user mappings, before sending the wakeup.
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
        if (thread->priority_ < priority && CompletedCpuWork(thread->leased_cpu_) == nullptr) {
            lowest   = thread;
            priority = thread->priority_;
        }
    }
    if (lowest != nullptr) {
        RecallCpuWork(lowest->leased_cpu_);
    }
}

/**
 * @brief Dispatches by priority on idle workers and requests preemption when all are busy.
 */
void StartWorkerSlices() noexcept {
    if (CpuCount() == 1) {
        return;
    }
    unsigned cpu = FindIdleCpu();
    for (Thread* candidate = FirstReadyThread(); candidate != nullptr;) {
        Thread& thread = *candidate;
        candidate      = NextReadyThread(thread);
        if (&thread == &g_threads[g_current] || thread.remote_trap_ ||
            DeliverableSignals(thread) != 0) {
            continue;
        }
        if (cpu == 0) {
            PreemptLowerPriorityWorker(thread.priority_);
            return;
        }
        SaveMigratingFpsimd(thread.fpsimd_);
        thread.leased_cpu_ = cpu;
        InsertSubscription<&Thread::next_lease_, &Thread::lease_link_>(g_workerLeases, thread);
        InsertSubscription<&Thread::next_worker_, &Thread::worker_link_>(
            thread.process_->workers_, thread);
        if (g_floorWorker && !thread.priority_ &&
            thread.virtual_runtime_ < g_floorWorker->virtual_runtime_) {
            g_floorWorker = &thread;
        }
        RefreshReadyThread(thread);
        QueueCpuWork(
            cpu,
            thread,
            thread.process_->space_,
            thread.frame_,
            thread.fpsimd_,
            {thread.process_->id_, thread.id_, thread.process_->compat_abi_, &thread.process_->limits_});
        cpu = FindIdleCpu();
    }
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
 * @brief Starts a one-shot ten-millisecond slice if there is another runnable thread.
 */
void ArmTimer() noexcept {
    if (g_timerArmed) {
        return;
    }
    const Thread& current = g_threads[g_current];
    const Thread* peer    = FirstReadyThread();
    if (peer == &current) {
        peer = NextReadyThread(current);
    }
    if (!g_signalSelectionPending && (peer == nullptr || peer->priority_ < current.priority_)) {
        return;
    }
    uint64_t frequency;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                 :
                 : "r"(frequency / 100), "r"(1ull)
                 : "memory");
    g_timerArmed = true;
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

    // Signal delivery can make a parked thread runnable or end a stopped process.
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
    const uint64_t timer = UpdateEventTimers();
    const uint64_t queueTimer = RefreshKqueues();
    RefreshRingPolls();
    if (queueTimer && (!earliest || queueTimer < earliest)) {
        earliest = queueTimer;
    }
    if (timer && (!earliest || timer < earliest)) {
        earliest = timer;
    }
    if (earliest != 0 || g_armedThreadDeadline != 0) {
        // An earlier network event may have acknowledged and disarmed the shared timer.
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
        Thread* slot = index == existing ? g_threads.Grow() : &g_threads[index];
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
        thread                      = {};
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
        thread.process_->space_.Unmap(thread.managed_stack_, kStackPages);
    }
    SetThreadState(thread, state);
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
Process* FindProcess(unsigned id) noexcept {
    for (Process& process : g_tasks) {
        if (id != 0 && process.id_ == id) {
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
        QueueSchedulerSignal(parent->pending_signals_, {kSigChild, code, child.id_, detail, 0});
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
    ResumeVforkParent(process);
    ReleaseGraphicalSession(process.id_);
    process.status_ = status;
    process.exited_ = true;
    ReleasePtySession(process.id_);
    ForgetRingOwner(process);
    CloseDescriptors(process);
    // Switch roots before releasing frames belonging to the outgoing translation table.
    ActivateKernelMemory();
    process.space_.Reset();

    while (process.threads_ != nullptr) {
        Thread& thread = *process.threads_;
        DiscardFpsimd(thread.fpsimd_);
        SetThreadState(thread, ThreadState::FREE);
    }
    while (process.first_child_ != nullptr) {
        Process& child = *process.first_child_;
        UnlinkChild(child);
        if (child.exited_) {
            child.id_ = 0;
        }
    }
    const unsigned terminating = status & 0x7f;
    const bool     autoReap    = NotifyChild(
        process, terminating == 0 ? 1 : 2, terminating == 0 ? status >> 8 : terminating);
    if (process.id_ == g_initialPid) {
        g_initialStatus = status;
    }
    if (process.parent_ == nullptr || autoReap) {
        UnlinkChild(process);
        process.id_ = 0;
    }
}

/**
 * @brief Copies a user string with a specified byte bound.
 * @param space Address space containing the string.
 * @param address User pointer.
 * @param buffer Kernel destination with room for limit bytes.
 * @param limit Maximum number of bytes to read.
 * @param tooLong Error returned when a terminator is absent.
 * @return Zero or a negative ABI error.
 */
int ReadString(
    const AddressSpace& space,
    uintptr_t           address,
    char*               buffer,
    size_t              limit,
    int                 tooLong) noexcept {
    for (size_t index = 0; index < limit; ++index) {
        if (!space.Read(buffer + index, address + index, 1)) {
            return -kFault;
        }
        if (buffer[index] == '\0') {
            return 0;
        }
    }
    return -tooLong;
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
        const int result = ReadString(space, string, strings[count], kStartupBytes, kArgsTooBig);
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
    ElfImage  image{};
    const int loaded =
        LoadElf(space, executable.bytes_, executable.Size(), executable.compat_abi_, image);
    if (loaded != 0) {
        return loaded;
    }
    if (!InstallSignalTrampoline(space, executable.compat_abi_)) {
        space.Reset();
        return -kNoMemory;
    }
    const uintptr_t base = StackBase(slot);
    if (!space.Map(base, kStackPages, MemoryAccess::READ_WRITE)) {
        space.Reset();
        return -kNoMemory;
    }
    uintptr_t sp = base + kStackPages * kUserPage;
    if (executable.compat_abi_) {
        const int ready = BuildCompatStack(space, frame, sp, image, startup);
        if (ready != 0) {
            space.Reset();
        }
        return ready;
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
    if (action.target_ < 0 || static_cast<unsigned>(action.target_) >= process.limits_.descriptors_.rlim_cur) {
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
    Thread* reserved = AllocateThreadSlot();
    Process* process = AllocateProcessSlot();
    if (reserved == nullptr || process == nullptr) {
        return -kAgain;
    }
    const auto slot = static_cast<unsigned>(reserved - g_threads.begin());
    Thread& thread = *reserved;
    Process& child = *process;
    thread = {};
    child.limits_ = parent ? parent->limits_ : kInitialLimits;
    child.space_.SetLimit(child.limits_.address_space_.rlim_cur);
    const int prepared = PrepareProgram(child.space_, thread.frame_, slot, executable, startup);
    if (prepared != 0) {
        return prepared;
    }

    const unsigned flags      = attributes == nullptr ? 0 : attributes->flags_;
    const bool     newSession = parent == nullptr || (flags & MINIOS_SPAWN_SET_SESSION) != 0;
    // File actions can use /dev/tty or open a controlling terminal for a new session.
    // The scheduler cannot see the child until its saved thread is made runnable.
    child.id_                = g_nextTaskId;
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
                if (newSession) {
                    ReleasePtySession(child.session_);
                }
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
    // Real and effective user/group IDs are equal in the single-user model.
    ++g_nextTaskId;
    child.executed_       = true;
    child.exited_         = false;
    child.status_         = 0;
    child.compat_abi_     = executable.compat_abi_;
    child.heap_break_     = 0;
    child.vfork_parent_   = nullptr;
    thread.process_       = &child;
    thread.signal_mask_   = (flags & MINIOS_SPAWN_SET_MASK) != 0
                                ? attributes->mask_ & ~kUnblockableSignals
                                : signalMask;
    thread.managed_stack_ = StackBase(slot);
    thread.id_            = child.id_;
    thread.result_        = 0;
    thread.priority_      = priority;
    LinkChild(child, parent);
    SetThreadState(thread, ThreadState::RUNNABLE);
    return child.id_;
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
    int  status = ReadString(process.space_, path, name, sizeof(name), kNameTooLong);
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
 * @return Zero or a negative ABI error.
 */
int64_t SpawnFromUser(Thread& thread, const uint64_t* args, Syscall call) noexcept {
    Process&        process = *thread.process_;
    const uintptr_t output  = args[0];
    if (!process.space_.PrepareWrite(output, sizeof(int))) {
        return -kFault;
    }
    MiniOSSpawnAttributes attributes{};
    const bool            hasAttributes = call != Syscall::SPAWN;
    unsigned              priority      = thread.priority_;
    if (hasAttributes) {
        const bool   extended = call == Syscall::SPAWN_WITH_SCHEDULING;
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
        return status;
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

    UserContext frame{};
    const auto  slot     = static_cast<unsigned>(&thread - g_threads.begin());
    g_exec_stage.SetLimit(process.limits_.address_space_.rlim_cur);
    const int   prepared = PrepareProgram(g_exec_stage, frame, slot, executable, startup);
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
    ForgetRingOwner(process);
    CloseDescriptors(process, true);
    ResumeVforkParent(process);
    ActivateKernelMemory();
    process.space_.ReplaceWith(g_exec_stage);
    DiscardFpsimd(thread.fpsimd_);
    thread.fpsimd_        = {};
    thread.frame_         = frame;
    process.compat_abi_   = executable.compat_abi_;
    process.executed_     = true;
    process.heap_break_   = 0;
    thread.id_            = process.id_;
    thread.clear_tid_     = 0;
    thread.managed_stack_ = StackBase(slot);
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
bool MatchesProcess(const Process& candidate, int selector, unsigned group) noexcept {
    if (selector > 0) {
        return candidate.id_ == static_cast<unsigned>(selector);
    }
    if (selector == -1) {
        return true;
    }
    return candidate.group_ ==
           (selector == 0 ? group : static_cast<unsigned>(-static_cast<int64_t>(selector)));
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
    Process* target = pid == 0 ? &caller : FindProcess(static_cast<unsigned>(pid));
    if (target == nullptr || target->exited_ ||
        (target != &caller && target->parent_ != &caller)) {
        return -kNoThread;
    }
    if (target != &caller && target->executed_) {
        return -kAccess;
    }
    if (target->session_ != caller.session_ || target->id_ == target->session_) {
        return -kPermission;
    }
    const unsigned desired = group == 0 ? target->id_ : static_cast<unsigned>(group);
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
    const Process* target = pid == 0 ? &caller : FindProcess(static_cast<unsigned>(pid));
    if (pid < 0 || target == nullptr) {
        return -kNoThread;
    }
    return session ? target->session_ : target->group_;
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
    return caller.session_;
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
    Process& process, int pid, uintptr_t status, unsigned options, WaitQueue*& waitQueue) noexcept {
    constexpr unsigned waitStopped   = 2;
    constexpr unsigned waitContinued = 8;
    if ((options & ~(kWaitNoHang | waitStopped | waitContinued)) != 0) {
        return -kInvalid;
    }
    WaitQueue* eligible = nullptr;
    for (Process* entry = process.first_child_; entry != nullptr; entry = entry->next_sibling_) {
        Process& child = *entry;
        if (!MatchesProcess(child, pid, process.group_)) {
            continue;
        }
        if (child.exited_) {
            if (status != 0 &&
                !process.space_.Write(status, &child.status_, sizeof(child.status_))) {
                return -kFault;
            }
            const unsigned result = child.id_;
            UnlinkChild(child);
            child.id_             = 0;
            return result;
        }
        const bool continued = child.wait_event_ == 0xffff;
        if (child.wait_event_ != 0 && (options & (continued ? waitContinued : waitStopped)) != 0) {
            if (status != 0 &&
                !process.space_.Write(status, &child.wait_event_, sizeof(child.wait_event_))) {
                return -kFault;
            }
            child.wait_event_ = 0;
            return child.id_;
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
 * @brief Maps anonymous pages or a private copy of a readable regular file.
 * @param process Descriptor owner and recipient of the mapping.
 * @param args Address, length, protection, flags, descriptor and byte offset.
 * @return Allocated address or a negated ABI error.
 */
int64_t MapMemory(Process& process, const uint64_t* args) noexcept {
    if (!(args[3] & kMapAnonymous) && GetDescriptor(process, args[4]) == DescriptorKind::RING) {
        return MapRing(process, args);
    }
    const bool shared = args[3] == (kMapShared | kMapAnonymous);
    const bool deferred = args[3] == (kMapPrivate | kMapAnonymous | kMapNoReserve);
    const bool anonymous = shared || deferred || args[3] == (kMapPrivate | kMapAnonymous);
    if (args[1] == 0 || args[1] > kExtendedMapEnd - kExtendedMapStart || args[0] != 0 ||
        (args[2] != kProtRead && args[2] != (kProtRead | kProtWrite)) ||
        (!anonymous && args[3] != kMapPrivate && args[3] != kMapShared) ||
        (anonymous && (args[4] != UINT64_MAX || args[5] != 0)) ||
        (!anonymous && (args[5] > INT64_MAX || args[5] % kUserPage != 0))) {
        return -kInvalid;
    }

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
            const auto access = args[2] & kProtWrite ? MemoryAccess::READ_WRITE : MemoryAccess::READ_ONLY;
            return MapSharedFile(process, args[4], args[5], pages, access);
        }
        const size_t offset    = args[5];
        const size_t available = offset < fileSize ? fileSize - offset : 0;
        const size_t capacity  = pages * kUserPage;
        initialized            = available < capacity ? available : capacity;
        if (initialized != 0) {
            source += offset;
        }
        // The final partial file page is zero-filled. Whole pages beyond it fault with SIGBUS.
        pastEnd = pages - (initialized + kUserPage - 1) / kUserPage;
    }

    AddressSpace&      space = process.space_;
    const uintptr_t    start = space.FindFree(pages);
    const MemoryAccess access =
        (args[2] & kProtWrite) ? MemoryAccess::READ_WRITE : MemoryAccess::READ_ONLY;
    using Mapping = AddressSpace::Mapping;
    const auto mode = shared ? Mapping::SHARED : deferred ? Mapping::DEFERRED : Mapping::PRIVATE;
    if (start == 0 || !space.Map(start, pages, access, pastEnd, mode)) {
        return -kNoMemory;
    }
    if (initialized != 0 && !space.Write(start, source, initialized, true)) {
        space.Unmap(start, pages);
        return -kFault;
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
        return TransferEventFd(process, *process.descriptors_[args[0]].Get(), args[1], args[2], reading);
    case DescriptorKind::EPOLL: return -kInvalid;
    case DescriptorKind::CONSOLE_IN:
        return reading ? ReadTerminal(
                             thread,
                             args[1],
                             args[2],
                             (process.descriptors_[args[0]].Get()->status_ & kOpenNonblock) != 0)
                       : -kBadDescriptor;
    case DescriptorKind::CONSOLE_OUT:
        return reading ? -kBadDescriptor : WriteTerminal(thread, args[1], args[2]);
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:  return TransferPty(thread, args, reading);
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE: {
        auto&          endpoint = *process.descriptors_[args[0]].Get();
        const IoVector vector{args[1], args[2]};
        return reading == (endpoint.kind_ == DescriptorKind::PIPE_READ)
                   ? TransferPipe(process, endpoint, &vector, 1, args[2])
                   : -kBadDescriptor;
    }
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:     return DispatchSocket(process, call, args);
    case DescriptorKind::FILE:       return DispatchFile(process, call, args);
    default:                         return -kBadDescriptor;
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
    constexpr unsigned limit = 16;
    if (args[2] > limit || (!args[2] && !process.compat_abi_)) {
        return -kInvalid;
    }
    const unsigned entries = static_cast<unsigned>(args[2]);
    IoVector       vectors[limit];
    if (!process.space_.Read(vectors, args[1], entries * sizeof(IoVector))) {
        return -kFault;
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

    if (description.kind_ == DescriptorKind::PIPE_READ ||
        description.kind_ == DescriptorKind::PIPE_WRITE) {
        return reading == (description.kind_ == DescriptorKind::PIPE_READ)
                   ? TransferPipe(process, description, vectors, entries, length)
                   : -kBadDescriptor;
    }
    if (reading && (description.kind_ == DescriptorKind::EVENT ||
                    description.kind_ == DescriptorKind::TIMER)) {
        return TransferEventFd(process, description, 0, length, true, vectors, entries);
    }
    if (reading && description.kind_ == DescriptorKind::SOCKET) {
        return ReadDatagram(process, description, vectors, entries, length);
    }
    if (reading && description.kind_ == DescriptorKind::CONSOLE_IN) {
        return ReadTerminal(
            thread, 0, length, (description.status_ & kOpenNonblock) != 0, vectors, entries);
    }
    if (reading && description.kind_ == DescriptorKind::PTY_SLAVE) {
        const uint64_t request[] = {args[0], 0, length};
        return TransferPty(thread, request, true, vectors, entries);
    }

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
    case kFcntlGetPipeSize:
    case kFcntlSetPipeSize:
        return ControlPipeSize(*slot->Get(), args[1] == kFcntlSetPipeSize, args[2]);
    case kFcntlGetFd: return slot->Flags();
    case kFcntlSetFd:
        if ((args[2] & ~static_cast<uint64_t>(kCloseOnExec)) != 0) {
            return -kInvalid;
        }
        slot->SetFlags(args[2]);
        return 0;
    case kFcntlGetFl: return slot->Get()->status_;
    case kFcntlSetFl: {
        OpenDescription& description = *slot->Get();
        description.status_          = (description.status_ & ~kMutableStatus) |
                              (static_cast<unsigned>(args[2]) & kMutableStatus);
        if (auto* counter = CounterWaitQueue(description)) {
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
    case kFcntlDuplicateCloexec:
        return args[2] >= process.limits_.descriptors_.rlim_cur
                   ? -kInvalid
                   : ClaimDescriptor(
                         process,
                         *slot->Get(),
                         args[1] == kFcntlDuplicateCloexec ? kCloseOnExec : 0,
                         args[2]);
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
int ForkProcess(Thread& parent, Thread& slot, uintptr_t stack = 0) noexcept {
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
    Process* process = AllocateProcessSlot();
    if (process == nullptr) {
        return -kAgain;
    }
    Process& child = *process;
    child.limits_ = source.limits_;
    child.space_.SetLimit(child.limits_.address_space_.rlim_cur);
    // Descriptor inheritance may allocate frames. Complete it before vfork moves the parent MMU.
    if (!InitializeDescriptors(child, &source)) {
        return -kNoMemory;
    }
    if (stack == 0) {
        if (!child.space_.ShareFrom(source.space_)) {
            CloseDescriptors(child);
            return -kNoMemory;
        }
    } else {
        // The only parent thread will be parked. Moving the same pages retains memory sharing.
        ActivateKernelMemory();
        child.space_.Initialize(source.space_.UserBase());
        ForgetRingOwner(source);
        child.space_.ReplaceWith(source.space_);
    }

    InitializeSignals(child, &source, false);
    child.id_                = g_nextTaskId++;
    child.group_             = source.group_;
    child.session_           = source.session_;
    child.executed_          = false;
    child.working_directory_ = source.working_directory_;
    child.status_            = 0;
    child.exited_            = false;
    child.compat_abi_        = source.compat_abi_;
    child.heap_break_        = source.heap_break_;
    child.vfork_parent_      = stack != 0 ? &source : nullptr;

    slot                      = {};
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
        parent.frame_.registers_[0] = child.id_;
        SetThreadState(parent, ThreadState::VFORK);
    }
    CaptureFpsimd(slot.fpsimd_);
    LinkChild(child, &source);
    SetThreadState(slot, ThreadState::RUNNABLE);
    return static_cast<int>(child.id_);
}

/**
 * @brief Decodes Linux pselect6's sixth argument containing a signal pointer and mask width.
 * @param thread Calling Linux ABI thread.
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
    uint64_t      value  = 0) noexcept {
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
            caller == nullptr ? 128 : (queued ? kSiQueue : (recipient == nullptr ? 0 : -6));
        const unsigned sender = caller == nullptr ? 0 : caller->process_->id_;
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
            if (recipient.state_ != ThreadState::FREE && recipient.state_ != ThreadState::ZOMBIE &&
                recipient.id_ == static_cast<unsigned>(tid) &&
                recipient.process_->id_ == static_cast<unsigned>(pid)) {
                return SendToProcess(&caller, *recipient.process_, &recipient, number);
            }
        }
        return -kNoThread;
    }

    bool matched   = false;
    bool delivered = false;
    for (Process& process : g_tasks) {
        if (process.id_ == 0 || !MatchesProcess(process, pid, caller.process_->group_) ||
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
 * @param args PID, signal number and native value or Linux siginfo_t pointer.
 * @param compat True for Linux rt_sigqueueinfo.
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
        if (target.id_ == static_cast<unsigned>(pid)) {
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
    case CompatCall::PSELECT6: result = SelectCompatDescriptors(thread, args); return false;
    case CompatCall::PPOLL:    result = PollSignalDescriptors(thread, args); return false;
    case CompatCall::EXIT:     {
        DiscardFpsimd(thread.fpsimd_);
        SetThreadState(thread, ThreadState::FREE);
        if (thread.process_->threads_ == nullptr) {
            ExitProcess(*thread.process_, (args[0] & 0xff) << 8);
        } else if (!ClearChildThreadId(thread)) {
            // An uncleared TID would leave the remaining musl threads unable to join this one.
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
                result = SendSignal(thread, recipient.process_->id_, recipient.id_, args[1]);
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
 * @param call Scheduling operation common to the native and Linux ABIs.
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
            (policyOutput != 0 &&
             !process.space_.PrepareWrite(policyOutput, sizeof(policy)))) {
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
        if (target->priority_ != static_cast<unsigned>(priority)) {
            if (target->leased_cpu_) {
                g_floorWorker = nullptr;
            }
            SetThreadPriority(*target, static_cast<unsigned>(priority));
            ReorderFutexWait(*target);
        }
        g_signalSelectionPending |= PendingSignals(*target) != 0;
        return 0;
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Enrolls the caller in the queue for its blocked descriptor operation.
 * @param thread Caller with a saved restart context.
 * @param native True when the call uses a native syscall selector.
 * @param call Translated syscall selector, valid for native dispatch.
 * @param number Original syscall number, used for Linux ABI passes without translation.
 * @param fd First syscall argument, a descriptor number for direct transfers.
 */
void ParkDescriptorCall(
    Thread&  thread,
    bool     native,
    Syscall  call,
    uint64_t number,
    uint64_t fd) noexcept {
    if (native && call == Syscall::DISPLAY_INPUT) {
        ParkIo(thread, DisplayIoWaitQueue());
        return;
    }
    if (native && call == Syscall::KEVENT) {
        ParkIo(thread, KqueueWaitQueue(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
    if (native && (call == Syscall::EPOLL_PWAIT || call == Syscall::EPOLL_PWAIT2)) {
        ParkIo(thread, EpollWaitQueue(*thread.process_->descriptors_[fd].Get()), fd);
        return;
    }
    const bool transfer = native && (call == Syscall::READ || call == Syscall::WRITE ||
                                     call == Syscall::READV || call == Syscall::WRITEV);
    if (transfer) {
        if (Descriptor* slot = ResolveDescriptor(*thread.process_, fd); slot != nullptr) {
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
                  call == Syscall::SPLICE || call == Syscall::TEE || call == Syscall::IO_URING_ENTER)
               : (compat == CompatCall::PPOLL || compat == CompatCall::PSELECT6);
    ParkIo(thread, multiplexed ? MultiplexedIoWaitQueue() : DeviceIoWaitQueue());
}

/**
 * @brief Performs the current system call and updates the scheduler state when needed.
 * @param thread User caller with saved registers.
 * @return True if the caller requested a switch or can no longer run.
 */
bool Dispatch(Thread& thread) noexcept {
    const bool retry = thread.parked_call_ == ThreadState::IO;
    thread.parked_call_          = ThreadState::FREE;
    uint64_t*      registers     = thread.frame_.registers_;
    const uint64_t number        = registers[8];
    Process&       process       = *thread.process_;
    int64_t        result        = 0;
    ThreadState    blocked       = ThreadState::FREE;
    WaitQueue*     waitQueue     = nullptr;
    Syscall        call          = static_cast<Syscall>(number);
    uint64_t       normalized[6] = {
        registers[0], registers[1], registers[2], registers[3], registers[4], registers[5]};
    const uint64_t* args = process.compat_abi_ ? normalized : registers;
    const bool      native =
        !process.compat_abi_ || TranslateCompatSyscall(process, number, normalized, call);
    if (!native) {
        if (DispatchCompatThread(thread, number, args, result)) {
            return true;
        }
    } else {
        switch (call) {
        case Syscall::WRITE:
        case Syscall::READ:      result = DispatchIo(thread, call, args); break;
        case Syscall::READV:
        case Syscall::WRITEV:     result = DispatchVectorIo(thread, call, args); break;
        case Syscall::TERMINAL:  result = ControlTerminal(thread, args); break;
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
        case Syscall::RENAMEAT:
        case Syscall::TRUNCATE:
        case Syscall::FTRUNCATE:
        case Syscall::PREAD:
        case Syscall::PWRITE:
        case Syscall::FSYNC:     result = DispatchFile(process, call, args); break;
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
        case Syscall::SCHED_RR_GET_INTERVAL: result = DispatchScheduling(thread, call, args); break;
        case Syscall::EXIT_PROCESS: ExitProcess(process, (args[0] & 0xff) << 8); return true;
        case Syscall::SPAWN:
        case Syscall::SPAWN_WITH_ATTRIBUTES:
        case Syscall::SPAWN_WITH_SCHEDULING:
            result = SpawnFromUser(thread, args, call);
            break;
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
        case Syscall::DETACH_THREAD: result = DetachThread(process, args[0]); break;
        case Syscall::JOIN_THREAD:
            result  = JoinThread(thread, args[0], args[1], waitQueue);
            blocked = ThreadState::JOIN;
            break;
        case Syscall::EXIT_THREAD: ExitThread(thread, args[0]); return true;
        case Syscall::FUTEX:
            result = WaitOnFutex(thread, args);
            if (result == kParkOnFutex) {
                thread.parked_call_ = ThreadState::FUTEX;
                g_signalSelectionPending |= PendingSignals(thread) != 0;
                return true;
            }
            break;
        case Syscall::MPROTECT: {
            if (args[0] % kUserPage || (args[1] && !process.space_.ContainsMapping(args[0], args[1])) ||
                args[2] > 5) {
                result = -kInvalid;
                break;
            }
            const auto access = !args[2] ? MemoryAccess::NONE :
                                args[2] & 4 ? MemoryAccess::EXECUTE :
                                args[2] & kProtWrite ? MemoryAccess::READ_WRITE : MemoryAccess::READ_ONLY;
            result = !args[1] || process.space_.Protect(args[0], (args[1] + kUserPage - 1) / kUserPage, access) ? 0 : -kNoMemory;
            break;
        }
        case Syscall::MSYNC:
            if (args[0] % kUserPage || (args[2] & ~7ull) || (args[2] & 5) == 5) {
                result = -kInvalid;
            } else if (args[1] && (!process.space_.ContainsMapping(args[0], args[1]) ||
                       !process.space_.Allows(args[0], args[1], MemoryAccess::READ_ONLY))) {
                result = -kNoMemory;
            } else {
                result = (args[2] & 4) && args[1] ? SyncFileSystem() : 0;
            }
            break;
        case Syscall::MMAP:        result = MapMemory(process, args); break;
        case Syscall::MUNMAP:      result = UnmapMemory(process.space_, args[0], args[1]); break;
        case Syscall::SOCKET:
        case Syscall::BIND:
        case Syscall::SENDTO:
        case Syscall::RECVFROM:
        case Syscall::CONNECT:
        case Syscall::LISTEN:
        case Syscall::ACCEPT:
        case Syscall::SEND:
        case Syscall::RECV:
        case Syscall::SETSOCKOPT:
        case Syscall::GETSOCKOPT:
        case Syscall::GETSOCKNAME:
        case Syscall::GETPEERNAME:
        case Syscall::SHUTDOWN:    result = DispatchSocket(process, call, args); break;
        case Syscall::EVENTFD:
        case Syscall::TIMERFD_CREATE:
        case Syscall::TIMERFD_SETTIME:
        case Syscall::TIMERFD_GETTIME: result = ControlEventFd(process, call, args); break;
        case Syscall::EPOLL_CREATE:
        case Syscall::EPOLL_CTL:
        case Syscall::EPOLL_PWAIT:
        case Syscall::EPOLL_PWAIT2: result = DispatchEpoll(thread, call, args); break;
        case Syscall::POLL:
            result = PollDescriptors(thread, args[0], args[1], static_cast<int>(args[2]));
            break;
        case Syscall::PPOLL: result = PollSignalDescriptors(thread, args); break;
        case Syscall::PSELECT:
            result = SelectDescriptors(thread, args, args[5], sizeof(uint64_t));
            break;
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
        case Syscall::KQUEUE: result = CreateKqueue(process); break;
        case Syscall::KEVENT: result = WaitKqueue(thread, args, retry); break;
        case Syscall::IO_URING_SETUP: result = CreateRing(process, args[0], args[1]); break;
        case Syscall::IO_URING_ENTER: result = EnterRing(thread, args, retry); break;
        case Syscall::SPLICE:
        case Syscall::TEE: result = SplicePipes(process, args, call == Syscall::TEE); break;
        case Syscall::PIPE2: result = OpenPipe(process, args[0], args[1]); break;
        case Syscall::DUP:
            if (Descriptor* slot = ResolveDescriptor(process, args[0]); slot != nullptr) {
                result = ClaimDescriptor(process, *slot->Get());
            } else {
                result = -kBadDescriptor;
            }
            break;
        case Syscall::DUP2:            result = CopyDescriptor(process, args[0], args[1]); break;
        case Syscall::FCNTL:           result = ControlDescriptor(process, args); break;
        case Syscall::DISPLAY_ACQUIRE:
        case Syscall::DISPLAY_PRESENT:
        case Syscall::DISPLAY_INPUT:   result = DispatchGraphics(process, call, args); break;
        case Syscall::PRLIMIT: result = ChangeResourceLimit(process, args); break;
        case Syscall::CLOSE_RANGE: result = CloseRange(process, args[0], args[1], args[2]); break;
        case Syscall::CLOSE:           result = CloseDescriptor(process, args[0]); break;
        default:                       result = -kNotImplemented; break;
        }
    }
    if (process.file_limit_signal_) {
        process.file_limit_signal_ = false;
        static_cast<void>(SendSignal(thread, process.id_, thread.id_, kSigFileSize));
    }
    if (result == -kBrokenPipe &&
        ((call != Syscall::SEND && call != Syscall::SENDTO) || (registers[3] & 0x4000) == 0)) {
        static_cast<void>(SendSignal(thread, process.id_, thread.id_, kSigPipe));
    }
    if (result == kWaitForSignal) {
        result  = kBlocked;
        blocked = ThreadState::SIGNAL_WAIT;
    } else if (result == kWaitForIo) {
        result  = kBlocked;
        blocked = ThreadState::IO;
    }
    if (result == kBlocked) {
        // Restart the SVC with the original arguments once its resource state changes.
        thread.frame_.pc_ -= 4;
        thread.parked_call_ = blocked;
        if (blocked == ThreadState::IO) {
            ParkDescriptorCall(thread, native, call, number, args[0]);
        } else if (waitQueue != nullptr) {
            ParkOnQueue(thread, *waitQueue, blocked);
        } else {
            SetThreadState(thread, blocked);
        }
        g_signalSelectionPending |= PendingSignals(thread) != 0;
        return true;
    }
    RestoreTemporarySignalMask(thread);
    thread.wait_signals_ = 0;
    thread.deadline_     = 0;
    registers[0]         = result;
    return false;
}

/**
 * @brief Keeps sibling CPUs running when scalar I/O cannot change shared mappings.
 * @details Descriptor state stays on the scheduler CPU. A read requiring copy-on-write
 * or a write that could raise SIGPIPE falls back to the full process barrier.
 */
bool CanKeepWorkers(Process& process, const uint64_t* args) noexcept {
    const bool read = args[8] == (process.compat_abi_ ? 63 : static_cast<uint64_t>(Syscall::READ));
    if (!read && args[8] != (process.compat_abi_ ? 64 : static_cast<uint64_t>(Syscall::WRITE))) {
        return false;
    }
    const auto kind = GetDescriptor(process, args[0]);
    if (read) {
        return (kind == DescriptorKind::PIPE_READ || kind == DescriptorKind::EVENT ||
                kind == DescriptorKind::TIMER) && process.space_.CanWriteDirect(args[1], args[2]);
    }
    return kind == DescriptorKind::EVENT ||
           (kind == DescriptorKind::PIPE_WRITE &&
            !(PipeEvents(*process.descriptors_[args[0]].Get()) & kPollError));
}

/**
 * @brief Handles an EL0 synchronous exception after installing its context on the boot CPU.
 * @param thread Caller or faulting user thread.
 * @param syndrome ESR_EL1 from the CPU on which the exception happened.
 * @param fault FAR_EL1 from the same exception.
 * @return True when the caller must return through the scheduler.
 */
bool HandleUserSynchronous(Thread& thread, uint64_t syndrome, uintptr_t fault) noexcept {
    const uint64_t exceptionClass = syndrome >> 26;
    Process&       process        = *thread.process_;
    if (exceptionClass == 0x15 &&
        TryUserQuery(
            {process.id_, thread.id_, process.compat_abi_, &process.limits_}, process.space_, thread.frame_)) {
        RestoreTemporarySignalMask(thread);
        thread.parked_call_  = ThreadState::FREE;
        thread.wait_signals_ = 0;
        thread.deadline_     = 0;
        return false;
    }

    AccountBootRuntime();
    if (process.workers_ &&
        (exceptionClass != 0x15 || !CanKeepWorkers(process, thread.frame_.registers_))) {
        QuiesceProcess(process);
    }
    if (exceptionClass == 0x15) {
        return Dispatch(thread);
    }

    // A user store to a copy-on-write leaf raises a data permission fault with a valid FAR.
    constexpr uint64_t kindMask             = 0x3c | (1u << 6) | (1u << 8) | (1u << 10);
    constexpr uint64_t writePermissionFault = 0x0c | (1u << 6);
    if (exceptionClass == 0x24 && (syndrome & kindMask) == writePermissionFault &&
        process.space_.ResolveCopyOnWrite(fault)) {
        return false;
    }

    uintptr_t address = thread.frame_.pc_;
    unsigned  signal  = kSigSegv;
    int       cause   = 1;
    if ((exceptionClass == 0x20 || exceptionClass == 0x24) && (syndrome & (1u << 10)) == 0) {
        address = fault;
        if (thread.process_->space_.IsPastFileEnd(address)) {
            signal = 7;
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
 * @return Context with its user mappings installed, or null for the invoking shell.
 */
const UserContext* Schedule() noexcept {
    if (g_timerArmed) {
        StopTimer();
    }
    AccountBootRuntime();
    RotateReadyThread(g_threads[g_current]);
    for (;;) {
        CollectWorkers();
        UpdateFairClock();
        if (PollNetwork()) {
            WakeIo();
        }
        RefreshDeadlines();
        if (Thread* next = FindRunnable(); next != nullptr) {
            g_current      = static_cast<unsigned>(next - g_threads.begin());
            Thread& thread = *next;
            thread.process_->space_.Activate();
            SwitchFpsimd(thread.fpsimd_);
            if (thread.remote_trap_) {
                thread.remote_trap_ = false;
                if (HandleUserSynchronous(thread, thread.remote_syndrome_, thread.remote_fault_)) {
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
            StartWorkerSlices();
            ArmTimer();
            ResumeBootRuntime(thread);
            return &thread.frame_;
        }
        ActivateKernelMemory();

        if (!HasWaitingThread()) {
            return nullptr;
        }
        MiniOSWaitForInterrupt();
    }
}

}  // namespace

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
    // Reserve independent metadata budgets while leaving most of RAM for user frames.
    const size_t       bytes        = AvailableBootRam();
    const auto         processCount = static_cast<unsigned>(bytes / 8 / sizeof(Process));
    constexpr unsigned maxStacks =
        (kNativeStackEnd - kNativeStackStart) / ((kStackPages + 1) * kUserPage);
    constexpr size_t threadSlotBytes = sizeof(Thread) + sizeof(Thread*);
    const auto       memoryThreads   = static_cast<unsigned>(bytes / 12 / threadSlotBytes);
    const unsigned   threadCount     = memoryThreads < maxStacks ? memoryThreads : maxStacks;
    void*            taskStorage     = processCount > kSmallProcessCount
                                           ? ReserveBootRam(processCount * sizeof(Process))
                                           : nullptr;
    void*            threadStorage =
        threadCount > kSmallThreadCount ? ReserveBootRam(threadCount * threadSlotBytes) : nullptr;
    g_tasks.Initialize(g_smallTasks, kSmallProcessCount, taskStorage, processCount);
    g_threads.Initialize(g_smallThreads, kSmallThreadCount, threadStorage, threadCount);
    Thread** deadlines = g_smallDeadlines;
    if (threadStorage != nullptr) {
        // Reserve both arrays together so each exposed thread can always park with a timeout.
        auto* tail = static_cast<unsigned char*>(threadStorage) + threadCount * sizeof(Thread);
        deadlines  = new (tail) Thread*[threadCount];
    }
    InitializeDeadlines(deadlines);
    InitializeFutexQueues(threadStorage != nullptr ? threadCount : kSmallThreadCount);
    StopTimer();
    EnableVirtInterrupt(kTimer);
    InitializeClock();
    const uint64_t ticksPerMillisecond = CounterInterval(1) / 1000;
    InitializeFairScheduling(ticksPerMillisecond * 3);
    g_wakePreemptLag = ticksPerMillisecond;
    InitializeVirtDevices();
    InitializeFileSystem();
    InitializeGraphicalSession();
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
        if (device->Dispatch() && device->Owner() == &kVirtioInput) {
            WakeIoWaiters(DisplayIoWaitQueue());
        }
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
    // A blocked join cycle has no way forward in a single foreground session.
    for (Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_) {
            ExitProcess(process, 9);
        }
    }
    g_armedThreadDeadline = 0;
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
        return RecordWorkerTrap(*frame, irq) ? nullptr : frame;
    }

    Thread& thread = g_threads[g_current];
    __builtin_memcpy_inline(&thread.frame_, frame, sizeof(*frame));
    if (irq) {
        AccountBootRuntime();
        const unsigned interrupt = DispatchVirtInterrupt();
        if (PollNetwork()) {
            WakeIo();
            return Schedule();
        }
        const Device* device = VirtInterruptDevice(interrupt);
        if (interrupt == kTimer || interrupt == kDeadlineTimerIrq ||
            interrupt == kWorkerInterrupt || interrupt == kVirtConsoleInterrupt ||
            (device && device->Owner() == &kVirtioInput)) {
            return Schedule();
        }
    } else {
        uint64_t  syndrome;
        uintptr_t fault;
        asm volatile("mrs %0, esr_el1; mrs %1, far_el1" : "=r"(syndrome), "=r"(fault));
        if (HandleUserSynchronous(thread, syndrome, fault)) {
            return Schedule();
        }
    }
    if (PollNetwork()) {
        AccountBootRuntime();
        WakeIo();
    }
    RefreshDeadlines();
    CollectWorkers();
    if (DeliverableSignals(thread) != 0) {
        g_signalSelectionPending = true;
        return Schedule();
    }
    if (const Thread* ready = FirstReadyThread(); ready != nullptr && ready != &thread) {
        if (ready->priority_ > thread.priority_ ||
            (thread.priority_ == 0 && thread.virtual_runtime_ > ready->virtual_runtime_ &&
             thread.virtual_runtime_ - ready->virtual_runtime_ >= g_wakePreemptLag)) {
            return Schedule();
        }
    }
    StartWorkerSlices();
    ArmTimer();
    ResumeBootRuntime(thread);
    return &thread.frame_;
}
