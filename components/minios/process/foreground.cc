/**
 * @file foreground.cc
 * @brief Shared user mappings, foreground lifetime and native syscall checks.
 */

#include "arch/foreground.h"
#if defined(MINIOS_FOREGROUND_SMP)
#include "arch/foreground-smp.h"
#endif
#include "process/foreground-channel.h"
#include "process/foreground/memory.h"
#include "process/foreground-process.h"
#if defined(__arm__)
#include "arch/arm-common/foreground-frame.h"
#elif defined(__mips__)
#include "arch/mips-common/foreground-frame.h"
#else
#include "arch/pc-common/foreground-frame.h"
#endif

#include "abi/file.h"
#include "abi/memory-sync.h"
#include "abi/startup.h"
#include "abi/foreground-spawn.h"
#include "abi/foreground-mapping.h"
#include "abi/spawn-actions.h"
#include "abi/spawn-attributes.h"
#include "abi/futex.h"
#include "abi/scheduler.h"
#include "abi/signal.h"
#include "abi/foreground-wait.h"
#include "abi/time.h"
#include "process/foreground-clock.h"
#include "abi/foreground-start.h"
#include "abi/positioned-io.h"
#include "abi/path-arguments.h"
#include "user/include/sys/stat.h"
#include "fs/media.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "fs/vfs.h"
#include "kernel/frame-allocator.h"
#include "process/descriptor-table.h"
#include "process/io-vector.h"
#include "arch/alarm.h"
#include "fs/rom.h"
#include "kernel/alarm.h"
#include "kernel/console.h"
#include "kernel/ram-fs.h"
#include "kernel/text.h"
#include "user/include/dirent.h"
#include "process/elf-reader.h"

/**
 * @brief Saves the kernel stack and enters the mapped user image.
 * @param entry User instruction pointer.
 * @param stack Top of the user stack.
 * @return Status delivered by exit, the exception path or the watchdog.
 */
extern "C" unsigned MiniOSEnterForeground(uintptr_t entry, uintptr_t stack) noexcept;

/**
 * @brief Restores the saved foreground kernel stack and returns the status.
 * @param status Low eight bits of the user exit status.
 */
extern "C" [[noreturn]] void MiniOSLeaveForeground(unsigned status) noexcept;

/**
 * @brief Executes one foreground I/O operation or records an interrupt wait.
 * @param number Native syscall selector.
 * @param first First argument.
 * @param second Second argument.
 * @param third Third argument.
 * @return Result for immediate completion, ignored for a suspended operation.
 */
extern "C" intptr_t MiniOSForegroundSyscall(
    uintptr_t number,
    uintptr_t first,
    uintptr_t second,
    uintptr_t third) noexcept;

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Writable supervisor aliases are outside the user window.
 */
alignas(kForegroundPageBytes) constinit unsigned char g_frames[kForegroundPageCount]
                                                              [kForegroundPageBytes]{};
constinit ForegroundImage  g_original{};
constinit ForegroundImage* g_image = &g_original;

/*
 * Only the trap owner constructs images. Keep the temporary mapping list
 * off the bounded exception stack and never expose it to a running CPU.
 */
constinit ForegroundImage                     g_staged{};
constinit DescriptorTable                     g_table{};
constinit DescriptorTable*                    g_files   = &g_table;
constinit ForegroundProcess*                  g_private = nullptr;
constinit KernelObjectPool<ForegroundProcess> g_children;
constinit OpenDescription g_input{DescriptorKind::CONSOLE_IN, 0, nullptr, kReadOnly};
constinit OpenDescription g_output{DescriptorKind::CONSOLE_OUT, 0, nullptr, kWriteOnly};

/**
 * @brief Shared cursor and backend reference kept alive by descriptor aliases.
 */
struct Handle : OpenDescription {
    /**
     * @brief Virtual file node retained by the open handle.
     */
    VfsNode node_;

    /**
     * @brief Byte position for the next sequential operation.
     */
    size_t offset_;
};

constinit KernelObjectPool<Handle> g_handles;

/*
 * Bound time in the UART syscall while the watchdog interrupt is masked.
 */
constexpr size_t kMaximumConsoleWrite = 512;

/**
 * @brief Returns the persistent supervisor alias used by the first executable.
 * @param page Index in the user window.
 * @return Static frame address, never returned to the physical allocator.
 */
[[nodiscard]] uintptr_t StaticPage(unsigned page) noexcept {
    return reinterpret_cast<uintptr_t>(g_frames[page]);
}

/**
 * @brief Drops one image slot after removing its translation, including on rollback.
 * @param image Image owning a private frame or one reference to shared storage.
 * @param page Valid window index.
 */
void ReleaseSlot(ForegroundImage& image, unsigned page) noexcept {
    /*
     * Clear the slot before returning either resource to its allocator.
     */
#if MINIOS_MODULE_named_memory
    if (auto* view = image.views_[page]) {
        UnlinkForegroundView(*view);
    }
#endif
    const uintptr_t frame  = image.frames_[page];
    auto*           shared = image.shared_[page];
    image.frames_[page]    = 0;
    image.shared_[page]    = nullptr;
    image.locked_ &= ~(uint32_t{1} << page);
    image.mapped_[page]    = false;
    image.read_only_[page] = false;
    image.hidden_[page]    = false;
    image.writable_[page]  = false;
    if (shared) {
        ReleaseSharedPage(*shared);
        return;
    }
    if (frame && frame != StaticPage(page)) {
        ReleaseKernelFrame(frame);
    }
}

/**
 * @brief Releases owned pages after removing all live mappings.
 * @param image Inactive or failed image, empty on return.
 */
void ReleaseImage(ForegroundImage& image) noexcept {
    for (unsigned i = 0; i < kForegroundPageCount; ++i) {
        if (image.frames_[i] || image.mapped_[i]) {
            ReleaseSlot(image, i);
        }
    }
    image = {};
}

/**
 * @brief Installs changed pages and synchronizes instruction aliases on code changes.
 * @param previous Currently installed mappings.
 * @param next Complete incoming image.
 */
void SwitchImage(const ForegroundImage& previous, const ForegroundImage& next) noexcept {
    bool changed = false;
    for (unsigned i = 0; i < kForegroundPageCount; ++i) {
        if (previous.frames_[i] == next.frames_[i] && previous.writable_[i] == next.writable_[i] &&
            previous.hidden_[i] == next.hidden_[i]) {
            continue;
        }
        const bool code = kForegroundBase + i * kForegroundPageBytes < kForegroundCodeEnd;
        SetForegroundPage(
            i, next.hidden_[i] ? 0 : next.frames_[i], next.writable_[i], code && next.frames_[i]);
        changed |= code;
    }
    if (changed) {
        SynchronizeForegroundCode();
    }
}

/**
 * @brief Publishes a fully populated replacement, leaving no fallible work.
 */
void CommitImage() noexcept {
    SwitchImage(*g_image, g_staged);
    ReleaseImage(*g_image);
    *g_image = g_staged;
    g_staged = {};
}

/**
 * @brief Drops the active program after returning to the boot monitor.
 */
void ResetUserMemory() noexcept {
    ReleaseImage(g_staged);
    SwitchImage(*g_image, g_staged);
    ReleaseImage(*g_image);
}

/**
 * @brief Clears and maps a worker stack page in the initial address window.
 * @param page Free page index.
 */
void MapStackPage(unsigned page) noexcept {
    __builtin_memset(g_frames[page], 0, kForegroundPageBytes);
    g_image->frames_[page]   = StaticPage(page);
    g_image->writable_[page] = true;
    SetForegroundPage(page, StaticPage(page), true, false);
}

/**
 * @brief Reserves an unpublished page. The caller must initialize every byte.
 * @param page Destination index.
 * @param writable Whether user stores are allowed.
 * @param initial Whether the static launch frames are available.
 * @return Zero or a negative loader error.
 */
[[nodiscard]] int StagePage(unsigned page, bool writable, bool initial) noexcept {
    if (g_staged.frames_[page]) {
        return -kExecFormat;
    }
    const uintptr_t storage = initial ? StaticPage(page) : ClaimKernelFrame();
    if (!storage) {
        return -kNoMemory;
    }
    g_staged.frames_[page]   = storage;
    g_staged.writable_[page] = writable;
    return 0;
}

/**
 * @brief Loads one checked, nonoverlapping ELF segment into the user window.
 * @param segment Record produced by the shared ELF decoder.
 * @param bytes Borrowed executable bytes.
 * @param initial True when no previous program occupies the static window.
 * @return Zero or a negative loader error.
 */
[[nodiscard]] int
LoadSegment(const ElfSegment& segment, const unsigned char* bytes, bool initial) noexcept {
    const bool      executable = segment.flags_ == 5;
    const uintptr_t start      = executable ? kForegroundBase : kForegroundCodeEnd;
    const uintptr_t end =
        executable ? kForegroundCodeEnd
                   : kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    if (segment.flags_ < 4 || segment.flags_ > 6 || segment.address_ < start ||
        segment.address_ >= end || segment.memory_ > end - segment.address_ ||
        segment.address_ % kForegroundPageBytes != segment.offset_ % kForegroundPageBytes) {
        return -kExecFormat;
    }

    const uintptr_t offset = segment.address_ - kForegroundBase;
    const unsigned  first  = offset / kForegroundPageBytes;
    const unsigned  last   = (offset + segment.memory_ - 1) / kForegroundPageBytes;
    /*
     * Write the file-backed range once and clear only the prefix and tail.
     * This also clears every byte of pages containing only zero-initialized data.
     */
    size_t copied = 0;
    for (unsigned page = first; page <= last; ++page) {
        if (const int error = StagePage(page, segment.flags_ == 6, initial)) {
            return error;
        }
        auto*        output    = reinterpret_cast<unsigned char*>(g_staged.frames_[page]);
        const size_t prefix    = page == first ? offset % kForegroundPageBytes : 0;
        const size_t available = kForegroundPageBytes - prefix;
        const size_t remaining = segment.bytes_ - copied;
        const size_t count     = available < remaining ? available : remaining;
        if (prefix) {
            __builtin_memset(output, 0, prefix);
        }
        if (count) {
            __builtin_memcpy(output + prefix, bytes + segment.offset_ + copied, count);
            copied += count;
        }
        if (count < available) {
            __builtin_memset(output + prefix + count, 0, available - count);
        }
    }
    return 0;
}

/**
 * @brief Validates and maps the executable and its guard-separated user stack.
 * @param file Executable entry from the immutable system directory.
 * @param initial True only for monitor launch.
 * @param entry Receives the validated instruction pointer.
 * @return Zero or a negative loader error. The caller releases partial pages.
 */
[[nodiscard]] int LoadProgram(const RomFile& file, bool initial, uintptr_t& entry) noexcept {
    constexpr bool wide = sizeof(uintptr_t) == 8;
    ElfReader      elf{};
    if (!elf.Open(
            file.bytes_,
            file.Size(),
            MINIOS_USER_MACHINE,
            wide,
            __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) ||
        elf.count_ > 8) {
        return -kExecFormat;
    }
    uintptr_t codeEntry = elf.entry_;
#if defined(__arm__)
    codeEntry &= ~uintptr_t{1};
#endif
    bool foundEntry = false;
    for (size_t index = 0; index < elf.count_; ++index) {
        ElfSegment segment{};
        if (!elf.Read(index, segment) || segment.type_ == 2 || segment.type_ == 3) {
            return -kExecFormat;
        }
        if (segment.type_ != 1 || segment.memory_ == 0) {
            continue;
        }
        if (const int error = LoadSegment(segment, file.bytes_, initial)) {
            return error;
        }
        foundEntry |= segment.flags_ == 5 && codeEntry >= segment.address_ &&
                      codeEntry - segment.address_ < segment.memory_;
    }
    if (!foundEntry) {
        return -kExecFormat;
    }
    for (unsigned page = kForegroundStackFirstPage; page < kForegroundPageCount; ++page) {
        if (const int error = StagePage(page, true, initial)) {
            return error;
        }
        __builtin_memset(reinterpret_cast<void*>(g_staged.frames_[page]), 0, kForegroundPageBytes);
    }
    entry = elf.entry_;
    return 0;
}

/**
 * @brief Checks the full supplied buffer before reading any of its user bytes.
 * @param address First requested virtual address.
 * @param count Byte count.
 * @return True when the buffer is empty or lies entirely in mapped user pages.
 */
