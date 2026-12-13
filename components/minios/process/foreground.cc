/**
 * @file foreground.cc
 * @brief Shared user mappings, foreground lifetime and native syscall checks.
 */

#include "arch/foreground.h"
#if defined(MINIOS_FOREGROUND_SMP)
#include "arch/foreground-smp.h"
#endif
#include "process/foreground-process.h"
#if defined(__arm__)
#include "arch/arm-common/foreground-frame.h"
#elif defined(__mips__)
#include "arch/mips-common/foreground-frame.h"
#else
#include "arch/pc-common/foreground-frame.h"
#endif

#include "abi/file.h"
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
constinit bool                                g_present[kForegroundPageCount]{};
constinit bool                                g_writable[kForegroundPageCount]{};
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
 * @brief Unmaps every page from the outgoing image before loading another.
 */
void ResetUserMemory() noexcept {
    for (unsigned page = 0; page < kForegroundPageCount; ++page) {
        if (g_present[page]) {
            SetForegroundPage(page, 0, false, false);
            g_present[page] = false;
        }
    }
}

/**
 * @brief Clears and maps the backing frame allocated to a user page.
 * @param page Index within the user window.
 * @param writable True for a writable data page.
 * @param executable True for an executable code page.
 */
void MapUserPage(unsigned page, bool writable, bool executable) noexcept {
    __builtin_memset(g_frames[page], 0, kForegroundPageBytes);
    SetForegroundPage(page, reinterpret_cast<uintptr_t>(g_frames[page]), writable, executable);
    g_present[page]  = true;
    g_writable[page] = writable;
}

/**
 * @brief Loads one checked, nonoverlapping ELF segment into the user window.
 * @param segment Record produced by the shared ELF decoder.
 * @param bytes Borrowed executable bytes.
 * @return True after the segment is fully installed.
 */
bool LoadSegment(const ElfSegment& segment, const unsigned char* bytes) noexcept {
    const bool      executable = segment.flags_ == 5;
    const uintptr_t start      = executable ? kForegroundBase : kForegroundCodeEnd;
    const uintptr_t end =
        executable ? kForegroundCodeEnd
                   : kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    if (segment.flags_ < 4 || segment.flags_ > 6 || segment.address_ < start ||
        segment.address_ >= end || segment.memory_ > end - segment.address_ ||
        segment.address_ % kForegroundPageBytes != segment.offset_ % kForegroundPageBytes) {
        return false;
    }

    const uintptr_t offset = segment.address_ - kForegroundBase;
    const unsigned  first  = offset / kForegroundPageBytes;
    const unsigned  last   = (offset + segment.memory_ - 1) / kForegroundPageBytes;
    for (unsigned page = first; page <= last; ++page) {
        if (g_present[page]) {
            return false;
        }
        MapUserPage(page, segment.flags_ == 6, executable);
    }

    /*
     * Write through supervisor aliases so the user code remains read-only.
     */
    for (size_t copied = 0; copied < segment.bytes_;) {
        const uintptr_t current   = offset + copied;
        const size_t    inPage    = current % kForegroundPageBytes;
        const size_t    available = kForegroundPageBytes - inPage;
        const size_t    remaining = segment.bytes_ - copied;
        const size_t    count     = available < remaining ? available : remaining;
        __builtin_memcpy(
            g_frames[current / kForegroundPageBytes] + inPage,
            bytes + segment.offset_ + copied,
            count);
        copied += count;
    }
    return true;
}

/**
 * @brief Validates and maps the executable and its guard-separated user stack.
 * @param file Executable entry from the immutable system directory.
 * @return User instruction pointer, or zero for rejected input.
 */
uintptr_t LoadProgram(const RomFile& file) noexcept {
    constexpr bool wide = sizeof(uintptr_t) == 8;
    ElfReader      elf{};
    if (!elf.Open(
            file.bytes_,
            file.Size(),
            MINIOS_USER_MACHINE,
            wide,
            __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) ||
        elf.count_ > 8) {
        return 0;
    }
    uintptr_t codeEntry = elf.entry_;
#if defined(__arm__)
    codeEntry &= ~uintptr_t{1};
#endif
    bool foundEntry = false;
    for (size_t index = 0; index < elf.count_; ++index) {
        ElfSegment segment{};
        if (!elf.Read(index, segment) || segment.type_ == 2 || segment.type_ == 3) {
            return 0;
        }
        if (segment.type_ != 1 || segment.memory_ == 0) {
            continue;
        }
        if (!LoadSegment(segment, file.bytes_)) {
            return 0;
        }
        foundEntry |= segment.flags_ == 5 && codeEntry >= segment.address_ &&
                      codeEntry - segment.address_ < segment.memory_;
    }
    if (!foundEntry) {
        return 0;
    }
    for (unsigned page = kForegroundStackFirstPage; page < kForegroundPageCount; ++page) {
        MapUserPage(page, true, false);
    }
    return elf.entry_;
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
        if (!g_present[page] || (write && !g_writable[page])) {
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
    if (g_private) {
        const auto page = g_private->frames_[offset / kForegroundPageBytes];
        if (page) {
            return reinterpret_cast<unsigned char*>(page) + offset % kForegroundPageBytes;
        }
    }
    return &g_frames[offset / kForegroundPageBytes][offset % kForegroundPageBytes];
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
 * @brief Only the initial thread needs storage before a program creates peers.
 */
constinit bool                               g_detachedExit = false;
constinit ForegroundThread                   g_main{};
constinit ForegroundThread*                  g_current = &g_main;
constinit KernelObjectPool<ForegroundThread> g_threads;
constinit unsigned                           g_nextId = 2;
constinit unsigned                           g_ticks  = 0;

#if defined(MINIOS_FOREGROUND_SMP)

/*
 * Only the primary edits the run list. A worker borrows one complete user
 * frame until its timer, a fault or a syscall returns ownership.
 */
constinit ForegroundThread* g_running[kForegroundCpus]{};
constinit unsigned          g_nextWorker = 1;

/**
 * @brief Lend ready peers round-robin to idle CPUs in the same address space.
 */
void DispatchPeers() noexcept {
    if (g_private || g_main.next_ == &g_main || g_main.next_->process_) {
        return;
    }

    auto* peer = g_current->next_;
    for (unsigned n = 1; n < ForegroundCpuCount() && peer != g_current; ++n) {
        const unsigned cpu = g_nextWorker;
        if (++g_nextWorker == ForegroundCpuCount()) {
            g_nextWorker = 1;
        }
        if (g_running[cpu]) {
            continue;
        }
        while (peer != g_current) {
            auto* candidate = peer;
            peer            = peer->next_;
            if (candidate->waiting_ || candidate->exited_ || candidate->pending_ ||
                candidate->deferred_) {
                continue;
            }
            if (!candidate->running_) {
                candidate->running_ = true;
                g_running[cpu]      = candidate;
                DispatchForegroundSlice(cpu, candidate->frame_, candidate->id_);
                break;
            }
        }
    }
}

/**
 * @brief Wait for bounded slices before changing the run list or stack mappings.
 * @return False if any remote user thread faulted.
 */
bool DrainPeers() noexcept {
    bool valid = true;
    for (unsigned cpu = 1; cpu < ForegroundCpuCount(); ++cpu) {
        auto* peer = g_running[cpu];
        if (!peer) {
            continue;
        }

        const unsigned reason = FinishForegroundSlice(cpu);
        g_running[cpu]        = nullptr;
        peer->running_        = false;
        if (reason == 2) {
            valid = false;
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
    return valid;
}
#endif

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
    for (auto page : child.frames_) {
        if (page) {
            ReleaseKernelFrame(page);
        }
    }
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
    for (unsigned i = 0; i < kForegroundPageCount; ++i) {
        if (g_present[i] && g_writable[i]) {
            const uintptr_t page =
                child ? child->frames_[i] : reinterpret_cast<uintptr_t>(g_frames[i]);
            SetForegroundPage(i, page, true, false);
        }
    }
    g_private = child;
    g_files   = child ? &child->files_ : &g_table;
}

/**
 * @brief Forks the original single-threaded task with a private user stack and data.
 * @param frame Parent syscall return frame.
 * @return Positive child ID or a negative error after complete rollback.
 */
intptr_t Fork(const uintptr_t* frame) noexcept {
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
    for (unsigned i = 0; i < kForegroundPageCount; ++i) {
        if (g_present[i] && g_writable[i]) {
            const auto page = ClaimKernelFrame();
            if (!page) {
                ReleaseChild(*child);
                return -kNoMemory;
            }
            child->frames_[i] = page;
            __builtin_memcpy(reinterpret_cast<void*>(page), g_frames[i], kForegroundPageBytes);
        }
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
    thread->id_      = g_nextId++;
    for (unsigned i = 0; i < ForegroundFrame::kWords; ++i) {
        thread->frame_[i] = i == ForegroundFrame::kResult ? 0 : frame[i];
    }
    thread->next_ = g_main.next_;
    g_main.next_  = thread;
    if (!g_ticks) {
        g_ticks = 50;
        static_cast<void>(ArmKernelAlarm(1));
    }
    return thread->id_;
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
    if (child.process_) {
        ReleaseChild(*child.process_);
        g_threads.Destroy(child);
        return;
    }
    for (unsigned i = child.stack_; i < child.stack_ + 2; ++i) {
        SetForegroundPage(i, 0, false, false);
        g_present[i] = false;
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
    const auto bytes = native ? sizeof(unsigned long) : sizeof(unsigned);
    if (!UserRange(output, bytes, true) || entry >= kForegroundCodeEnd || !UserRange(entry, 1)) {
        return -kFault;
    }

    ForegroundStart payload{};
    if (native) {
        if (!UserRange(argument, sizeof(payload))) {
            return -kFault;
        }
        auto* destination = reinterpret_cast<unsigned char*>(&payload);
        for (size_t i = 0; i < sizeof(payload); ++i) {
            destination[i] = *Alias(argument + i);
        }
        if (payload.callback_ >= kForegroundCodeEnd || !UserRange(payload.callback_, 1)) {
            return -kFault;
        }
    }

    constexpr unsigned firstData = (kForegroundCodeEnd - kForegroundBase) / kForegroundPageBytes;
    unsigned           page      = kForegroundStackFirstPage - kForegroundStackStride;
    while (page > firstData && (g_present[page - 1] || g_present[page] || g_present[page + 1])) {
        page -= kForegroundStackStride;
    }
    if (page <= firstData || !g_nextId) {
        return -kAgain;
    }

    auto* thread = g_threads.Create();
    if (!thread) {
        return -kNoMemory;
    }
    MapUserPage(page, true, false);
    MapUserPage(page + 1, true, false);
    thread->id_     = g_nextId++;
    thread->stack_  = page;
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
        thread->detached_ = payload.detached_ != 0;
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
        if (!DrainPeers()) {
            MiniOSLeaveForeground(139);
        }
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
        if (!DrainPeers()) {
            MiniOSLeaveForeground(139);
        }
#endif
        return Collect(*child, output);
    }

    g_current->waiting_ = child;
    g_current->output_  = output;
    return 0;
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
        bool  timed = false;
        bool  input = false;
        auto* next  = g_current;
        do {
            next = next->next_;
            if (next->exited_ || (next->waiting_ && !next->waiting_->exited_)) {
                continue;
            }
            if (!next->pending_ || !next->remaining_ || (next->input_ && HasConsoleByte())) {
                return next;
            }
            timed |= next->remaining_ > 0;
            input |= next->input_;
        } while (next != g_current);
        if (!timed && !input) {
            MiniOSLeaveForeground(0);
        }
        DisarmForegroundTimer();
        if (timed) {
            SleepKernel(1);
            AdvanceWaits();
        } else {
            static_cast<void>(WaitKernelInput(-1));
        }
        static_cast<void>(ArmKernelAlarm(1));
    }
}

/**
 * @brief Rotates on timer expiry, yield, exit or a blocking join.
 * @param frame Complete live exception frame, replaced in place before return.
 */
void Rotate(uintptr_t* frame) noexcept {
#if defined(MINIOS_FOREGROUND_SMP)
    if (!DrainPeers()) {
        MiniOSLeaveForeground(139);
    }
#endif
    auto* previous = g_current;
    if (previous->exited_ && previous->process_ && g_main.any_) {
        g_main.waiting_ = previous;
    }
    auto* next = SelectPeer();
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
    /*
     * All remote slices have stopped and the current frame belongs to a live
     * peer. Detached stacks can now be unmapped, including the previous one.
     */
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

    if (next->pending_) {
        using namespace ForegroundFrame;
        next->pending_ = false;
        const auto count =
            frame[kNumber] == static_cast<uintptr_t>(Syscall::POLL) ? 0 : frame[kThird];
        frame[kResult] =
            MiniOSForegroundSyscall(frame[kNumber], frame[kFirst], frame[kSecond], count);
    }
    if (next->waiting_) {
        auto* child                     = next->waiting_;
        next->waiting_                  = nullptr;
        next->any_                      = false;
        frame[ForegroundFrame::kResult] = Collect(*child, next->output_);
    }
}

/**
 * @brief Samples an unaligned user pollfd array after validating the full writable range.
 * @param address Array in user memory, possibly spanning noncontiguous pages.
 * @param count Record count, bounded by the descriptor namespace.
 * @param input Whether one or more entries watch the console.
 * @return Ready count or a negative ABI error.
 */
intptr_t SampleForeground(uintptr_t address, uintptr_t count, bool& input) noexcept {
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
                const auto kind = (*g_files)[entry.fd_].Get()->kind_;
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
    static_cast<void>(ArmKernelAlarm(g_ticks ? 1 : 50));
    return received;
}

/**
 * @brief Resolves all aliases again after a UART interrupt, without consuming input.
 */
intptr_t PollForeground(uintptr_t address, uintptr_t count, int timeout) noexcept {
    bool           input = false;
    const intptr_t ready = SampleForeground(address, count, input);
    if (ready || !timeout) {
        return ready;
    }
    if (!input && timeout < 0) {
        /*
         * No signal source exists in the single foreground address space.
         */
        return -kUnsupported;
    }
    if (g_ticks) {
        g_current->pending_   = true;
        g_current->input_     = input;
        g_current->remaining_ = timeout > 0 && timeout < INT32_MAX ? timeout + 1 : timeout;
        return 0;
    }

    return WaitForeground(input, timeout) ? SampleForeground(address, count, input) : 0;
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
    info.mode_               = S_IFCHR | 0666;
    info.block_size_         = 1;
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

    const int result = OpenVfs(path, flags, file->node_, extra);
    if (result < 0) {
        g_files->Reset(fd);
        return result;
    }

    return fd;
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
            __builtin_memcpy(
                bytes, static_cast<const unsigned char*>(node.data_(node.object_)) + offset, chunk);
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

    const auto& file = *(*g_files)[fd].Get();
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

    const uintptr_t entry = LoadProgram(file);
    if (entry == 0) {
        ResetUserMemory();
        WriteText("user: invalid ELF\n");
        return;
    }

    /*
     * Launching is synchronous on the boot CPU. The board timer bounds the user execution.
     */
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
    SynchronizeForegroundCode();
    static_cast<void>(ArmKernelAlarm(50));
    constexpr uintptr_t stack  = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const unsigned      status = MiniOSEnterForeground(entry, stack);
    DisarmForegroundTimer();
#if defined(MINIOS_FOREGROUND_SMP)
    static_cast<void>(DrainPeers());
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
    case Syscall::GETCWD: return CurrentPath(first, second);
    case Syscall::FCHDIR: {
        const char* name = nullptr;
        if (const int error = DirectoryName(first, name)) {
            return error;
        }
        return ChangeDirectory(WorkingDirectory(), name);
    }
    case Syscall::POLL: return PollForeground(first, second, static_cast<int>(third));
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
 * @param frame Saved integer context including the user return PC and stack.
 * @param tick Zero for syscalls, one for timer ticks and two for user faults.
 */
static void HandleForegroundTrap(uintptr_t* frame, unsigned tick) noexcept {
    using namespace XOS::MiniOS::Detail;
    using namespace XOS::MiniOS::Detail::ForegroundFrame;
    using namespace XOS::MiniOS::Abi;
    if (tick == 2) {
        if (!g_private) {
            MiniOSLeaveForeground(139);
        }
        g_current->value_  = 11;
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
    switch (call) {
    case Syscall::GETPPID: result = g_private ? 1 : 0; return;
    case Syscall::GETPID:  result = g_private ? g_current->id_ : 1; return;
    case Syscall::FORK:    result = Fork(frame); return;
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
    case Syscall::GETTID:                   result = g_current->id_; return;
    case Syscall::CREATE_THREAD:            result = Spawn(first, second, third, false); return;
    case Syscall::CREATE_FOREGROUND_THREAD: result = Spawn(first, second, third, true); return;
    case Syscall::DETACH_THREAD:            result = Detach(first); return;
    case Syscall::EXIT_THREAD:
        g_current->exited_ = true;
        g_current->value_  = g_private ? 0 : first;
        g_detachedExit |= g_current->detached_;
        break;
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
    Rotate(frame);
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