bool UserRange(uintptr_t address, size_t count, bool write = false) noexcept {
    if (count == 0) {
        return true;
    }

    constexpr uintptr_t end = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    if (address < kForegroundBase || address >= end || count > end - address) {
        return false;
    }

    const uintptr_t offset = address - kForegroundBase;
    for (size_t page = offset / kForegroundPageBytes;
         page <= (offset + count - 1) / kForegroundPageBytes;
         ++page) {
        if (!g_image->frames_[page] || g_image->hidden_[page] ||
            (write && !g_image->writable_[page])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Returns the supervisor alias of a previously checked foreground address.
 */
unsigned char* Alias(uintptr_t address) noexcept {
    const size_t offset = address - kForegroundBase;
    return reinterpret_cast<unsigned char*>(g_image->frames_[offset / kForegroundPageBytes]) +
           offset % kForegroundPageBytes;
}

/**
 * @brief One native integer context in the circular foreground run list.
 * @details Joinable exits retain their result until collected. A waiter has exactly
 * one outgoing dependency and may itself have one joining thread.
 */
class ForegroundThread {
public:

    /**
     * @brief Saved trap words, run-list successor and optional join dependency.
     */
    uintptr_t frame_[ForegroundFrame::kWords];

    /**
     * @brief Next scheduler record in traversal order.
     */
    ForegroundThread* next_;

    /**
     * @brief Thread whose exit must precede resumption.
     */
    ForegroundThread* waiting_;

    /**
     * @brief Word address while parked, zero while eligible to run.
     */
    uintptr_t word_;

    /**
     * @brief Shared backing identity while parked, zero for process-scoped waits.
     */
    uint64_t shared_identity_;

    /**
     * @brief Monotonic expiration for a sleep or word wait, zero if untimed.
     */
    uint64_t deadline_;

    /**
     * @brief Non-null for a direct fork child. The parent can wait for any child.
     */
    ForegroundProcess* process_;

    /**
     * @brief Whether any child can satisfy the current wait.
     */
    bool any_;

    /**
     * @brief Deferred read or poll, UART interest and remaining timer ticks.
     */
    bool pending_;

    /**
     * @brief Whether the pending operation watches pipe state changes.
     */
    bool channel_;

    /**
     * @brief Last pipe generation sampled before parking.
     */
    unsigned generation_;

    /**
     * @brief Whether console input can wake the pending call.
     */
    bool input_;

    /**
     * @brief Timeout steps remaining for the pending call.
     */
    int remaining_;

    /**
     * @brief User result pointer for join, exit value, identity and stack page.
     */
    uintptr_t output_;

    /**
     * @brief Result retained until join or child collection.
     */
    uintptr_t value_;

    /**
     * @brief Identifier returned to the creator.
     */
    unsigned id_;

    /**
     * @brief First page index reserved for the thread stack.
     */
    unsigned stack_;

    /**
     * @brief Whether the saved result is ready for collection.
     */
    bool exited_;

    /**
     * @brief Reclaim after exit without waiting for a joiner.
     */
    bool detached_;

    /**
     * @brief Nonzero while a request awaits delivery in the target context.
     */
    uintptr_t cancel_entry_;

    /**
     * @brief Suppress delivery while disabled or running cleanup handlers.
     */
    bool cancel_disabled_;

    /**
     * @brief Permit delivery without waiting for a cancellation point.
     */
    bool cancel_async_;

    /**
     * @brief Current word wait belongs to a condition variable or semaphore.
     */
    bool cancel_wait_;

    /**
     * @brief Zero for ordinary scheduling or the fixed round-robin priority.
     */
    uint8_t priority_;
#if defined(MINIOS_FOREGROUND_SMP)

    /**
     * @brief Whether the scheduler must postpone this thread.
     */
    bool deferred_;

    /**
     * @brief Whether a CPU is currently executing the thread.
     */
    bool running_;
#endif
};

/**
 * @brief A detached stack awaits collection once every worker has stopped.
 */
constinit bool g_detachedExit = false;

/**
 * @brief Only the initial thread needs storage before a program creates peers.
 */
constinit ForegroundThread                   g_main{};
constinit ForegroundThread*                  g_current = &g_main;
constinit KernelObjectPool<ForegroundThread> g_threads;
constinit unsigned                           g_nextId = 2;
constinit unsigned                           g_ticks  = 0;

/*
 * Count fixed-priority records until collection. Ordinary programs retain
 * the first-ready fast path and do not scan the entire list on each yield.
 */
constinit unsigned g_ranked = 0;

/**
 * @brief Updates the scheduler's priority count at publication, change or removal.
 * @param thread Thread owned by the scheduler.
 * @param priority Validated static priority.
 */
void SetPriority(ForegroundThread& thread, unsigned priority) noexcept {
    g_ranked -= thread.priority_ != 0;
    thread.priority_ = static_cast<uint8_t>(priority);
    g_ranked += priority != 0;
}

/**
 * @brief Distinguishes discarded object pages from holes and protected mappings.
 * @param address Fault address saved by the board, zero for other exceptions.
 * @return Signal encoded in the wait status of the terminating process.
 */
unsigned ForegroundFaultSignal(uintptr_t address) noexcept {
    const auto index = (address - kForegroundBase) / kForegroundPageBytes;
    if (index < kForegroundPageCount && g_image->mapped_[index] && !g_image->frames_[index] &&
        !g_image->hidden_[index]) {
        return kSigBus;
    }
    return kSigSegv;
}

#if defined(MINIOS_FOREGROUND_SMP)

/*
 * Only the primary edits the run list. A worker borrows one complete user
 * frame until its timer, a fault or a syscall returns ownership.
 */
constinit ForegroundThread* g_running[kForegroundCpus]{};
constinit unsigned          g_nextWorker = 1;

/**
 * @brief Checks whether a saved frame can resume directly on a secondary CPU.
 * @param thread Candidate in the current foreground group.
 * @return True if no wait, trap or prior worker owns its next transition.
 */
bool CanLend(const ForegroundThread& thread) noexcept {
    return !thread.running_ && !thread.deadline_ && !thread.word_ && !thread.waiting_ &&
           !thread.exited_ && !thread.pending_ && !thread.deferred_;
}

/**
 * @brief Leaves a primary CPU slot for a ready trap if all higher ranks still fit.
 * @param owner Highest-ranked ready thread needing primary-side completion.
 * @return True when higher-priority work can move to secondary CPUs.
 */
bool HasServiceSlot(const ForegroundThread& owner) noexcept {
    /*
     * Direct children use distinct address spaces and cannot share workers.
     */
    if (g_private || g_main.next_->process_) {
        return false;
    }
    unsigned slots = ForegroundCpuCount() - 1;
    auto*    peer  = g_current;
    do {
        if (peer->running_ || (peer->priority_ > owner.priority_ && CanLend(*peer))) {
            if (!slots) {
                return false;
            }
            --slots;
        }
        peer = peer->next_;
    } while (peer != g_current);
    return true;
}

/**
 * @brief Lend ready peers round-robin to idle CPUs in the same address space.
 */
void DispatchPeers() noexcept {
    if (g_private || g_main.next_ == &g_main || g_main.next_->process_) {
        return;
    }

    /*
     * Search for a runnable peer before advancing the CPU cursor. A trap
     * with no work to dispatch must not consume an idle CPU's turn.
     */
    const unsigned online    = ForegroundCpuCount();
    unsigned       remaining = online - 1;
    auto*          cursor    = g_current->next_;
    while (remaining && cursor != g_current) {
        ForegroundThread* peer = nullptr;
        for (auto* candidate = cursor; candidate != g_current; candidate = candidate->next_) {
            if (!CanLend(*candidate)) {
                continue;
            }
            if (!peer || candidate->priority_ > peer->priority_) {
                peer = candidate;
            }
            if (!g_ranked) {
                break;
            }
        }
        if (!peer) {
            return;
        }
        /*
         * Ranked candidates can precede the winner in list order. Revisit them
         * for the next idle CPU, skipping frames already lent to workers.
         */
        if (!g_ranked) {
            cursor = peer->next_;
        }

        /*
         * Keep a two-thread handoff on the last worker. On boards without
         * interprocessor interrupts a cold worker may sleep until its next
         * timer tick. Resume rotation as soon as a third thread joins.
         */
        if (peer->next_ == g_current && peer == g_current->next_) {
            g_nextWorker = g_nextWorker == 1 ? online - 1 : g_nextWorker - 1;
        }
        while (remaining) {
            --remaining;
            const unsigned cpu = g_nextWorker;
            if (++g_nextWorker == online) {
                g_nextWorker = 1;
            }
            if (g_running[cpu]) {
                continue;
            }
            peer->running_ = true;
            g_running[cpu] = peer;
            DispatchForegroundSlice(cpu, peer->frame_, peer->id_);
            break;
        }
    }
}

/**
 * @brief Collects finished slices, optionally waiting for every worker.
 * @param readyOnly Leave running frames on their CPUs during a voluntary yield.
 * @return Terminating signal of a faulted worker, or zero if all slices completed normally.
 */
unsigned CollectPeers(bool readyOnly) noexcept {
    unsigned signal = 0;
    for (unsigned cpu = 1; cpu < ForegroundCpuCount(); ++cpu) {
        auto* peer = g_running[cpu];
        if (!peer || (readyOnly && !ForegroundSliceReady(cpu))) {
            continue;
        }

        const unsigned reason = FinishForegroundSlice(cpu);
        g_running[cpu]        = nullptr;
        peer->running_        = false;
        if (reason == 2) {
            signal = ForegroundFaultSignal(peer->frame_[0]);
        } else if (reason == 0) {
            using namespace ForegroundFrame;
            const auto call = static_cast<Syscall>(peer->frame_[kNumber]);
            if (call == Syscall::YIELD) {
                peer->frame_[kResult] = 0;
            } else if (call == Syscall::EXIT_THREAD && peer != &g_main) {
                peer->value_  = peer->frame_[kFirst];
                peer->exited_ = true;
                g_detachedExit |= peer->detached_;
            } else {
                peer->deferred_ = true;
            }
        }
    }
    return signal;
}

/**
 * @brief Reclaims user frames before accessing any of their mutable translations.
 * @param readyOnly Collect completed slices only when the active task yields.
 */
void DrainPeers(bool readyOnly = false) noexcept {
    if (const unsigned signal = CollectPeers(readyOnly)) {
        MiniOSLeaveForeground(128 + signal);
    }
}
#endif

/**
 * @brief Validates an entire mapped interval before changing any per-image page locks.
 * @param call Residency acquisition, release or synchronization operation.
 * @param address First byte of the interval, page aligned for synchronization.
 * @param length Byte length, possibly spanning a partial first or last page.
 * @param flags Synchronization mode, ignored for lock operations.
 * @return Zero or a negative ABI error with no partial lock changes.
 */
int ManageResidentPages(Syscall call, uintptr_t address, size_t length, uintptr_t flags) noexcept {
    static_assert(kForegroundPageCount <= 32);
    const bool sync = call == Syscall::MSYNC;
    if (sync && (address % kForegroundPageBytes || !ValidMemorySync(flags))) {
        return -kInvalid;
    }
    if (!length) {
        return 0;
    }
    const size_t     offset = address - kForegroundBase;
    constexpr size_t window = kForegroundPageCount * kForegroundPageBytes;
    if (offset >= window || length > window - offset) {
        return -kNoMemory;
    }
    const unsigned first = offset / kForegroundPageBytes;
    const unsigned last  = (offset + length - 1) / kForegroundPageBytes;
    uint32_t       mask  = 0;
    for (unsigned i = first; i <= last; ++i) {
        if (!g_image->frames_[i] && !g_image->mapped_[i]) {
            return -kNoMemory;
        }
        if (call == Syscall::MLOCK && !g_image->frames_[i]) {
            return -kAgain;
        }
        mask |= uint32_t{1} << i;
    }
    if (sync) {
        if ((flags & kMsInvalidate) && (g_image->locked_ & mask)) {
            return -kBusy;
        }
        /*
         * Anonymous pages and named objects are RAM-backed and coherent.
         * There is no separate device copy or delayed writeback on these boards.
         */
        if (flags & kMsSync) {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
        }
    } else if (call == Syscall::MLOCK) {
        g_image->locked_ |= mask;
    } else {
        g_image->locked_ &= ~mask;
    }
    return 0;
}

/**
 * @brief Publishes one user mapping after all frames have been acquired.
 * @param page Index in the active user window.
 * @param protection Zero for inaccessible, one for read, three for read and write.
 */
void ProtectPage(unsigned page, uintptr_t protection) noexcept {
    g_image->hidden_[page]   = protection == 0;
    g_image->writable_[page] = protection == 3;
    SetForegroundPage(page, protection ? g_image->frames_[page] : 0, protection == 3, false);
}

/**
 * @brief Prepares one data page without installing a user translation.
 * @param index Vacant slot in the active image.
 * @param shared Whether a child must alias the same data after fork.
 * @param node Optional backend describing a named mapping.
 * @param offset Aligned position of this slot in the object.
 * @return True for a backed page or a valid reservation past the object end.
 */
bool PrepareMappingPage(
    unsigned                        index,
    bool                            shared,
    [[maybe_unused]] const VfsNode* node,
    [[maybe_unused]] size_t         offset) noexcept {
#if MINIOS_MODULE_named_memory
    if (node) {
        return MapForegroundMemory(*g_image, index, *node, offset, shared);
    }
#endif
    if (shared) {
        if (auto* owner = CreateSharedPage()) {
            g_image->shared_[index] = owner;
            g_image->frames_[index] = owner->frame_;
        }
    } else if (const uintptr_t frame = ClaimKernelFrame()) {
        g_image->frames_[index] = frame;
        __builtin_memset(reinterpret_cast<void*>(frame), 0, kForegroundPageBytes);
    }
    return g_image->frames_[index] != 0;
}

/**
 * @brief Reserves consecutive virtual pages below all active stack guards.
 * @param count Positive number of pages bounded by the address window.
 * @param protection Validated native data permissions.
 * @param shared Retain each backing frame across fork when true.
 * @param node Named backend, or null for an anonymous mapping.
 * @param offset First byte of the mapping in its object.
 * @param readOnly Forbid write permission upgrades on a shared read-only description.
 * @return Base address or a negative allocation error without partial publication.
 */
intptr_t MapWindow(
    unsigned       count,
    uintptr_t      protection,
    bool           shared,
    const VfsNode* node,
    size_t         offset,
    bool           readOnly) noexcept {
    /*
     * Fill gaps from the bottom so new workers can continue growing down from the top.
     */
    constexpr unsigned first = (kForegroundCodeEnd - kForegroundBase) / kForegroundPageBytes;
    unsigned           run   = 0;
    for (unsigned page = first; page < kForegroundStackFirstPage - 1; ++page) {
        if (g_image->frames_[page] || g_image->mapped_[page] || g_image->guard_[page]) {
            run = 0;
            continue;
        }
        if (++run != count) {
            continue;
        }

        /*
         * Keep acquired frames invisible until the whole request can succeed.
         */
        const unsigned start = page + 1 - count;
        for (unsigned index = start; index <= page; ++index) {
            const size_t position = offset + (index - start) * kForegroundPageBytes;
            if (!PrepareMappingPage(index, shared, node, position)) {
                for (unsigned pending = start; pending < index; ++pending) {
                    ReleaseSlot(*g_image, pending);
                }
                return -kNoMemory;
            }
        }
        for (unsigned index = start; index <= page; ++index) {
            g_image->mapped_[index]    = true;
            g_image->read_only_[index] = readOnly;
            ProtectPage(index, protection);
        }
        return kForegroundBase + start * kForegroundPageBytes;
    }
    return -kNoMemory;
}

/**
 * @brief Resolves an anonymous mode or a snapshot of a descriptor mapping request.
 * @param argument Anonymous mode or user pointer to the extended arguments.
 * @param count Number of consecutive pages requested.
 * @param protection Validated native data permissions.
 * @return Address of the new view or a negative error.
 */
intptr_t MapForeground(uintptr_t argument, unsigned count, uintptr_t protection) noexcept {
    if (argument == 0 || argument == kMapPrivate || argument == kMapShared) {
        return MapWindow(count, protection, argument == kMapShared, nullptr, 0, false);
    }
#if !MINIOS_MODULE_named_memory
    return -kUnsupported;
#else
    ForegroundMapping request{};
    if (!UserRange(argument, sizeof(request))) {
        return -kFault;
    }

    auto* bytes = reinterpret_cast<unsigned char*>(&request);
    for (size_t i = 0; i < sizeof(request); ++i) {
        bytes[i] = *Alias(argument + i);
    }
    const bool shared = request.mode_ == kMapShared;
    if ((!shared && request.mode_ != kMapPrivate) || request.offset_ > INTPTR_MAX ||
        request.offset_ % kForegroundPageBytes) {
        return -kInvalid;
    }
    if (!g_files->Contains(request.descriptor_)) {
        return -kBadDescriptor;
    }

    const auto& file = *(*g_files)[request.descriptor_].Get();
    if (file.kind_ != DescriptorKind::FILE) {
        return -kNoDevice;
    }
    const auto& node = static_cast<const Handle&>(file).node_;
    if (!IsForegroundMemory(node)) {
        return -kUnsupported;
    }
    const bool readOnly = shared && (file.status_ & kAccessMask) == kReadOnly;
    if (readOnly && (protection & kProtWrite)) {
        return -kAccess;
    }

    /*
     * Even a zero-length object accepts reservations. The first inaccessible
     * byte on a whole page beyond its end is diagnosed at access time.
     */
    if (request.offset_ > INTPTR_MAX - (count * kForegroundPageBytes - 1)) {
        return -kOverflow;
    }
    return MapWindow(count, protection, shared, &node, request.offset_, readOnly);
#endif
}

/**
 * @brief Changes user mappings while all remote translations are quiescent.
 * @param call Mapping, removal or protection operation.
 * @param address Creation mode, mapping arguments or aligned start of an existing range.
 * @param length Requested byte count before rounding.
 * @param protection Native protection bits, ignored for removal.
 * @return Address for creation, zero for an update or a negative error.
 */
intptr_t
ChangeMapping(Syscall call, uintptr_t address, size_t length, uintptr_t protection) noexcept {
    if (!length || (call != Syscall::MMAP && address % kForegroundPageBytes)) {
        return -kInvalid;
    }
    if (call != Syscall::MUNMAP && protection != 0 && protection != 1 && protection != 3) {
        return -kUnsupported;
    }

    /*
     * Subtract before rounding so a near-SIZE_MAX request cannot wrap into a small one.
     */
    const size_t    count = 1 + (length - 1) / kForegroundPageBytes;
    const uintptr_t start = (address - kForegroundBase) / kForegroundPageBytes;
    if (count > kForegroundPageCount ||
        (call != Syscall::MMAP &&
         (address < kForegroundBase || start > kForegroundPageCount - count))) {
        return -kNoMemory;
    }
    if (call != Syscall::MMAP) {
        /*
         * Validate the full range before making any changes. Only removal tolerates holes.
         */
        for (unsigned i = start; i < start + count; ++i) {
            if (call == Syscall::MPROTECT && (protection & kProtWrite) && g_image->read_only_[i]) {
                return -kAccess;
            }
            if (!g_image->mapped_[i] && (g_image->frames_[i] || call == Syscall::MPROTECT)) {
                return g_image->frames_[i] ? -kAccess : -kNoMemory;
            }
        }
    }
#if defined(MINIOS_FOREGROUND_SMP)
    DrainPeers();
#endif
    if (call == Syscall::MMAP) {
        return MapForeground(address, count, protection);
    }
    for (unsigned i = start; i < start + count; ++i) {
        if (call == Syscall::MPROTECT) {
            ProtectPage(i, protection);
        } else if (g_image->mapped_[i]) {
            /*
             * Remove the last translation before returning its backing storage.
             */
            SetForegroundPage(i, 0, false, false);
            ReleaseSlot(*g_image, i);
        }
    }
    return 0;
}

/*
 * The original process shares one reference across all its threads. An empty
 * node represents the initial root and owns no backend reference.
 */
constinit VfsNode g_workingDirectory{};

/**
 * @brief Borrows the active process directory under the foreground scheduler gate.
 * @return Mutable reference valid until the next process switch.
 */
VfsNode& WorkingDirectory() noexcept {
    return g_private ? g_private->working_directory_ : g_workingDirectory;
}

/**
 * @brief Releases the retained directory and restores the implicit root.
 * @param node Directory owned by a process or a temporary lookup.
 */
void ReleaseDirectory(VfsNode& node) noexcept {
    if (node.close_) {
        node.close_(node.object_);
    }
    node = {};
}

/**
 * @brief Acquires the replacement before releasing the old directory.
 * @param current Process reference left intact on lookup failure.
 * @param path Canonical pathname or a pinned directory basename, empty for root.
 * @return Zero or negative errno.
 */
int ChangeDirectory(VfsNode& current, const char* path) noexcept {
    VfsNode replacement{};
    if (const int error = OpenVfs(*path ? path : "/", kOpenDirectory, replacement)) {
        return error;
    }

    ReleaseDirectory(current);
    current = replacement;
    return 0;
}

/**
 * @brief Exports the absolute working directory across potentially split user frames.
 * @param address User output address.
 * @param capacity Available bytes including the terminator.
 * @return Zero or a negative error before any writes.
 */
int CurrentPath(uintptr_t address, size_t capacity) noexcept {
    const char* name  = WorkingDirectory().directory_;
    size_t      bytes = 2;
    if (name) {
        while (name[bytes - 2]) {
            ++bytes;
        }
    }
    if (!capacity) {
        return -kInvalid;
    }
    if (capacity < bytes) {
        return -kRange;
    }
    if (!UserRange(address, bytes, true)) {
        return -kFault;
    }

    *Alias(address) = '/';
    for (size_t i = 1; i + 1 < bytes; ++i) {
        *Alias(address + i) = name[i - 1];
    }
    *Alias(address + bytes - 1) = 0;
    return 0;
}

/**
 * @brief Drops inherited references and all private pages, including partial forks.
 * @param child Unpublished or inactive child address space.
 */
void ReleaseChild(ForegroundProcess& child) noexcept {
    ReleaseDirectory(child.working_directory_);
    auto& files = child.files_;
    for (unsigned fd = files.Find(0, true); fd < kDescriptorCount; fd = files.Find(fd + 1, true)) {
        files.Reset(fd);
    }
    ReleaseImage(child.image_);
    g_children.Destroy(child);
}

/**
 * @brief Replaces writable mappings before returning to a different process.
 * @param child Incoming private state or null for the original address space.
 */
void Activate(ForegroundProcess* child) noexcept {
    if (g_private == child) {
        return;
    }
    auto* next = child ? &child->image_ : &g_original;
    SwitchImage(*g_image, *next);
    g_image   = next;
    g_private = child;
    g_files   = child ? &child->files_ : &g_table;
}

/**
 * @brief Constructs an unpublished direct child with the parent's descriptor references.
 * @param clone Whether to copy the caller image for fork.
 * @param output Receives a private context on success.
 * @return Zero or a negative error after rollback.
 */
[[nodiscard]] int PrepareChild(bool clone, ForegroundThread*& output) noexcept {
    if (g_current != &g_main || !g_nextId) {
        return -kUnsupported;
    }
    for (auto* peer = g_main.next_; peer != &g_main; peer = peer->next_) {
        if (!peer->process_) {
            return -kBusy;
        }
    }
    auto* child = g_children.Create();
    if (!child) {
        return -kNoMemory;
    }
    if (const char* name = g_workingDirectory.directory_) {
        if (const int error = ChangeDirectory(child->working_directory_, name)) {
            ReleaseChild(*child);
            return error;
        }
    }
    for (unsigned i = 0; clone && i < kForegroundPageCount; ++i) {
#if MINIOS_MODULE_named_memory
        if (const auto* view = g_image->views_[i]) {
            if (!CloneForegroundMemory(child->image_, *view)) {
                ReleaseChild(*child);
                return -kNoMemory;
            }
            child->image_.mapped_[i]    = true;
            child->image_.writable_[i]  = g_image->writable_[i];
            child->image_.read_only_[i] = g_image->read_only_[i];
            child->image_.hidden_[i]    = g_image->hidden_[i];
            continue;
        }
#endif
        const auto source = g_image->frames_[i];
        if (!source) {
            continue;
        }
        /*
         * Copy the view rather than the bytes of a shared page. Children can
         * change permissions or remove individual pages without altering the parent.
         */
        if (auto* owner = g_image->shared_[i]) {
            ++owner->references_;
            child->image_.frames_[i]    = source;
            child->image_.shared_[i]    = owner;
            child->image_.writable_[i]  = g_image->writable_[i];
            child->image_.mapped_[i]    = true;
            child->image_.read_only_[i] = g_image->read_only_[i];
            child->image_.hidden_[i]    = g_image->hidden_[i];
            continue;
        }
        if (!g_image->writable_[i] && source == StaticPage(i)) {
            child->image_.frames_[i] = source;
            continue;
        }
        const auto page = ClaimKernelFrame();
        if (!page) {
            ReleaseChild(*child);
            return -kNoMemory;
        }
        child->image_.frames_[i]   = page;
        child->image_.writable_[i] = g_image->writable_[i];
        child->image_.mapped_[i]   = g_image->mapped_[i];
        child->image_.hidden_[i]   = g_image->hidden_[i];
        __builtin_memcpy(
            reinterpret_cast<void*>(page),
            reinterpret_cast<const void*>(source),
            kForegroundPageBytes);
    }
    for (unsigned fd = g_table.Find(0, true); fd < kDescriptorCount;
         fd          = g_table.Find(fd + 1, true)) {
        auto& slot = g_table[fd];
        if (slot.Flags() & kCloseOnFork) {
            continue;
        }
        if (!child->files_.Install(fd, *slot.Get(), slot.Flags())) {
            ReleaseChild(*child);
            return -kNoMemory;
        }
    }
    auto* thread = g_threads.Create();
    if (!thread) {
        ReleaseChild(*child);
        return -kNoMemory;
    }

    thread->process_ = child;
    output           = thread;
    return 0;
}

/**
 * @brief Makes a fully initialized process visible to wait and dispatch.
 * @param thread Prepared process context.
 * @param priority Initial scheduling priority.
 * @return Newly assigned positive child identifier.
 */
[[nodiscard]] unsigned PublishChild(ForegroundThread* thread, unsigned priority) noexcept {
    SetPriority(*thread, priority);
    thread->id_   = g_nextId++;
    thread->next_ = g_main.next_;
    g_main.next_  = thread;
    if (!g_ticks) {
        g_ticks = 50;
        static_cast<void>(ArmKernelAlarm(1));
    }
    return thread->id_;
}

/**
 * @brief Copies the parent's return frame and resumes the child with a zero result.
 * @param frame Current native trap frame.
 * @return Positive child ID or a negative error.
 */
[[nodiscard]] intptr_t Fork(const uintptr_t* frame) noexcept {
    ForegroundThread* thread = nullptr;
    if (const int error = PrepareChild(true, thread)) {
        return error;
    }
    for (unsigned i = 0; i < ForegroundFrame::kWords; ++i) {
        thread->frame_[i] = i == ForegroundFrame::kResult ? 0 : frame[i];
    }
    return PublishChild(thread, g_current->priority_);
}

/**
 * @brief Unlinks a collected context and releases its address space or guarded stack.
 * @param child Exited or discarded non-initial context.
 */
void Reap(ForegroundThread& child) noexcept {
    auto* previous = &g_main;
    while (previous->next_ != &child) {
        previous = previous->next_;
    }
    previous->next_ = child.next_;
    SetPriority(child, 0);
    if (child.process_) {
        ReleaseChild(*child.process_);
        g_threads.Destroy(child);
        return;
    }
    g_image->guard_[child.stack_ - 1] = false;
    for (unsigned i = child.stack_; i < child.stack_ + 2; ++i) {
        SetForegroundPage(i, 0, false, false);
        ReleaseSlot(*g_image, i);
    }
    g_threads.Destroy(child);
}

/**
 * @brief Copies the join result after checking the destination at wake time.
 * @param child Exited thread, including its retained result.
 * @param output Optional user return slot.
 * @return Zero for a thread, a child PID for waitpid, or a retryable copy error.
 */
intptr_t Collect(ForegroundThread& child, uintptr_t output) noexcept {
    if (child.process_) {
        const unsigned status = child.value_;
        const unsigned id     = child.id_;
        if (output) {
            if (!UserRange(output, sizeof(status), true)) {
                return -kFault;
            }
            __builtin_memcpy(Alias(output), &status, sizeof(status));
        }
        Reap(child);
        return id;
    }
    if (output) {
        if (!UserRange(output, sizeof(uintptr_t), true)) {
            return -kFault;
        }
        __builtin_memcpy(Alias(output), &child.value_, sizeof(uintptr_t));
    }
    if (&child == &g_main) {
        /*
         * The initial context permanently anchors the circular run list.
         */
        child.detached_ = true;
    } else {
        Reap(child);
    }
    return 0;
}

/**
 * @brief Waits for a direct child or reports its status without sleeping.
 * @param id Specific child ID or all bits set to wait for any child.
 * @param output Optional 32-bit wait status.
 * @param flags Zero or the nonblocking wait option.
 * @return Reaped PID, zero for no result yet, or a negative error.
 */
intptr_t WaitChild(uintptr_t id, uintptr_t output, uintptr_t flags) noexcept {
    if (flags & ~uintptr_t{kWaitNoHang}) {
        return -kInvalid;
    }
    if (g_current != &g_main) {
        return -kNoChild;
    }
    ForegroundThread* match = nullptr;
    for (auto* child = g_main.next_; child != &g_main; child = child->next_) {
        if (child->process_ && (child->id_ == id || id == UINTPTR_MAX)) {
            if (child->exited_) {
                return Collect(*child, output);
            }
            match = child;
        }
    }
    if (!match) {
        return -kNoChild;
    }
    if (!flags) {
        g_main.waiting_ = match;
        g_main.output_  = output;
        g_main.any_     = id == UINTPTR_MAX;
    }
    return 0;
}

/**
 * @brief Unmaps detached stacks only when the current thread is live and all workers stopped.
 */
void ReapDetached() noexcept {
    if (g_detachedExit) {
        g_detachedExit = false;
        auto* peer     = g_main.next_;
        while (peer != &g_main) {
            auto* following = peer->next_;
            if (peer->detached_ && peer->exited_) {
                Reap(*peer);
            }
            peer = following;
        }
    }
}

/**
 * @brief Finds two unused stack pages with an unmapped guard below them.
 * @return First usable stack page, or zero when the address window is full.
 */
unsigned FreeStack() noexcept {
    constexpr unsigned firstData = (kForegroundCodeEnd - kForegroundBase) / kForegroundPageBytes;
    unsigned           page      = kForegroundStackFirstPage - kForegroundStackStride;
    const auto         occupied  = [](unsigned slot) noexcept {
        return g_image->frames_[slot] || g_image->mapped_[slot];
    };
    while (page > firstData && (occupied(page - 1) || occupied(page) || occupied(page + 1))) {
        page -= kForegroundStackStride;
    }
    return page > firstData ? page : 0;
}

/**
 * @brief Allocates a guarded stack inside unused data-window pages.
 * @param output Receives a native ID or the legacy 32-bit ID.
 * @param entry User entry point taking one machine word.
 * @param argument Initial argument or address of a native startup payload.
 * @param native True for the POSIX callback trampoline.
 * @return Zero on success or a negative error without publishing a thread.
 */
intptr_t Spawn(uintptr_t output, uintptr_t entry, uintptr_t argument, bool native) noexcept {
    if (g_private || (g_main.next_ != &g_main && g_main.next_->process_)) {
        return -kBusy;
    }
    unsigned page = FreeStack();
#if defined(MINIOS_FOREGROUND_SMP)
    if (!page) {
        /*
         * A worker may already have returned from its detached callback since
         * the last nonblocking yield. Reclaim before reporting exhaustion and
         * before validating any user address that could belong to that stack.
         */
        DrainPeers();
        ReapDetached();
        page = FreeStack();
    }
#endif
    if (!page || !g_nextId) {
        return -kAgain;
    }

    const auto bytes = native ? sizeof(unsigned long) : sizeof(unsigned);
    if (!UserRange(output, bytes, true) || entry >= kForegroundCodeEnd || !UserRange(entry, 1)) {
        return -kFault;
    }

    unsigned        priority = g_current->priority_;
    ForegroundStart payload{};
    if (native) {
        if (!UserRange(argument, sizeof(payload))) {
            return -kFault;
        }
        auto* destination = reinterpret_cast<unsigned char*>(&payload);
        for (size_t i = 0; i < sizeof(payload); ++i) {
            destination[i] = *Alias(argument + i);
        }
        const auto encoded = payload.options_ >> 1;
        if (encoded > kSchedMaximumPriority + 1) {
            return -kInvalid;
        }
        if (encoded) {
            priority = static_cast<unsigned>(encoded - 1);
        }
        if (payload.callback_ >= kForegroundCodeEnd || !UserRange(payload.callback_, 1)) {
            return -kFault;
        }
    }

    auto* thread = g_threads.Create();
    if (!thread) {
        return -kNoMemory;
    }
    g_image->guard_[page - 1] = true;
    MapStackPage(page);
    MapStackPage(page + 1);
    thread->id_    = g_nextId++;
    thread->stack_ = page;
    SetPriority(*thread, priority);
    uintptr_t top   = kForegroundBase + (page + 2) * kForegroundPageBytes;
    auto*     alias = g_frames[page + 1] + kForegroundPageBytes;
    if (native) {
        /*
         * Reserve startup bytes above the downward-growing stack. The caller
         * can immediately overwrite its argument record once the gate returns.
         */
        constexpr size_t reserve = (sizeof(payload) + 15) & ~size_t{15};
        top -= reserve;
        alias -= reserve;
        __builtin_memcpy(alias, &payload, sizeof(payload));
        argument          = top;
        thread->detached_ = (payload.options_ & 1) != 0;
    }
    ForegroundFrame::Initialize(thread->frame_, entry, argument, top, alias);
    thread->next_    = g_current->next_;
    g_current->next_ = thread;
    if (native) {
        const unsigned long id = thread->id_;
        __builtin_memcpy(Alias(output), &id, sizeof(id));
    } else {
        __builtin_memcpy(Alias(output), &thread->id_, sizeof(unsigned));
    }
    if (!g_ticks) {
        g_ticks = 50;
        static_cast<void>(ArmKernelAlarm(1));
    }
    return 0;
}

/**
 * @brief Looks up a thread belonging to the caller's process, including its initial thread.
 * @param id Requested identity.
 * @return Matching context or null for foreign or stale identifiers.
 */
ForegroundThread* FindThread(uintptr_t id) noexcept {
    auto* thread = g_current;
    do {
        if (thread->id_ == id && thread->process_ == g_current->process_) {
            return thread;
        }
        thread = thread->next_;
    } while (thread != g_current);
    return nullptr;
}

/**
 * @brief Copies a scheduler result to a prevalidated range, even across page boundaries.
 * @tparam T Fixed-size ABI value.
 * @param address Destination user address.
 * @param value Fully initialized result.
 */
template <typename T>
void WriteSchedulingValue(uintptr_t address, const T& value) noexcept {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
    for (size_t i = 0; i < sizeof(value); ++i) {
        *Alias(address + i) = bytes[i];
    }
}

/**
 * @brief Handles policy queries and commits validated priority changes atomically.
 * @param call Native scheduling selector.
 * @param id Local thread ID, zero for self, or policy for range queries.
 * @param second Requested policy or parameter address.
 * @param third Input priority or optional policy output address.
 * @param reschedule Whether a runnable peer may now outrank the caller.
 * @return Nonnegative result or negative error with all outputs unchanged.
 */
intptr_t ScheduleControl(
    Syscall   call,
    uintptr_t id,
    uintptr_t second,
    uintptr_t third,
    bool&     reschedule) noexcept {
    if (call == Syscall::SCHED_GET_PRIORITY_MIN || call == Syscall::SCHED_GET_PRIORITY_MAX) {
        if (id == kSchedOther) {
            return 0;
        }
        if (id != kSchedRoundRobin) {
            return -kInvalid;
        }
        return call == Syscall::SCHED_GET_PRIORITY_MIN ? kSchedMinimumPriority
                                                       : kSchedMaximumPriority;
    }
    if (id > INT32_MAX) {
        return -kInvalid;
    }
    auto* target = id ? FindThread(id) : g_current;
    if (!target || target->exited_) {
        return -kNoThread;
    }

    const int policy = SchedulingPolicy(target->priority_);
    if (call == Syscall::SCHED_GETSCHEDULER) {
        return policy;
    }
    if (call == Syscall::SCHED_GETPARAM) {
        const int priority = target->priority_;
        if (!UserRange(second, sizeof(priority), true) ||
            (third && !UserRange(third, sizeof(policy), true))) {
            return -kFault;
        }
        WriteSchedulingValue(second, priority);
        if (third) {
            WriteSchedulingValue(third, policy);
        }
        return 0;
    }
    if (call == Syscall::SCHED_RR_GET_INTERVAL) {
        /*
         * Foreground preemption and watchdog accounting use one millisecond ticks.
         */
        const timespec interval{0, 1000000};
        if (!UserRange(second, sizeof(interval), true)) {
            return -kFault;
        }
        WriteSchedulingValue(second, interval);
        return 0;
    }

    const bool      changePolicy = call == Syscall::SCHED_SETSCHEDULER;
    const uintptr_t input        = changePolicy ? third : second;
    int             priority     = 0;
    if (!UserRange(input, sizeof(priority))) {
        return -kFault;
    }
    auto* bytes = reinterpret_cast<unsigned char*>(&priority);
    for (size_t i = 0; i < sizeof(priority); ++i) {
        bytes[i] = *Alias(input + i);
    }
    if (!IsSchedulingPriority(changePolicy ? static_cast<int>(second) : policy, priority)) {
        return -kInvalid;
    }
    if (target->priority_ != priority) {
        reschedule = (target == g_current && priority < target->priority_) ||
                     (target != g_current && priority > g_current->priority_);
        SetPriority(*target, priority);
    }
    return changePolicy ? policy : 0;
}

/**
 * @brief Determines whether a pending request precedes this operation's side effects.
 * @param call Native foreground operation.
 * @param operation Futex operation word for synchronization waits.
 * @return True for cancellable calls only.
 */
bool CancellationPoint(Syscall call, uintptr_t operation) noexcept {
    switch (call) {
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
    case Syscall::CLOCK_NANOSLEEP:
    case Syscall::WAITPID:
    case Syscall::JOIN_THREAD:     return true;
    case Syscall::FUTEX:           return (operation & kForegroundCancellable) != 0;
    default:                       return false;
    }
}

/**
 * @brief Releases the target's wait without collecting a child or consuming a wake.
 * @param target Thread whose frame is no longer running on another CPU.
 * @param frame Live trap frame for the caller or saved context for a peer.
 */
void DeliverCancellation(ForegroundThread& target, uintptr_t* frame) noexcept {
    target.waiting_         = nullptr;
    target.any_             = false;
    target.pending_         = false;
    target.word_            = 0;
    target.deadline_        = 0;
    target.cancel_disabled_ = true;
#if defined(MINIOS_FOREGROUND_SMP)
    target.deferred_ = false;
#endif
    ForegroundFrame::RedirectCancellation(frame, target.cancel_entry_);
    target.cancel_entry_ = 0;
}

/**
 * @brief Queues cancellation, exchanges policy or tests a pending request.
 * @param frame Live caller context for immediate self-cancellation.
 * @param operation Request, state, type or explicit test.
 * @param value Target identity or new policy bit.
 * @param entry User trampoline supplied with a request.
 * @return Previous setting, zero on success or a negative error.
 */
intptr_t ChangeCancellation(
    uintptr_t* frame,
    uintptr_t  operation,
    uintptr_t  value,
    uintptr_t  entry) noexcept {
    if (operation == 0) {
        auto* peer = FindThread(value);
        if (!peer) {
            return -kNoThread;
        }
        if (entry >= kForegroundCodeEnd || !UserRange(entry, 1)) {
            return -kInvalid;
        }
#if defined(MINIOS_FOREGROUND_SMP)
        /*
         * A worker may publish an exit, a timer frame or a deferred syscall.
         * Never rewrite a borrowed frame before acquiring its completion.
         */
        if (peer->running_) {
            DrainPeers();
        }
#endif
        if (peer->exited_) {
            return 0;
        }
        peer->cancel_entry_ = entry;
        const unsigned page = peer->stack_ ? peer->stack_ : kForegroundStackFirstPage;
        auto*          flag =
            Alias(kForegroundBase + page * kForegroundPageBytes + kCancellationPendingOffset);
        __atomic_store_n(flag, 1, __ATOMIC_RELEASE);
        const bool blocked = peer->pending_ || peer->waiting_ ||
                             (peer->word_ ? peer->cancel_wait_ : peer->deadline_ != 0);
        if (!peer->cancel_disabled_ && (peer->cancel_async_ || blocked)) {
            DeliverCancellation(*peer, peer == g_current ? frame : peer->frame_);
        }
        return 0;
    }

    if (operation > 3 || value > 1) {
        return -kInvalid;
    }
    int previous = 0;
    if (operation != 3) {
        bool& setting = operation == 1 ? g_current->cancel_disabled_ : g_current->cancel_async_;
        previous      = setting;
        setting       = value;
    }
    if (g_current->cancel_entry_ && !g_current->cancel_disabled_ &&
        (operation == 3 || g_current->cancel_async_)) {
        DeliverCancellation(*g_current, frame);
    }
    return previous;
}

/**
 * @brief Checks whether a peer has already claimed the exit value.
 * @param target Context whose join right is being requested.
 * @return True while a waiter owns the right, including before collection.
 */
bool HasJoiner(const ForegroundThread& target) noexcept {
    for (auto* peer = target.next_; peer != &target; peer = peer->next_) {
        if (peer->waiting_ == &target) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Drops a join right without unmapping a stack still executing on another core.
 * @param id Thread owned by this process.
 * @return Zero or a negative error number.
 */
intptr_t Detach(uintptr_t id) noexcept {
    auto* target = FindThread(id);
    if (!target || target->process_) {
        return -kNoThread;
    }
    if (target->detached_ || HasJoiner(*target)) {
        return -kInvalid;
    }
    target->detached_ = true;
    if (target->exited_ && target != &g_main) {
#if defined(MINIOS_FOREGROUND_SMP)
        DrainPeers();
#endif
        Reap(*target);
    }
    return 0;
}

/**
 * @brief Parks the caller behind a live peer, rejecting cycles and duplicate waiters.
 * @param id Child identifier.
 * @param output Optional writable result slot.
 * @return Zero for collection or a registered wait, otherwise negative errno.
 */
intptr_t Join(uintptr_t id, uintptr_t output) noexcept {
    if (id == g_current->id_) {
        return -kDeadlock;
    }

    auto* child = FindThread(id);
    if (!child || child->process_) {
        return -kNoThread;
    }
    if (child->detached_) {
        return -kInvalid;
    }
    if (output && !UserRange(output, sizeof(uintptr_t), true)) {
        return -kFault;
    }
    for (auto* peer = child; peer; peer = peer->waiting_) {
        if (peer == g_current) {
            return -kDeadlock;
        }
    }
    if (HasJoiner(*child)) {
        return -kInvalid;
    }

    /*
     * A scheduled waiter keeps the join right even after remote exit.
     */
    if (child->exited_) {
#if defined(MINIOS_FOREGROUND_SMP)

        /*
         * Quiesce stale translations before unmapping or reusing a stack.
         */
        DrainPeers();
#endif
        return Collect(*child, output);
    }

    g_current->waiting_ = child;
    g_current->output_  = output;
    return 0;
}

/*
 * Only the primary CPU mutates these channels. Waiters remember the last
 * generation they sampled, so a close cannot leave a dangling wait pointer.
 */
constinit KernelObjectPool<Channel> g_channels;
constinit unsigned                  g_channelGeneration = 0;
constinit unsigned                  g_channelInode      = 0;

/**
 * @brief Recognizes either endpoint of a foreground pipe.
 * @param file Borrowed description.
 * @return True for an anonymous channel.
 */
[[nodiscard]] bool IsChannel(const OpenDescription& file) noexcept {
    return file.kind_ == DescriptorKind::PIPE_READ || file.kind_ == DescriptorKind::PIPE_WRITE;
}

/**
 * @brief Wakes pollers on EOF or broken pipes and frees unreferenced storage.
 * @param file Endpoint losing its last alias.
 */
void ReleaseChannel(OpenDescription& file) noexcept {
    auto& channel = *static_cast<ChannelEnd&>(file).channel_;
    ++g_channelGeneration;
    if (!channel.reader_.references_ && !channel.writer_.references_) {
        if (channel.page_) {
            ReleaseKernelFrame(channel.page_);
        }
        g_channels.Destroy(channel);
    }
}

/**
 * @brief Publishes the two lowest free descriptors as a single transaction.
 * @param address Writable user pair, untouched on failure.
 * @param flags Descriptor inheritance and nonblocking flags.
 * @return Zero or a negative error.
 */
[[nodiscard]] int OpenChannel(uintptr_t address, uintptr_t flags) noexcept {
    if (flags & ~uintptr_t{kOpenCloseOnExec | kOpenCloseOnFork | kOpenNonblock}) {
        return -kInvalid;
    }
    if (!UserRange(address, 2 * sizeof(int), true)) {
        return -kFault;
    }

    const unsigned readFd = g_files->Find(0, false);
    const unsigned writeFd =
        readFd < kDefaultDescriptors ? g_files->Find(readFd + 1, false) : kDefaultDescriptors;
    if (writeFd >= kDefaultDescriptors) {
        return -kFileLimit;
    }
    auto* channel = g_channels.Create();
    if (!channel) {
        return -kNoMemory;
    }
    const unsigned status  = flags & kOpenNonblock;
    const unsigned inherit = InheritanceFlags(flags);
    channel->reader_       = {
        {DescriptorKind::PIPE_READ, 0, ReleaseChannel, kReadOnly | status},
        channel
    };
    channel->writer_ = {
        {DescriptorKind::PIPE_WRITE, 0, ReleaseChannel, kWriteOnly | status},
        channel
    };
    channel->page_ = 0;
    channel->head_ = channel->used_ = 0;
    channel->inode_                 = ++g_channelInode;
    if (!g_files->Install(readFd, channel->reader_, inherit)) {
        g_channels.Destroy(*channel);
        return -kNoMemory;
    }
    if (!g_files->Install(writeFd, channel->writer_, inherit)) {
        g_files->Reset(readFd);
        return -kNoMemory;
    }
    const int pair[] = {static_cast<int>(readFd), static_cast<int>(writeFd)};
    for (size_t i = 0; i < sizeof(pair); ++i) {
        *Alias(address + i) = reinterpret_cast<const unsigned char*>(pair)[i];
    }
    return 0;
}

/**
 * @brief Samples data, atomic write capacity and unconditional peer loss.
 * @param file Live pipe endpoint.
 * @return Poll event mask before filtering by caller interest.
 */
[[nodiscard]] unsigned ChannelEvents(const OpenDescription& file) noexcept {
    const auto& channel = *static_cast<const ChannelEnd&>(file).channel_;
    if (file.kind_ == DescriptorKind::PIPE_READ) {
        return (channel.used_ ? kPollReadMask : 0) |
               (channel.writer_.references_ ? 0 : kPollHangup);
    }
    if (!channel.reader_.references_) {
        return kPollError;
    }
    return channel.used_ ? 0 : kPollWriteMask;
}

/**
 * @brief Advances all parked poll deadlines by one scheduler tick.
 */
void AdvanceWaits() noexcept {
    auto* peer = &g_main;
    do {
        if (peer->pending_ && peer->remaining_ > 0) {
            --peer->remaining_;
        }
        peer = peer->next_;
    } while (peer != &g_main);
}

/**
 * @brief Returns the next runnable task, idling only when all live peers are parked.
 * @return A ready task. Termination transfers control directly to the shell.
 */
ForegroundThread* SelectPeer() noexcept {
    for (;;) {
        uint64_t          nearest = 0;
        uint64_t          sampled = 0;
        bool              parked  = false;
        bool              timed   = false;
        bool              input   = false;
        ForegroundThread* best    = nullptr;
#if defined(MINIOS_FOREGROUND_SMP)
        ForegroundThread* owner = nullptr;
#endif
        auto* next = g_current;
        do {
            next = next->next_;
#if defined(MINIOS_FOREGROUND_SMP)
            if (next->running_) {
                continue;
            }
#endif
            if (next->exited_ || (next->waiting_ && !next->waiting_->exited_)) {
                continue;
            }
            if (next->deadline_) {
                if (!sampled) {
                    sampled = ForegroundNow();
                }
                if (sampled < next->deadline_) {
                    if (!nearest || next->deadline_ < nearest) {
                        nearest = next->deadline_;
                    }
                    continue;
                }
            } else if (next->word_) {
                parked = true;
                continue;
            } else if (
                next->pending_ && next->remaining_ && !(next->input_ && HasConsoleByte()) &&
                !(next->channel_ && next->generation_ != g_channelGeneration)) {
                parked |= next->channel_;
                timed |= next->remaining_ > 0;
                input |= next->input_;
                continue;
            }

            if (!g_ranked) {
                return next;
            }
            /*
             * Start at the successor so ties rotate in list order. Remember
             * completions that cannot be processed by an idle worker.
             */
            if (!best || next->priority_ > best->priority_) {
                best = next;
            }
#if defined(MINIOS_FOREGROUND_SMP)
            if (!CanLend(*next) && (!owner || next->priority_ > owner->priority_)) {
                owner = next;
            }
#endif
        } while (next != g_current);
        if (best) {
#if defined(MINIOS_FOREGROUND_SMP)
            if (owner && CanLend(*best) && HasServiceSlot(*owner)) {
                return owner;
            }
#endif
            return best;
        }
        if (!timed && !input && !nearest) {
            MiniOSLeaveForeground(parked ? 124 : 0);
        }
        DisarmForegroundTimer();
        if (timed) {
            SleepKernel(1);
            AdvanceWaits();
        } else if (nearest) {
            const auto now = ForegroundNow();
            if (nearest > now) {
                const auto     delta = nearest - now;
                const unsigned milliseconds =
                    delta >= kNanosecondsPerSecond
                        ? 1000
                        : (static_cast<unsigned>(delta) + 999999u) / 1000000u;
                if (input) {
                    static_cast<void>(WaitKernelInput(milliseconds));
                } else {
                    SleepKernel(milliseconds);
                }
            }
        } else {
            static_cast<void>(WaitKernelInput(-1));
            RefreshForegroundClock();
        }
        static_cast<void>(ArmKernelAlarm(g_ticks ? 1 : 50));
    }
}

/**
 * @brief Rotates on timer expiry, yield, exit or a blocking join.
 * @param frame Complete live exception frame, replaced in place before return.
 * @param yielding True only when the caller remains runnable after yielding.
 */
void Rotate(uintptr_t* frame, [[maybe_unused]] bool yielding = false) noexcept {
#if defined(MINIOS_FOREGROUND_SMP)
    DrainPeers(yielding);
#endif
    if (g_current->exited_ && g_private) {
        /*
         * A zombie retains its status but must not keep a pipe writer alive.
         */
        for (unsigned fd = g_files->Find(0, true); fd < kDescriptorCount;
             fd          = g_files->Find(fd + 1, true)) {
            g_files->Reset(fd);
        }
    }
    for (;;) {
        auto* previous = g_current;
        if (previous->exited_ && previous->process_ && g_main.any_) {
            g_main.waiting_ = previous;
        }
        auto* next = SelectPeer();
#if defined(MINIOS_FOREGROUND_SMP)
        /*
         * A voluntary yield always has a local fallback. Synchronize before
         * collecting any stack, but let unrelated CPU-bound peers keep running.
         */
        if (yielding && (g_detachedExit || next->waiting_)) {
            DrainPeers();
        }
#endif
        if (previous != next) {
            for (unsigned i = 0; i < ForegroundFrame::kWords; ++i) {
                if (!previous->exited_) {
                    previous->frame_[i] = frame[i];
                }
                frame[i] = next->frame_[i];
            }
            Activate(next->process_);
            g_current = next;
        }
        ReapDetached();

        if (next->deadline_) {
            frame[ForegroundFrame::kResult] = next->word_ ? -kTimedOut : 0;
            next->word_                     = 0;
            next->deadline_                 = 0;
        }
        if (next->pending_) {
            using namespace ForegroundFrame;
            next->pending_       = false;
            const bool polling   = frame[kNumber] == static_cast<uintptr_t>(Syscall::POLL);
            const int  remaining = next->remaining_;
            next->channel_       = false;
            const auto value     = MiniOSForegroundSyscall(
                frame[kNumber],
                frame[kFirst],
                frame[kSecond],
                polling ? static_cast<uintptr_t>(remaining) : frame[kThird]);
            if (next->pending_) {
                /*
                 * Another reader may win the data. Preserve the original arguments
                 * even on targets where the return register aliases the first one.
                 */
                if (polling) {
                    next->remaining_ = remaining;
                }
                continue;
            }
            frame[kResult] = value;
        }
        if (next->waiting_) {
            auto* child                     = next->waiting_;
            next->waiting_                  = nullptr;
            next->any_                      = false;
            frame[ForegroundFrame::kResult] = Collect(*child, next->output_);
        }
        return;
    }
}

/**
 * @brief Samples an unaligned user pollfd array after validating the full writable range.
 * @param address Array in user memory, possibly spanning noncontiguous pages.
 * @param count Record count, bounded by the descriptor namespace.
 * @param input Whether one or more entries watch the console.
 * @param channel Whether any entry observes pipe changes.
 * @return Ready count or a negative ABI error.
 */
intptr_t SampleForeground(uintptr_t address, uintptr_t count, bool& input, bool& channel) noexcept {
    if (count > kDefaultDescriptors) {
        return -kInvalid;
    }
    if (!UserRange(address, count * sizeof(PollEntry), true)) {
        return -kFault;
    }
    intptr_t ready = 0;
    for (uintptr_t i = 0; i < count; ++i, address += sizeof(PollEntry)) {
        PollEntry entry{};
        auto*     bytes = reinterpret_cast<unsigned char*>(&entry);
        for (size_t j = 0; j < offsetof(PollEntry, result_); ++j) {
            bytes[j] = *Alias(address + j);
        }
        if (entry.fd_ >= 0) {
            if (!g_files->Contains(entry.fd_)) {
                entry.result_ = kPollInvalid;
            } else {
                const auto& file = *(*g_files)[entry.fd_].Get();
                if (IsChannel(file)) {
                    channel       = true;
                    entry.result_ = ChannelEvents(file) & (entry.events_ | kPollAlways);
                } else {
                    const auto kind = file.kind_;
                    const bool watch =
                        kind == DescriptorKind::CONSOLE_IN && (entry.events_ & kPollReadMask);
                    input |= watch;
                    const unsigned events =
                        watch && HasConsoleByte() ? kPollReadMask
                        : kind == DescriptorKind::FILE || kind == DescriptorKind::MEDIA
                            ? kPollReadMask | kPollWriteMask
                        : kind == DescriptorKind::CONSOLE_OUT ? kPollWriteMask
                                                              : 0;
                    entry.result_ = entry.events_ & events;
                }
            }
        }
        for (size_t j = offsetof(PollEntry, result_); j < sizeof(PollEntry); ++j) {
            *Alias(address + j) = bytes[j];
        }
        ready += entry.result_ != 0;
    }
    return ready;
}

/**
 * @brief Borrow the watchdog only while blocked, then resume a fresh user slice.
 */
bool WaitForeground(bool input, int timeout) noexcept {
    DisarmForegroundTimer();
    bool received = false;
    if (input) {
        received = WaitKernelInput(timeout);
    } else {
        SleepKernel(static_cast<unsigned>(timeout));
    }
    RefreshForegroundClock();
    static_cast<void>(ArmKernelAlarm(g_ticks ? 1 : 50));
    return received;
}

/**
 * @brief Resolves all aliases again after a UART interrupt, without consuming input.
 */
intptr_t PollForeground(uintptr_t address, uintptr_t count, int timeout) noexcept {
    bool           input   = false;
    bool           channel = false;
    const intptr_t ready   = SampleForeground(address, count, input, channel);
    if (ready || !timeout) {
        return ready;
    }
    if (!input && !channel && timeout < 0) {
        /*
         * No signal source exists in the single foreground address space.
         */
        return -kUnsupported;
    }
    if (g_ticks) {
        g_current->pending_    = true;
        g_current->input_      = input;
        g_current->channel_    = channel;
        g_current->generation_ = g_channelGeneration;
        g_current->remaining_  = timeout > 0 && timeout < INT32_MAX ? timeout + 1 : timeout;
        return 0;
    }

    return WaitForeground(input, timeout) ? SampleForeground(address, count, input, channel) : 0;
}

/**
 * @brief Closes the backend only when the last descriptor alias goes away.
 */
void ReleaseHandle(OpenDescription& file) noexcept {
    auto& handle = static_cast<Handle&>(file);
    if (handle.node_.close_) {
        handle.node_.close_(handle.node_.object_);
    }
    g_handles.Destroy(handle);
}

/**
 * @brief Returns attributes without exposing the kernel address of the backend.
 * @param node Retained VFS object.
 * @return Metadata reflecting the current length and live link.
 */
FileInfo DescribeNode(const VfsNode& node) noexcept {
    FileInfo info{};
    info.inode_      = node.inode_;
    info.device_     = node.device_;
    info.mode_       = node.mode_;
    info.links_      = node.directory_ ? 2 : node.link_ && !*node.link_ ? 0 : 1;
    info.size_       = node.size_ ? node.size_(node.object_) : 0;
    info.block_size_ = kPageSize;
    info.blocks_     = (info.size_ + 511) / 512;
    return info;
}

/**
 * @brief Converts fixed-width fields to the target's native stat layout.
 * @param address User destination, validated in full before copying.
 * @param info Metadata copied while the descriptor is still live.
 * @return Zero or a negative range or memory error.
 */
int PublishStatus(uintptr_t address, const FileInfo& info) noexcept {
    if (info.size_ > INTPTR_MAX || info.inode_ > UINTPTR_MAX) {
        return -kOverflow;
    }
    struct stat output{};
    output.st_dev     = info.device_;
    output.st_ino     = info.inode_;
    output.st_mode    = info.mode_;
    output.st_nlink   = info.links_;
    output.st_size    = info.size_;
    output.st_blksize = info.block_size_;
    output.st_blocks  = info.blocks_;
    output.st_rdev    = info.raw_;
    if (!UserRange(address, sizeof(output), true)) {
        return -kFault;
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(&output);
    for (size_t i = 0; i < sizeof(output); ++i) {
        *Alias(address + i) = bytes[i];
    }
    return 0;
}

/**
 * @brief Publishes one native entry before committing the shared cursor.
 * @param handle Open file description with a stable directory name.
 * @param address Destination in the calling process.
 * @return One entry, zero at end or a negative error.
 */
int ReadDirectory(Handle& handle, uintptr_t address) noexcept {
    const auto& node = handle.node_;
    if (!node.directory_) {
        return -kNotDirectory;
    }

    /*
     * Root and system directory inodes are both one on their own devices.
     * Each RAM subdirectory has the namespace root as its parent.
     */
    dirent entry{};
    size_t next = handle.offset_;
    if (next < 2) {
        entry.d_type = DT_DIR;
        entry.d_ino  = next ? 1 : node.inode_;
        CopyText(entry.d_name, next ? ".." : ".");
        ++next;
    } else if (MatchesText(node.directory_, "bin")) {
        if (next - 2 > UINT32_MAX) {
            return 0;
        }
        const auto* file = GetRomFile(next - 2);
        if (!file) {
            return 0;
        }
        entry.d_type = DT_REG;
        entry.d_ino  = next++;
        CopyText(entry.d_name, file->name_);
    } else if (!*node.directory_ && next == 2) {
        entry.d_type = DT_DIR;
        entry.d_ino  = 1;
        CopyText(entry.d_name, "bin");
        ++next;
    } else if (!NextRamChild(node, next, entry)) {
        return 0;
    }

    /*
     * A fork can leave adjacent virtual pages backed by unrelated frames.
     */
    if (!UserRange(address, sizeof(entry), true)) {
        return -kFault;
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(&entry);
    for (size_t i = 0; i < sizeof(entry); ++i) {
        *Alias(address + i) = bytes[i];
    }
    handle.offset_ = next;
    return 1;
}

/**
 * @brief Inspects a descriptor even after the last pathname has been unlinked.
 * @param file Open file, device or console.
 * @param address Writable native status record.
 * @return Zero or a negative error.
 */
int DescriptorStatus(const OpenDescription& file, uintptr_t address) noexcept {
    if (file.kind_ == DescriptorKind::FILE) {
        return PublishStatus(address, DescribeNode(static_cast<const Handle&>(file).node_));
    }
#if defined(MINIOS_MEDIA)
    if (file.kind_ == DescriptorKind::MEDIA) {
        return PublishStatus(address, MediaInfo(static_cast<const MediaFile&>(file).entry_));
    }
#endif
    FileInfo info{};
    info.device_ = info.raw_ = 0x101;
    info.inode_              = 1;
    info.links_              = 1;
    if (IsChannel(file)) {
        info.device_     = 0x102;
        info.raw_        = 0;
        info.inode_      = static_cast<const ChannelEnd&>(file).channel_->inode_;
        info.mode_       = S_IFIFO | 0600;
        info.block_size_ = kForegroundPageBytes;
        return PublishStatus(address, info);
    }
    info.mode_       = S_IFCHR | 0666;
    info.block_size_ = 1;
    return PublishStatus(address, info);
}

/**
 * @brief Borrows the pinned basename of an open directory.
 * @param fd Descriptor in the active process.
 * @param name Receives a borrowed name on success, empty for root.
 * @return Zero, EBADF or ENOTDIR in kernel convention.
 */
int DirectoryName(uintptr_t fd, const char*& name) noexcept {
    if (!g_files->Contains(fd)) {
        return -kBadDescriptor;
    }
    const auto& file = *(*g_files)[fd].Get();
    if (file.kind_ != DescriptorKind::FILE) {
        return -kNotDirectory;
    }
    name = static_cast<const Handle&>(file).node_.directory_;
    return name ? 0 : -kNotDirectory;
}

/**
 * @brief Resolves components without erasing an invalid prefix before dot-dot.
 * @param path In-place pathname with room for a directory prefix.
 * @param directory Base descriptor, ignored for absolute paths.
 * @param call Operation used to distinguish creation from lookup.
 * @param destination Optional rename destination trailing slash output.
 * @return Zero or an error without changing the descriptor table.
 */
int PrefixDirectory(
    char (&path)[64],
    intptr_t directory,
    Syscall  call,
    bool*    destination = nullptr) noexcept {
    if (!path[0]) {
        return -kNoEntry;
    }

    /*
     * Begin at the physical directory for relative names. The media backend
     * retains responsibility for interpreting its own nested path components.
     */
    const char* base = nullptr;
    if (path[0] != '/') {
        if (directory == kAtCurrentDirectory) {
            base = WorkingDirectory().directory_;
        } else if (const int error = DirectoryName(directory, base)) {
            return error;
        }
    }
    char   resolved[sizeof(path)]{'/'};
    size_t used = 1;
    if (base) {
        while (*base) {
            resolved[used++] = *base++;
        }
    }

    const char* leaf = path;
    while (*leaf) {
        while (*leaf == '/') {
            ++leaf;
        }
        if (!*leaf) {
            break;
        }

        const char* start = leaf;
        while (*leaf && *leaf != '/') {
            ++leaf;
        }
        const size_t length   = leaf - start;
        const bool   trailing = *leaf != 0;
        while (*leaf == '/') {
            ++leaf;
        }
        if (*start == '.' && (length == 1 || (length == 2 && start[1] == '.'))) {
            if (!*leaf && (call == Syscall::RMDIR || call == Syscall::RENAMEAT)) {
                return -kInvalid;
            }
            if (length == 2) {
                /*
                 * The resident namespace supports one level below root.
                 */
                used           = 1;
                resolved[used] = 0;
            }
            continue;
        }

        if (length >= sizeof(dirent::d_name)) {
            return -kNameTooLong;
        }
        const size_t separator = used > 1 ? 1 : 0;
        if (used + separator + length >= sizeof(path)) {
            return -kNameTooLong;
        }
        if (separator) {
            resolved[used++] = '/';
        }
        __builtin_memcpy(resolved + used, start, length);
        used += length;
        resolved[used] = 0;
#if defined(MINIOS_MEDIA)
        if (*leaf && MatchesText(resolved, "/media")) {
            if (used + 1 >= sizeof(path)) {
                return -kNameTooLong;
            }
            resolved[used++] = '/';
            while (*leaf) {
                if (used + 1 >= sizeof(path)) {
                    return -kNameTooLong;
                }
                resolved[used++] = *leaf++;
            }
            resolved[used] = 0;
            break;
        }
#endif
        if (destination && !*leaf) {
            *destination = trailing;
        } else if (*leaf || (trailing && call != Syscall::MKDIR)) {
            VfsNode prefix{};
            if (const int error = OpenVfs(resolved, kOpenDirectory, prefix)) {
                return error;
            }
            ReleaseDirectory(prefix);
        }
    }
    __builtin_memcpy(path, resolved, used + 1);
    return 0;
}

/**
 * @brief Reserves a descriptor before creating or truncating its backend.
 * @param fd Available descriptor number.
 * @param flags Open and inheritance flags.
 * @param open Backend operation executed only after the slot is reserved.
 * @return Descriptor or a negative error after full rollback.
 */
template <typename Open>
int OpenHandle(unsigned fd, unsigned flags, Open open) noexcept {
    Handle* file = g_handles.Create();
    if (!file) {
        return -kNoMemory;
    }

    file->kind_    = DescriptorKind::FILE;
    file->release_ = ReleaseHandle;
    file->status_  = flags & (kAccessMask | kMutableStatus);
    if (!g_files->Install(fd, *file, InheritanceFlags(flags))) {
        g_handles.Destroy(*file);
        return -kNoMemory;
    }

    const int result = open(file->node_);
    if (result < 0) {
        g_files->Reset(fd);
        return result;
    }

    return fd;
}

#if MINIOS_MODULE_named_memory
/**
 * @brief Resolves a single shared memory name without filesystem path normalization.
 * @param address User string beginning with a slash.
 * @param flags Requested access and creation flags.
 * @param mode Creation permissions.
 * @param remove Unlink the name instead of opening it.
 * @return Descriptor, zero after unlink or a negative error.
 */
int NamedMemory(uintptr_t address, unsigned flags, unsigned mode, bool remove) noexcept {
    char name[64];
    for (unsigned i = 0; i < sizeof(name); ++i) {
        if (!UserRange(address + i, 1)) {
            return -kFault;
        }

        name[i] = *Alias(address + i);
        if (!name[i]) {
            if (i < 2) {
                return -kInvalid;
            }
            if (remove) {
                return AccessForegroundMemory(name, 0, 0, nullptr);
            }

            const unsigned fd = g_files->Find(0, false);
            if (fd >= kDefaultDescriptors) {
                return -kFileLimit;
            }
            return OpenHandle(fd, flags | kOpenCloseOnExec, [&](VfsNode& node) {
                return AccessForegroundMemory(name, flags, mode, &node);
            });
        }
        if ((name[i] == '/') != (i == 0)) {
            return -kInvalid;
        }
    }
    return -kNameTooLong;
}
#endif

/**
 * @brief Snapshots one pathname across discontiguous user mappings.
 * @param address User address of the first byte.
 * @param path Kernel buffer receiving the canonical absolute path.
 * @param directory Relative origin or AT_FDCWD.
 * @param call Operation controlling final component validation.
 * @param destination Optional rename destination trailing slash output.
 * @return Zero or negative errno before any namespace change.
 */
int ImportPath(
    uintptr_t address,
    char (&path)[64],
    intptr_t directory,
    Syscall  call,
    bool*    destination = nullptr) noexcept {
    for (unsigned i = 0; i < sizeof(path); ++i) {
        if (!UserRange(address + i, 1)) {
            return -kFault;
        }
        path[i] = *Alias(address + i);
        if (!path[i]) {
            break;
        }
        if (i == sizeof(path) - 1) {
            return -kNameTooLong;
        }
    }
    return PrefixDirectory(path, directory, call, destination);
}

/**
 * @brief Reserves descriptor storage before any filesystem mutation.
 */
int PathOperation(Syscall call, uintptr_t address, uintptr_t flags, uintptr_t extra) noexcept {
    intptr_t directory = kAtCurrentDirectory;
    if (call == Syscall::OPENAT || call == Syscall::FSTATAT || call == Syscall::MKDIRAT ||
        call == Syscall::UNLINKAT || call == Syscall::RENAMEAT) {
        directory = static_cast<intptr_t>(address);
        address   = flags;
        if (call == Syscall::OPENAT || call == Syscall::FSTATAT || call == Syscall::RENAMEAT) {
            PathArguments args{};
            if (!UserRange(extra, sizeof(args))) {
                return -kFault;
            }
            auto* bytes = reinterpret_cast<unsigned char*>(&args);
            for (size_t i = 0; i < sizeof(args); ++i) {
                bytes[i] = *Alias(extra + i);
            }
            flags = args.value_;
            extra = args.options_;
            if (call == Syscall::FSTATAT && extra && extra != kAtNoFollow) {
                return -kInvalid;
            }
            if (call != Syscall::RENAMEAT) {
                call = call == Syscall::OPENAT ? Syscall::OPEN : Syscall::STAT;
            }
        } else if (call == Syscall::MKDIRAT) {
            call  = Syscall::MKDIR;
            flags = extra;
        } else {
            if (extra && extra != kAtRemoveDirectory) {
                return -kInvalid;
            }
            call = extra ? Syscall::RMDIR : Syscall::UNLINK;
        }
    }

    char path[64];
    if (const int error = ImportPath(address, path, directory, call)) {
        return error;
    }
    if (call == Syscall::RENAMEAT) {
        char target[64];
        bool trailing = false;
        if (const int error = ImportPath(flags, target, static_cast<int>(extra), call, &trailing)) {
            return error;
        }
        return RenameRamNode(path + 1, target + 1, trailing);
    }
    if (call == Syscall::CHDIR) {
        return ChangeDirectory(WorkingDirectory(), path);
    }
    if (call == Syscall::STAT) {
#if defined(MINIOS_MEDIA)
        if (MediaPath(path)) {
            MediaEntry entry{};
            if (const int error = LookupMedia(path, entry)) {
                return error;
            }
            return PublishStatus(flags, MediaInfo(entry));
        }
#endif
        VfsNode node{};
        if (const int error = OpenVfs(path, kReadOnly, node)) {
            return error;
        }
        const auto info = DescribeNode(node);
        if (node.close_) {
            node.close_(node.object_);
        }
        return PublishStatus(flags, info);
    }
#if MINIOS_MODULE_tmpfs
    if (call == Syscall::MOUNT || call == Syscall::UMOUNT || call == Syscall::MKDIR ||
        call == Syscall::RMDIR) {
        if (call == Syscall::MOUNT) {
            constexpr char kType[] = "tmpfs";
            if (!UserRange(flags, sizeof(kType))) {
                return -kFault;
            }
            for (unsigned i = 0; i < sizeof(kType); ++i) {
                if (*Alias(flags + i) != kType[i]) {
                    return -kNoDevice;
                }
            }
        } else if (call == Syscall::UMOUNT && flags) {
            return -kUnsupported;
        }
        return TemporaryDirectory(call, path, flags);
    }
#endif
    if (call == Syscall::RMDIR || call == Syscall::MKDIR) {
        return -kNotImplemented;
    }
    if (call == Syscall::UNLINK) {
        return UnlinkVfs(path);
    }

    if (call == Syscall::TRUNCATE) {
        if (static_cast<intptr_t>(flags) < 0) {
            return -kInvalid;
        }
#if defined(MINIOS_MEDIA)
        if (MediaPath(path)) {
            return -kUnsupported;
        }
#endif
        VfsNode node{};
        if (const int error = OpenVfs(path, kWriteOnly, node)) {
            return error;
        }
        const int result = node.resize_ ? node.resize_(node.object_, flags) : -kReadOnlyFs;
        if (node.close_) {
            node.close_(node.object_);
        }
        return result;
    }

    const unsigned fd = g_files->Find(0, false);
    if (fd >= kDefaultDescriptors) {
        return -kFileLimit;
    }
#if defined(MINIOS_MEDIA)
    if (MediaPath(path)) {
        MediaFile* disk = nullptr;
        if (const int error = OpenMedia(path, flags, disk)) {
            return error;
        }
        if (!g_files->Install(fd, *disk, InheritanceFlags(flags))) {
            disk->release_(*disk);
            return -kNoMemory;
        }
        return fd;
    }
#endif
    return OpenHandle(fd, flags, [&](VfsNode& node) { return OpenVfs(path, flags, node, extra); });
}

/**
 * @brief Copies an unaligned ABI object from possibly discontiguous user pages.
 * @tparam T Trivially copyable native record.
 * @param address Caller address.
 * @param value Receives the validated object.
 * @return True if all bytes are readable.
 */
template <typename T>
[[nodiscard]] bool ImportObject(uintptr_t address, T& value) noexcept {
    if (!UserRange(address, sizeof(value))) {
        return false;
    }
    auto* data = reinterpret_cast<unsigned char*>(&value);
    for (size_t i = 0; i < sizeof(value); ++i) {
        data[i] = *Alias(address + i);
    }
    return true;
}

/**
 * @brief Places one vector and its strings in the final page of the new stack.
 * @param source Optional user vector in the old image.
 * @param address Virtual address of the destination pointer array.
 * @param storage Zeroed kernel alias of the destination.
 * @param count Receives the number of entries before the null sentinel.
 * @return Zero or a negative address or size error.
 */
[[nodiscard]] int StageStrings(
    uintptr_t      source,
    uintptr_t      address,
    unsigned char* storage,
    unsigned&      count) noexcept {
    count = 0;
    if (!source) {
        return 0;
    }
    for (; count <= kStartupStrings; ++count) {
        uintptr_t string = 0;
        if (!ImportObject(source + count * sizeof(uintptr_t), string)) {
            return -kFault;
        }
        if (!string) {
            return 0;
        }
        if (count == kStartupStrings) {
            return -kArgsTooBig;
        }

        const size_t    offset  = (kStartupStrings + 1) * sizeof(uintptr_t) + count * kStartupBytes;
        const uintptr_t pointer = address + offset;
        __builtin_memcpy(storage + count * sizeof(pointer), &pointer, sizeof(pointer));
        for (size_t i = 0; i < kStartupBytes; ++i) {
            if (!UserRange(string + i, 1)) {
                return -kFault;
            }
            storage[offset + i] = *Alias(string + i);
            if (!storage[offset + i]) {
                break;
            }
            if (i + 1 == kStartupBytes) {
                return -kArgsTooBig;
            }
        }
    }
    return -kArgsTooBig;
}

/**
 * @brief Stages executable mappings and native argc, argv and envp without publishing them.
 * @param frame Receives the new register set only after successful validation.
 * @param path Program path in the current address space.
 * @param arguments Optional caller argument vector.
 * @param environment Optional caller environment.
 * @return Positive lookup error, negative setup error or zero.
 */
[[nodiscard]] int StageProgram(
    uintptr_t* frame,
    uintptr_t  path,
    uintptr_t  arguments,
    uintptr_t  environment) noexcept {
    char resolved[64]{};
    if (const int error = ImportPath(path, resolved, kAtCurrentDirectory, Syscall::EXECVE)) {
        return -error;
    }
    if (resolved[0] != '/' || resolved[1] != 'b' || resolved[2] != 'i' || resolved[3] != 'n' ||
        resolved[4] != '/') {
        VfsNode node{};
        if (const int error = OpenVfs(resolved, kReadOnly, node)) {
            return -error;
        }
        ReleaseDirectory(node);
        return kAccess;
    }
    const int index = FindRomFile(resolved + 5);
    if (index < 0) {
        return kNoEntry;
    }
    const auto& file = *GetRomFile(index);
    if (!file.executable_) {
        return kAccess;
    }
    if (file.compat_abi_) {
        return kExecFormat;
    }
    uintptr_t entry = 0;
    if (const int error = LoadProgram(file, false, entry)) {
        return error;
    }

    /*
     * Keep both pointer arrays aligned and leave room below them for the
     * native return slot and register spill area on stack-argument targets.
     */
    constexpr size_t kVectorBytes =
        ((kStartupStrings + 1) * sizeof(uintptr_t) + kStartupStrings * kStartupBytes + 15) &
        ~size_t{15};
    static_assert(2 * kVectorBytes + 32 < kForegroundPageBytes);
    constexpr uintptr_t kTop =
        kForegroundBase + kForegroundPageCount * kForegroundPageBytes - 2 * kVectorBytes;
    auto*    alias = reinterpret_cast<unsigned char*>(g_staged.frames_[kForegroundPageCount - 1]) +
                     kForegroundPageBytes - 2 * kVectorBytes;
    unsigned argc  = 0;
    unsigned envc  = 0;
    if (const int error = StageStrings(arguments, kTop, alias, argc)) {
        return error;
    }
    if (const int error =
            StageStrings(environment, kTop + kVectorBytes, alias + kVectorBytes, envc)) {
        return error;
    }
    __builtin_memset(frame, 0, sizeof(uintptr_t) * ForegroundFrame::kWords);
    ForegroundFrame::Initialize(frame, entry, argc, kTop, alias);
    ForegroundFrame::SetVectors(frame, kTop, kTop + kVectorBytes, alias);
    return 0;
}

/**
 * @brief Applies close-on-exec after all failure points and ordered file actions.
 * @param files Descriptor space of the incoming executable.
 */
void CloseOnExec(DescriptorTable& files) noexcept {
    for (unsigned fd = files.Find(0, true); fd < kDescriptorCount; fd = files.Find(fd + 1, true)) {
        if (files[fd].Flags() & kCloseOnExec) {
            files.Reset(fd);
        }
    }
}

/**
 * @brief Replaces a foreground process without modifying its old frame on failure.
 * @param frame Live trap frame.
 * @param path Executable pathname.
 * @param arguments Argument vector.
 * @param environment Environment vector.
 * @return Zero to resume at the new entry or a negative errno.
 */
[[nodiscard]] int ReplaceProgram(
    uintptr_t* frame,
    uintptr_t  path,
    uintptr_t  arguments,
    uintptr_t  environment) noexcept {
#if defined(MINIOS_FOREGROUND_SMP)
    DrainPeers();
#endif
    if (const int error = StageProgram(frame, path, arguments, environment)) {
        ReleaseImage(g_staged);
        return error > 0 ? -error : error;
    }

    if (!g_private) {
        /*
         * The caller may have been a worker. Its live trap frame is outside
         * the old stacks, so promote it to the permanent process anchor.
         * Direct child contexts survive replacement of the parent image.
         */
        const unsigned priority = g_current->priority_;
        g_current               = &g_main;
        while (g_main.next_ != &g_main && !g_main.next_->process_) {
            Reap(*g_main.next_);
        }
        auto* next = g_main.next_;
        SetPriority(g_main, 0);
        g_main       = {};
        g_main.next_ = next;
        g_main.id_   = 1;
        SetPriority(g_main, priority);
        g_detachedExit = false;
    }
    CloseOnExec(*g_files);
    g_current->cancel_entry_    = 0;
    g_current->cancel_disabled_ = false;
    g_current->cancel_async_    = false;
    g_current->detached_        = false;
    CommitImage();
    return 0;
}

/**
 * @brief Applies one action to an unpublished child table in the caller's address space.
 * @param address Caller address of the action.
 * @return Zero or a negative descriptor or path error.
 */
[[nodiscard]] int ApplyAction(uintptr_t address) noexcept {
    MiniOSSpawnAction action{};
    if (!ImportObject(address, action)) {
        return -kFault;
    }
    const unsigned fd     = action.fd_;
    const unsigned target = action.target_;
    if (action.operation_ == MINIOS_SPAWN_CLOSE) {
        if (fd >= kDefaultDescriptors) {
            return -kBadDescriptor;
        }
        if (g_files->Contains(fd)) {
            g_files->Reset(fd);
        }
        return 0;
    }
    if (target >= kDefaultDescriptors) {
        return -kBadDescriptor;
    }
    if (action.operation_ == MINIOS_SPAWN_DUP2) {
        if (!g_files->Contains(fd)) {
            return -kBadDescriptor;
        }
        if (target == fd) {
            auto& slot = (*g_files)[fd];
            slot.SetFlags(slot.Flags() & ~kCloseOnExec);
            return 0;
        }
        const auto result =
            MiniOSForegroundSyscall(static_cast<uintptr_t>(Syscall::DUP2), fd, target, 0);
        return result < 0 ? static_cast<int>(result) : 0;
    }
    if (action.operation_ != MINIOS_SPAWN_OPEN) {
        return -kInvalid;
    }
    if (g_files->Contains(target)) {
        g_files->Reset(target);
    }
    const int opened = PathOperation(
        Syscall::OPEN, address + offsetof(MiniOSSpawnAction, path_), action.flags_, action.mode_);
    if (opened < 0 || static_cast<unsigned>(opened) == target) {
        return opened < 0 ? opened : 0;
    }
    const auto result =
        MiniOSForegroundSyscall(static_cast<uintptr_t>(Syscall::DUP2), opened, target, 0);
    g_files->Reset(opened);
    return result < 0 ? static_cast<int>(result) : 0;
}

/**
 * @brief Runs descriptor actions in insertion order with no change to the parent's slots.
 * @param files Child table after fork exclusions.
 * @param address Optional caller action container.
 * @return Zero or a negative setup error.
 */
[[nodiscard]] int SpawnActions(DescriptorTable& files, uintptr_t address) noexcept {
    unsigned count = 0;
    if (address && !ImportObject(address, count)) {
        return -kFault;
    }
    if (count > MINIOS_SPAWN_ACTION_LIMIT) {
        return -kInvalid;
    }
    auto* original = g_files;
    g_files        = &files;
    int result     = 0;
    for (unsigned i = 0; i < count; ++i) {
        result = ApplyAction(
            address + offsetof(MiniOSSpawnActions, values_) + i * sizeof(MiniOSSpawnAction));
        if (result < 0) {
            break;
        }
    }
    g_files = original;
    return result < 0 ? result : 0;
}

/**
 * @brief Constructs a direct child without copying the outgoing executable.
 * @param output Optional writable PID output in the parent.
 * @param path Candidate pathname.
 * @param address Launch request in the parent.
 * @return Zero, positive lookup error for PATH search, or negative setup error.
 */
[[nodiscard]] int SpawnProgram(uintptr_t output, uintptr_t path, uintptr_t address) noexcept {
    ForegroundSpawn request{};
    if ((output && !UserRange(output, sizeof(int), true)) || !ImportObject(address, request)) {
        return -kFault;
    }
    unsigned priority = g_current->priority_;
    if (request.attributes_) {
        MiniOSSpawnAttributes attributes{};
        if (!ImportObject(request.attributes_, attributes)) {
            return -kFault;
        }
        if (attributes.flags_ & ~MINIOS_SPAWN_SCHED_FLAGS) {
            return -kUnsupported;
        }
        if (attributes.flags_ & MINIOS_SPAWN_SCHED_FLAGS) {
            const int policy = (attributes.flags_ & MINIOS_SPAWN_SET_SCHED_POLICY)
                                   ? attributes.sched_policy_
                                   : SchedulingPolicy(priority);
            if (!IsSchedulingPriority(policy, attributes.sched_priority_)) {
                return -kInvalid;
            }
            priority = attributes.sched_priority_;
        }
    }
    ForegroundThread* child = nullptr;
    if (const int error = PrepareChild(false, child)) {
        return error;
    }
    int error = StageProgram(child->frame_, path, request.arguments_, request.environment_);
    if (!error) {
        error = SpawnActions(child->process_->files_, request.actions_);
    }
    if (error) {
        ReleaseImage(g_staged);
        ReleaseChild(*child->process_);
        g_threads.Destroy(*child);
        return error;
    }
    CloseOnExec(child->process_->files_);
    child->process_->image_ = g_staged;
    g_staged                = {};
    const int pid           = static_cast<int>(PublishChild(child, priority));
    if (output) {
        for (size_t i = 0; i < sizeof(pid); ++i) {
            *Alias(output + i) = reinterpret_cast<const unsigned char*>(&pid)[i];
        }
    }
    return 0;
}

/**
 * @brief Applies descriptor-local flags and shared file status under the scheduler gate.
 * @param slot Occupied descriptor of the current process.
 * @param command Descriptor operation from the native ABI.
 * @param argument Flag mask or lowest acceptable duplicate number.
 * @return Operation result or a negative ABI error.
 */
int ControlDescriptor(Descriptor& slot, uintptr_t command, uintptr_t argument) noexcept {
    auto& file = *slot.Get();
    switch (command) {
    case kFcntlGetFd: return slot.Flags();
    case kFcntlSetFd:
        if (argument & ~uintptr_t{kCloseOnExec | kCloseOnFork}) {
            return -kInvalid;
        }
        slot.SetFlags(argument);
        return 0;
    case kFcntlGetFl: return file.status_;
    case kFcntlSetFl:
        file.status_ = (file.status_ & ~kMutableStatus) | (argument & kMutableStatus);
        return 0;
    case kFcntlDuplicate:
    case kFcntlDuplicateCloexec:
    case kFcntlDuplicateClofork: {
        if (argument >= kDefaultDescriptors) {
            return -kInvalid;
        }

        const unsigned target = g_files->Find(argument, false);
        if (target >= kDefaultDescriptors) {
            return -kFileLimit;
        }
        return g_files->Install(target, file, DuplicateFlags(command)) ? static_cast<int>(target)
                                                                       : -kNoMemory;
    }
    default: return -kInvalid;
    }
}

/**
 * @brief Copies checked user ranges through supervisor aliases, including across pages.
 */
intptr_t
Transfer(Handle& file, Syscall call, uintptr_t address, size_t count, intptr_t position) noexcept {
    const bool     write      = call == Syscall::WRITE || call == Syscall::PWRITE;
    const bool     positioned = call == Syscall::PREAD || call == Syscall::PWRITE;
    const unsigned access     = file.status_ & kAccessMask;
    if ((write && access == kReadOnly) || (!write && access == kWriteOnly)) {
        return -kBadDescriptor;
    }

    if (position < 0) {
        return -kInvalid;
    }

    auto&        node   = file.node_;
    const size_t size   = node.size_(node.object_);
    size_t       offset = positioned                          ? static_cast<size_t>(position)
                          : write && (file.status_ & kAppend) ? size
                                                              : file.offset_;
    if (!write) {
        const size_t available = offset < size ? size - offset : 0;
        count                  = count < available ? count : available;
    } else if (!node.write_) {
        return -kReadOnlyFs;
    }
    if (!UserRange(address, count, !write)) {
        return -kFault;
    }
    size_t done = 0;
    while (done < count) {
        const size_t tail  = kForegroundPageBytes - (address + done) % kForegroundPageBytes;
        const size_t chunk = count - done < tail ? count - done : tail;
        auto*        bytes = Alias(address + done);
        if (write) {
            const intptr_t copied = node.write_(node.object_, offset, bytes, chunk);
            if (copied <= 0) {
                return done ? static_cast<intptr_t>(done) : copied;
            }
            offset += copied;
            done += copied;
        } else {
#if MINIOS_MODULE_named_memory
            if (IsForegroundMemory(node)) {
                ReadForegroundMemory(node, offset, bytes, chunk);
            } else
#endif
            {
                __builtin_memcpy(
                    bytes,
                    static_cast<const unsigned char*>(node.data_(node.object_)) + offset,
                    chunk);
            }
            offset += chunk;
            done += chunk;
        }
        if (!positioned) {
            file.offset_ = offset;
        }
    }
    return done;
}

/**
 * @brief Transfers an entire atomic write or parks the original trap for retry.
 * @param file Open pipe endpoint.
 * @param vectors Stable vector metadata for this attempt.
 * @param count Number of ranges.
 * @param length Total requested bytes.
 * @param reading True for a read into user memory.
 * @return Bytes transferred, zero for EOF or suspension, or a negative error.
 */
template <typename Ranges>
[[nodiscard]] intptr_t TransferChannel(
    OpenDescription& file,
    const Ranges&    vectors,
    unsigned         count,
    size_t           length,
    bool             reading) noexcept {
    if (reading != (file.kind_ == DescriptorKind::PIPE_READ)) {
        return -kBadDescriptor;
    }
    if (!length) {
        return 0;
    }
    auto& channel = *static_cast<ChannelEnd&>(file).channel_;
    if (!reading && !channel.reader_.references_) {
        return -kBrokenPipe;
    }
    if (reading && !channel.used_ && !channel.writer_.references_) {
        return 0;
    }
    constexpr size_t kCapacity = kForegroundPageBytes;
    const size_t     available = reading ? channel.used_ : kCapacity - channel.used_;
    if (!available || (!reading && length <= kCapacity && length > available)) {
        if (file.status_ & kOpenNonblock) {
            return -kAgain;
        }
        g_current->pending_    = true;
        g_current->channel_    = true;
        g_current->generation_ = g_channelGeneration;
        g_current->input_      = false;
        g_current->remaining_  = -1;
        return 0;
    }

    /*
     * Validate every touched range before copying any bytes or moving the head.
     */
    const size_t transfer = available < length ? available : length;
    size_t       left     = transfer;
    for (unsigned i = 0; i < count && left; ++i) {
        const size_t bytes = vectors[i].size_ < left ? vectors[i].size_ : left;
        if (bytes && !UserRange(vectors[i].address_, bytes, reading)) {
            return -kFault;
        }
        left -= bytes;
    }
    if (!channel.page_) {
        channel.page_ = ClaimKernelFrame();
        if (!channel.page_) {
            return -kNoMemory;
        }
    }

    size_t cursor = (channel.head_ + (reading ? 0 : channel.used_)) % kCapacity;
    left          = transfer;
    for (unsigned i = 0; i < count && left; ++i) {
        uintptr_t address = vectors[i].address_;
        size_t    bytes   = vectors[i].size_ < left ? vectors[i].size_ : left;
        left -= bytes;
        while (bytes) {
            const size_t userTail = kCapacity - address % kCapacity;
            size_t       chunk    = bytes < userTail ? bytes : userTail;
            if (chunk > kCapacity - cursor) {
                chunk = kCapacity - cursor;
            }
            auto* storage = reinterpret_cast<unsigned char*>(channel.page_) + cursor;
            if (reading) {
                __builtin_memcpy(Alias(address), storage, chunk);
            } else {
                __builtin_memcpy(storage, Alias(address), chunk);
            }
            bytes -= chunk;
            address += chunk;
            cursor = (cursor + chunk) % kCapacity;
        }
    }
    if (reading) {
        channel.head_ = cursor;
        channel.used_ -= transfer;
    } else {
        channel.used_ += transfer;
    }
    ++g_channelGeneration;
    return transfer;
}

/**
 * @brief Snapshots all vector metadata under the foreground scheduler gate.
 * @param fd Validated descriptor index.
 * @param address User vector array.
 * @param count Number of entries before narrowing to the native limit.
 * @param reading True for scatter input, false for gathered output.
 * @return Completed prefix or a negative error before the first byte.
 */
intptr_t TransferVectors(unsigned fd, uintptr_t address, uintptr_t count, bool reading) noexcept {
    if (!count || count > IoVectors::kLimit) {
        return -kInvalid;
    }
    if (!UserRange(address, count * sizeof(IoVector))) {
        return -kFault;
    }
    IoVectors  vectors;
    const auto copy = [](void* target, uintptr_t source, size_t length) {
        auto* bytes = static_cast<unsigned char*>(target);
        while (length) {
            const size_t tail  = kForegroundPageBytes - source % kForegroundPageBytes;
            const size_t chunk = tail < length ? tail : length;
            __builtin_memcpy(bytes, Alias(source), chunk);
            source += chunk;
            bytes += chunk;
            length -= chunk;
        }
        return true;
    };
    if (const int error = vectors.Capture(address, count, copy)) {
        return error;
    }

    size_t length = 0;
    for (unsigned index = 0; index < count; ++index) {
        if (vectors[index].size_ > INTPTR_MAX - length) {
            return -kInvalid;
        }
        length += vectors[index].size_;
    }

    auto& file = *(*g_files)[fd].Get();
    if (IsChannel(file)) {
        return TransferChannel(file, vectors, count, length, reading);
    }
    if ((file.status_ & kAccessMask) == (reading ? kWriteOnly : kReadOnly)) {
        return -kBadDescriptor;
    }
    const auto scalar = static_cast<uintptr_t>(reading ? Syscall::READ : Syscall::WRITE);
    intptr_t   done   = 0;
    for (unsigned index = 0; index < count; ++index) {
        const auto& span = vectors[index];
        if (!span.size_) {
            continue;
        }
        if (done && file.kind_ == DescriptorKind::CONSOLE_IN && !HasConsoleByte()) {
            break;
        }
        const auto result = MiniOSForegroundSyscall(scalar, fd, span.address_, span.size_);
        if (result <= 0) {
            return done ? done : result;
        }
        done += result;
        if (static_cast<size_t>(result) < span.size_) {
            break;
        }
    }
    return done;
}

/**
 * @brief Implements position changes with signed overflow and negative-offset checks.
 */
intptr_t Seek(Handle& file, intptr_t delta, uintptr_t origin) noexcept {
    if (file.node_.directory_ && (origin > 1 || (origin == 1 && delta != 0))) {
        return -kInvalid;
    }
    if (origin > 2) {
        return -kInvalid;
    }

    const intptr_t base = origin == 0   ? 0
                          : origin == 1 ? file.offset_
                                        : file.node_.size_(file.node_.object_);
    intptr_t       offset;
    if (__builtin_add_overflow(base, delta, &offset) || offset < 0) {
        return -kInvalid;
    }

    file.offset_ = offset;
    return offset;
}

}  // namespace

#if MINIOS_MODULE_named_memory
/**
 * @brief Stops worker slices before changing live translations during a resize.
 * @return Active image whose translations are installed on the primary processor.
 */
ForegroundImage& QuiesceForegroundMemory() noexcept {
#if defined(MINIOS_FOREGROUND_SMP)
    DrainPeers();
#endif
    return *g_image;
}
#endif

/**
 * @brief Runs one native program with isolated memory and a foreground watchdog.
 * @param name NUL-terminated basename in the mounted system image.
 */
void RunForegroundProgram(const char* name) noexcept {
    const int index = FindRomFile(name);
    if (index < 0) {
        WriteText("user: executable not found\n");
        return;
    }

    const RomFile& file = *GetRomFile(static_cast<unsigned>(index));
    if (!file.executable_ || file.compat_abi_) {
        WriteText("user: unsupported executable\n");
        return;
    }
    if (!InitializeForeground()) {
        WriteText("user: CPU lacks required paging protection\n");
        return;
    }

    uintptr_t entry = 0;
    if (LoadProgram(file, true, entry)) {
        ResetUserMemory();
        WriteText("user: invalid ELF\n");
        return;
    }

    /*
     * Launching is synchronous on the boot CPU. The board timer bounds the user execution.
     */
    CommitImage();
    g_input.status_  = kReadOnly;
    g_output.status_ = kWriteOnly;
    if (!g_files->Install(0, g_input, 0) || !g_files->Install(1, g_output, 0) ||
        !g_files->Install(2, g_output, 0)) {
        ResetUserMemory();
        WriteText("user: descriptor initialization failed\n");
        return;
    }
    g_detachedExit = false;
    g_main         = {};
    g_main.next_   = &g_main;
    g_main.id_     = 1;
    g_current      = &g_main;
    g_nextId       = 2;
    g_ticks        = 0;
    g_ranked       = 0;
    RefreshForegroundClock();
    SynchronizeForegroundCode();
    static_cast<void>(ArmKernelAlarm(50));
    constexpr uintptr_t stack  = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const unsigned      status = MiniOSEnterForeground(entry, stack);
    DisarmForegroundTimer();
#if defined(MINIOS_FOREGROUND_SMP)
    static_cast<void>(CollectPeers(false));
#endif
    Activate(nullptr);
    g_current = &g_main;
    while (g_main.next_ != &g_main) {
        Reap(*g_main.next_);
    }
    for (unsigned fd = g_files->Find(0, true); fd < kDescriptorCount;
         fd          = g_files->Find(fd + 1, true)) {
        g_files->Reset(fd);
    }
    ReleaseDirectory(g_workingDirectory);
    ResetUserMemory();
    WriteText("user: status ");
    WriteNumber(status);
    WriteCharacter('\n');
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Handles immediate file operations and records deferred console waits.
 * @param number Syscall selector in the accumulator.
 * @param first First argument, including console descriptor or exit status.
 * @param second User buffer for write.
 * @param third Byte count for write.
 * @return Bytes written or a negative ABI error.
 */
extern "C" intptr_t MiniOSForegroundSyscall(
    uintptr_t number,
    uintptr_t first,
    uintptr_t second,
    uintptr_t third) noexcept {
    using namespace XOS::MiniOS::Detail;
    using namespace XOS::MiniOS::Abi;
    const auto call = static_cast<Syscall>(number);
    switch (call) {
#if MINIOS_MODULE_named_memory
    case Syscall::SHM_OPEN:   return NamedMemory(first, second, third, false);
    case Syscall::SHM_UNLINK: return NamedMemory(first, 0, 0, true);
#endif
    case Syscall::GETCWD: return CurrentPath(first, second);
    case Syscall::FCHDIR: {
        const char* name = nullptr;
        if (const int error = DirectoryName(first, name)) {
            return error;
        }
        return ChangeDirectory(WorkingDirectory(), name);
    }
    case Syscall::PIPE2: return OpenChannel(first, second);
    case Syscall::POLL:  return PollForeground(first, second, static_cast<int>(third));
#if MINIOS_MODULE_tmpfs
    case Syscall::MOUNT:
    case Syscall::UMOUNT:
    case Syscall::MKDIR:
    case Syscall::RMDIR:
#endif
    case Syscall::CHDIR:
    case Syscall::STAT:
    case Syscall::FSTATAT:
    case Syscall::OPENAT:
    case Syscall::MKDIRAT:
    case Syscall::RENAMEAT:
    case Syscall::UNLINKAT:
    case Syscall::TRUNCATE:
    case Syscall::OPEN:
    case Syscall::UNLINK:    return PathOperation(call, first, second, third);
    case Syscall::FSTAT:
    case Syscall::READV:
    case Syscall::WRITEV:
    case Syscall::FTRUNCATE:
    case Syscall::FSYNC:
    case Syscall::FCNTL:
    case Syscall::DUP:
    case Syscall::DUP2:
    case Syscall::CLOSE:
    case Syscall::READDIR:
    case Syscall::LSEEK:
    case Syscall::PREAD:
    case Syscall::PWRITE:
    case Syscall::READ:
    case Syscall::WRITE:     break;
    default:                 return -kNotImplemented;
    }
    if (!g_files->Contains(first)) {
        return -kBadDescriptor;
    }

    if (call == Syscall::FCNTL) {
        return ControlDescriptor((*g_files)[first], second, third);
    }

    auto& file = *(*g_files)[first].Get();
    if (call == Syscall::FSTAT) {
        return DescriptorStatus(file, second);
    }
    if (call == Syscall::READDIR) {
        return file.kind_ == DescriptorKind::FILE
                   ? ReadDirectory(static_cast<Handle&>(file), second)
                   : -kNotDirectory;
    }
    if (file.kind_ == DescriptorKind::FILE && static_cast<Handle&>(file).node_.directory_ &&
        (call == Syscall::READ || call == Syscall::PREAD || call == Syscall::READV)) {
        return -kIsDirectory;
    }
    if (call == Syscall::READV || call == Syscall::WRITEV) {
        return TransferVectors(first, second, third, call == Syscall::READV);
    }
    if (call == Syscall::FTRUNCATE) {
        if (static_cast<intptr_t>(second) < 0 || (file.status_ & kAccessMask) == kReadOnly) {
            return -kInvalid;
        }
        if (file.kind_ != DescriptorKind::FILE) {
            return file.kind_ == DescriptorKind::MEDIA ? -kUnsupported : -kInvalid;
        }
        const auto& node = static_cast<Handle&>(file).node_;
        return node.resize_ ? node.resize_(node.object_, second) : -kReadOnlyFs;
    }
    if (call == Syscall::CLOSE) {
        g_files->Reset(first);
        return 0;
    }
    if (call == Syscall::DUP || call == Syscall::DUP2) {
        const uintptr_t target = call == Syscall::DUP ? g_files->Find(0, false) : second;
        if (target >= kDefaultDescriptors) {
            return call == Syscall::DUP ? -kFileLimit : -kBadDescriptor;
        }
        if (target != first) {
            if (g_files->Contains(target)) {
                g_files->Reset(target, &file);
            } else if (!g_files->Install(target, file, 0)) {
                return -kNoMemory;
            }
        }
        return target;
    }

    if (IsChannel(file) && (call == Syscall::READ || call == Syscall::WRITE)) {
        const IoVector range[] = {
            {second, third}
        };
        return TransferChannel(file, range, 1, third, call == Syscall::READ);
    }
    const bool   positioned = call == Syscall::PREAD || call == Syscall::PWRITE;
    PositionedIo request{third, 0};
    if (positioned) {
        if (file.kind_ != DescriptorKind::FILE && file.kind_ != DescriptorKind::MEDIA) {
            return -kIllegalSeek;
        }
        if (!UserRange(third, sizeof(request))) {
            return -kFault;
        }
        auto* bytes = reinterpret_cast<unsigned char*>(&request);
        for (size_t i = 0; i < sizeof(request); ++i) {
            bytes[i] = *Alias(third + i);
        }
    }
#if defined(MINIOS_MEDIA)
    if (file.kind_ == DescriptorKind::MEDIA) {
        auto& disk = static_cast<MediaFile&>(file);
        if (!positioned && call != Syscall::READ && call != Syscall::WRITE) {
            return ControlMedia(disk, call, second, third);
        }
        const auto copy = [&](size_t offset, uint8_t* buffer, unsigned bytes, bool input) {
            uintptr_t address;
            if (__builtin_add_overflow(second, offset, &address) ||
                !UserRange(address, bytes, !input)) {
                return false;
            }
            for (unsigned i = 0; i < bytes; ++i) {
                if (input) {
                    buffer[i] = *Alias(address + i);
                } else {
                    *Alias(address + i) = buffer[i];
                }
            }
            return true;
        };
        return TransferMedia(disk, call, request.count_, request.offset_, copy);
    }
#endif
    if (call == Syscall::FSYNC) {
        return file.kind_ == DescriptorKind::FILE ? 0 : -kInvalid;
    }
    if (call == Syscall::LSEEK) {
        return file.kind_ == DescriptorKind::FILE ? Seek(static_cast<Handle&>(file), second, third)
                                                  : -kIllegalSeek;
    }
    if (file.kind_ == DescriptorKind::FILE) {
        return Transfer(static_cast<Handle&>(file), call, second, request.count_, request.offset_);
    }
    if (file.kind_ == DescriptorKind::CONSOLE_IN && call == Syscall::READ) {
        if (!UserRange(second, third, true)) {
            return -kFault;
        }
        if (!third) {
            return 0;
        }
        if (!HasConsoleByte()) {
            if (file.status_ & kOpenNonblock) {
                return -kAgain;
            }
            if (g_ticks) {
                g_current->pending_   = true;
                g_current->input_     = true;
                g_current->remaining_ = -1;
                return 0;
            }
            WaitForeground(true, -1);
        }
        size_t count = 0;
        do {
            *Alias(second + count++) = ReadByte();
        } while (count < third && HasConsoleByte());
        return count;
    }
    if (file.kind_ != DescriptorKind::CONSOLE_OUT || call != Syscall::WRITE) {
        return -kBadDescriptor;
    }
    if (!UserRange(second, third)) {
        return -kFault;
    }

    const size_t count = third < kMaximumConsoleWrite ? third : kMaximumConsoleWrite;
    for (size_t i = 0; i < count; ++i) {
        WriteCharacter(*Alias(second + i));
    }
    return count;
}

/**
 * @brief Dispatches native traps with interrupts masked, rotating only at safe boundaries.
 * @param frame Integer context. A fault replaces the first word with the data address or zero.
 * @param tick Zero for syscalls, one for timer ticks and two for user faults.
 */
static void HandleForegroundTrap(uintptr_t* frame, unsigned tick) noexcept {
    using namespace XOS::MiniOS::Detail;
    using namespace XOS::MiniOS::Detail::ForegroundFrame;
    using namespace XOS::MiniOS::Abi;
    if (tick == 2) {
        const unsigned signal = ForegroundFaultSignal(frame[0]);
        if (!g_private) {
            MiniOSLeaveForeground(128 + signal);
        }
        g_current->value_  = signal;
        g_current->exited_ = true;
        Rotate(frame);
        return;
    }
    if (tick) {
        if (!g_ticks || !--g_ticks) {
            MiniOSLeaveForeground(124);
        }
        AdvanceWaits();
        Rotate(frame);
        static_cast<void>(ArmKernelAlarm(1));
        return;
    }

    const auto call   = static_cast<Syscall>(frame[kNumber]);
    const auto first  = frame[kFirst];
    const auto second = frame[kSecond];
    const auto third  = frame[kThird];
    auto&      result = frame[kResult];
    if (g_current->cancel_entry_ && !g_current->cancel_disabled_ &&
        CancellationPoint(call, second)) {
        DeliverCancellation(*g_current, frame);
        return;
    }
    switch (call) {
    case Syscall::SCHED_GETSCHEDULER:
    case Syscall::SCHED_SETSCHEDULER:
    case Syscall::SCHED_SETPARAM:
    case Syscall::SCHED_GETPARAM:
    case Syscall::SCHED_GET_PRIORITY_MAX:
    case Syscall::SCHED_GET_PRIORITY_MIN:
    case Syscall::SCHED_RR_GET_INTERVAL:  {
        bool reschedule = false;
        result          = ScheduleControl(call, first, second, third, reschedule);
        if (!reschedule) {
            return;
        }
        break;
    }
    case Syscall::THREAD_CANCEL: result = ChangeCancellation(frame, first, second, third); return;
    case Syscall::EXECVE:        {
        if (const int error = ReplaceProgram(frame, first, second, third)) {
            result = error;
        }
        return;
    }
    case Syscall::MLOCK:
    case Syscall::MUNLOCK:
    case Syscall::MSYNC:           result = ManageResidentPages(call, first, second, third); return;
    case Syscall::MMAP:
    case Syscall::MUNMAP:
    case Syscall::MPROTECT:        result = ChangeMapping(call, first, second, third); return;
    case Syscall::SPAWN_CANDIDATE: result = SpawnProgram(first, second, third); return;
    case Syscall::GETPPID:         result = g_private ? 1 : 0; return;
    case Syscall::GETPID:          result = g_private ? g_current->id_ : 1; return;
    case Syscall::FORK:            result = Fork(frame); return;
    case Syscall::WAITPID:
        result = WaitChild(first, second, third);
        if (!g_current->waiting_) {
            return;
        }
        break;
    case Syscall::EXIT_PROCESS:
        if (!g_private) {
            MiniOSLeaveForeground(first & 255);
        }
        g_current->value_  = (first & 255) << 8;
        g_current->exited_ = true;
        break;
    case Syscall::CPU_COUNT:
#if defined(MINIOS_FOREGROUND_SMP)
        result = ForegroundCpuCount();
#else
        result = 1;
#endif
        return;
    case Syscall::GETTID:        result = g_current->id_; return;
    case Syscall::CREATE_THREAD: result = Spawn(first, second, third, false); return;
    case Syscall::CREATE_FOREGROUND_THREAD:
        result = Spawn(first, second, third, true);
        if (result || g_current->next_->priority_ <= g_current->priority_) {
            return;
        }
        break;
    case Syscall::DETACH_THREAD: result = Detach(first); return;
    case Syscall::EXIT_THREAD:
        g_current->exited_ = true;
        g_current->value_  = g_private ? 0 : first;
        g_detachedExit |= g_current->detached_;
        break;
    case Syscall::CLOCK_GETTIME:
    case Syscall::CLOCK_GETRES:  {
        const bool resolution = call == Syscall::CLOCK_GETRES;
        timespec   stamp{};
        const auto status = ForegroundTime(first, resolution, stamp);
        result            = status;
        if (status || (!second && resolution)) {
            return;
        }
        if (!UserRange(second, sizeof(stamp), true)) {
            result = -kFault;
            return;
        }
        const auto* bytes = reinterpret_cast<const unsigned char*>(&stamp);
        for (size_t i = 0; i < sizeof(stamp); ++i) {
            *Alias(second + i) = bytes[i];
        }
        return;
    }
    case Syscall::CLOCK_NANOSLEEP: {
        timespec request{};
        if (!UserRange(third, sizeof(request))) {
            result = -kFault;
            return;
        }
        auto* bytes = reinterpret_cast<unsigned char*>(&request);
        for (size_t i = 0; i < sizeof(request); ++i) {
            bytes[i] = *Alias(third + i);
        }
        result = ForegroundDeadline(first, second, request, g_current->deadline_);
        if (result || !g_current->deadline_) {
            return;
        }
        break;
    }
    case Syscall::FUTEX: {
        const bool cancellable = (second & kForegroundCancellable) != 0;
        const bool local       = (second & kFutexPrivate) != 0;
        const auto operation   = second & ~uintptr_t{kForegroundCancellable | kFutexPrivate};
        const bool timed       = (operation & ~uintptr_t{kFutexRealtime}) == kFutexWaitBitset;
        if (!timed && operation != kFutexWait && operation != kFutexWake) {
            result = -kNotImplemented;
            return;
        }
        if (first % alignof(uint32_t)) {
            result = -kInvalid;
            return;
        }
        if (!UserRange(first, sizeof(uint32_t))) {
            result = -kFault;
            return;
        }

        /*
         * The scheduler owner serializes registration and wake, including traps
         * forwarded by secondary CPUs. Recheck the value before leaving the run set.
         */
        const auto* shared =
            local ? nullptr : g_image->shared_[(first - kForegroundBase) / kForegroundPageBytes];
        const uint64_t identity = shared ? shared->identity_ : 0;
        if (timed || operation == kFutexWait) {
            ForegroundWait wait{};
            if (timed) {
                if (!UserRange(third, sizeof(wait))) {
                    result = -kFault;
                    return;
                }
                auto* bytes = reinterpret_cast<unsigned char*>(&wait);
                for (size_t i = 0; i < sizeof(wait); ++i) {
                    bytes[i] = *Alias(third + i);
                }
            }
            const uint32_t expected = timed ? wait.expected_ : static_cast<uint32_t>(third);
            const auto*    word     = reinterpret_cast<const uint32_t*>(Alias(first));
            if (__atomic_load_n(word, __ATOMIC_SEQ_CST) != expected) {
                result = -kAgain;
                return;
            }
            if (timed) {
                const auto clock  = operation & kFutexRealtime ? kClockRealtime : kClockMonotonic;
                const auto status = ForegroundDeadline(
                    clock,
                    kTimerAbsolute,
                    {wait.seconds_, wait.nanoseconds_},
                    g_current->deadline_);
                if (status || !g_current->deadline_) {
                    result = status ? status : -kTimedOut;
                    return;
                }
            }
            g_current->cancel_wait_     = cancellable;
            g_current->shared_identity_ = identity;
            g_current->word_            = first;
            result                      = 0;
            break;
        }

        /*
         * A priority change on a blocked thread takes effect without unlinking
         * and reinserting it. Broadcast remains a single pass.
         */
        bool preempt = false;
        result       = 0;
        while (result < third) {
            ForegroundThread* selected = nullptr;
            for (auto* peer = g_current->next_; peer != g_current; peer = peer->next_) {
                /*
                 * Process-private words use the original virtual address. For
                 * shared words only the mapping identity and page offset matter.
                 */
                if (!peer->word_ || peer->shared_identity_ != identity ||
                    (identity ? (peer->word_ % kForegroundPageBytes != first % kForegroundPageBytes)
                              : (peer->process_ != g_current->process_ || peer->word_ != first)) ||
                    (peer->deadline_ && ForegroundNow() >= peer->deadline_)) {
                    continue;
                }
                if (g_ranked && third != INT32_MAX) {
                    if (!selected || peer->priority_ > selected->priority_) {
                        selected = peer;
                    }
                    continue;
                }
                preempt |= peer->priority_ > g_current->priority_;
                peer->deadline_ = 0;
                peer->word_     = 0;
                if (++result == third) {
                    break;
                }
            }
            if (!selected) {
                break;
            }
            preempt |= selected->priority_ > g_current->priority_;
            selected->deadline_ = 0;
            selected->word_     = 0;
            ++result;
        }
        if (!preempt) {
            return;
        }
        break;
    }
    case Syscall::JOIN_THREAD:
        result = Join(first, second);
        if (!g_current->waiting_) {
            return;
        }
        break;
    case Syscall::YIELD: result = 0; break;
    default:             {
        const auto value = MiniOSForegroundSyscall(frame[kNumber], first, second, third);
        if (!g_current->pending_) {
            result = value;
            return;
        }
        break;
    }
    }
    Rotate(frame, call == Syscall::YIELD);
}

/**
 * @brief Complete remote syscalls on the owner of the shared descriptor table.
 * @param frame Selected thread's live exception frame.
 * @param tick Trap reason supplied by the architecture entry shim.
 */
extern "C" void MiniOSForegroundGate(uintptr_t* frame, unsigned tick) noexcept {
    HandleForegroundTrap(frame, tick);
#if defined(MINIOS_FOREGROUND_SMP)
    using namespace XOS::MiniOS::Detail;
    while (g_current->deferred_) {
        g_current->deferred_ = false;
        HandleForegroundTrap(frame, 0);
    }
    DispatchPeers();
#endif
}
