/**
 * @file process.cc
 * @brief AArch64 process creation, one-shot round-robin scheduling and syscall dispatch.
 */

#include "process/process.h"

#include "abi/file.h"
#include "abi/spawn-actions.h"
#include "abi/syscall.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/network-clock.h"
#include "arch/arm64/user-context.h"
#include "process/elf.h"
#include "process/pipe.h"
#include "process/startup.h"
#include "process/task.h"
#include "process/thread.h"
#include "kernel/console.h"
#include "kernel/text.h"
#include "arch/entry.h"
#include "arch/platform.h"
#include "drivers/virtio-net.h"
#include "drivers/virtio-block.h"
#include "fs/file-system.h"
#include "net/socket.h"
#include "net/ipv4.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// Fixed process/thread tables and guarded stack geometry. One slot spends two frames on stack.
constexpr unsigned kProcessCount = 6;
constexpr unsigned kThreadCount  = 16;
constexpr unsigned kStackPages   = 2;
constexpr unsigned kTimer        = 27;
constexpr int64_t  kBlocked      = -4096;

// Single CPU, kernel entry with IRQs masked, so table updates require no scheduler lock.
constinit Process      g_tasks[kProcessCount]{};
constinit Thread       g_threads[kThreadCount]{};
constinit AddressSpace g_exec_stage{};
constinit unsigned     g_nextPid       = 1;
constinit unsigned     g_nextTid       = 1;
constinit unsigned     g_current       = 0;
constinit unsigned     g_initialPid    = 0;
constinit unsigned     g_initialStatus = 0;
constinit unsigned     g_timerIrqs     = 0;
constinit bool         g_timerArmed    = false;

/**
 * @brief Turns off the virtual timer and deasserts its GIC interrupt line.
 */
void StopTimer() noexcept {
    asm volatile("msr cntv_ctl_el0, xzr; isb" ::: "memory");
    g_timerArmed = false;
}

/**
 * @brief Starts a one-shot ten-millisecond slice if there is another runnable thread.
 */
void ArmTimer() noexcept {
    if (g_timerArmed) {
        return;
    }
    for (unsigned index = 0; index < kThreadCount; ++index) {
        if (index == g_current || g_threads[index].state_ != ThreadState::RUNNABLE) {
            continue;
        }
        uint64_t frequency;
        asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
        asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                     :
                     : "r"(frequency / 100), "r"(1ull)
                     : "memory");
        g_timerArmed = true;
        return;
    }
}

/**
 * @brief Finds the next runnable thread, starting just after the saved cursor.
 * @return Its index, or kThreadCount when the run table is empty.
 */
unsigned FindRunnable() noexcept {
    for (unsigned offset = 1; offset <= kThreadCount; ++offset) {
        const unsigned index = (g_current + offset) % kThreadCount;
        if (g_threads[index].state_ == ThreadState::RUNNABLE) {
            return index;
        }
    }
    return kThreadCount;
}

/**
 * @brief Wakes threads blocked on the indicated resource class.
 * @param state Blocking state to clear.
 */
void Wake(ThreadState state) noexcept {
    for (Thread& thread : g_threads) {
        if (thread.state_ == state) {
            thread.state_ = ThreadState::RUNNABLE;
        }
    }
}

/**
 * @brief Returns the first mapped address of the stack dedicated to a thread slot.
 * @param index Thread-table index.
 * @return User stack base, with one unmapped guard page below it.
 */
uintptr_t StackBase(unsigned index) noexcept {
    return kUserEnd - kUserPage * ((kStackPages + 1) * index + kStackPages);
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
    for (unsigned index = 0; index < kThreadCount; ++index) {
        Thread& thread = g_threads[index];
        if (thread.state_ != ThreadState::FREE) {
            continue;
        }
        const uintptr_t stack = StackBase(index);
        if (!process.space_.Map(stack, kStackPages, MemoryAccess::READ_WRITE)) {
            return nullptr;
        }
        thread                      = {};
        thread.process_             = &process;
        thread.id_                  = g_nextTid++;
        thread.state_               = ThreadState::RUNNABLE;
        thread.frame_.pc_           = entry;
        thread.frame_.stack_        = stack + kStackPages * kUserPage;
        thread.frame_.tls_          = stack;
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
    const auto index = static_cast<unsigned>(&thread - g_threads);
    thread.process_->space_.Unmap(StackBase(index), kStackPages);
    thread.state_ = state;
}

/**
 * @brief Exits a process and releases all of its threads, pages and unreaped children.
 * @param process Exiting process.
 * @param status Encoded waitpid status.
 */
void ExitProcess(Process& process, unsigned status) noexcept {
    process.status_ = status;
    process.exited_ = true;
    CloseDescriptors(process);
    // Switch roots before releasing frames belonging to the outgoing translation table.
    ActivateKernelMemory();
    process.space_.Reset();

    for (Thread& thread : g_threads) {
        if (thread.state_ != ThreadState::FREE && thread.process_ == &process) {
            thread.state_ = ThreadState::FREE;
        }
    }
    for (Process& child : g_tasks) {
        if (child.id_ != 0 && child.parent_ == process.id_) {
            if (child.exited_) {
                child.id_ = 0;
            } else {
                child.parent_ = 0;
            }
        }
    }
    if (process.parent_ == 0) {
        if (process.id_ == g_initialPid) {
            g_initialStatus = status;
        }
        process.id_ = 0;
    }
    Wake(ThreadState::CHILD);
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
    space.Initialize();
    uintptr_t entry  = 0;
    const int loaded = LoadElf(space, executable.bytes_, executable.Size(), entry);
    if (loaded != 0) {
        space.Reset();
        return loaded;
    }
    const uintptr_t base = StackBase(slot);
    if (!space.Map(base, kStackPages, MemoryAccess::READ_WRITE)) {
        space.Reset();
        return -kNoMemory;
    }
    uintptr_t sp = base + kStackPages * kUserPage;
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
    frame.pc_           = entry;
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
    if (action.target_ < 0 || static_cast<unsigned>(action.target_) >= kDescriptorCount) {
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
 * @brief Creates an independent process with inherited descriptions and a new ELF image.
 * @param parent Parent process, or null for a kernel launch.
 * @param executable Resolved file to load.
 * @param startup Copied arguments and environment.
 * @param actions Optional descriptor actions, applied in order.
 * @return New PID or a negative error without a published child.
 */
int64_t Spawn(
    const Process*            parent,
    const RomFile&            executable,
    const Startup&            startup,
    const MiniOSSpawnActions* actions = nullptr) noexcept {
    unsigned slot = 0;
    while (slot < kThreadCount && g_threads[slot].state_ != ThreadState::FREE) {
        ++slot;
    }
    if (slot == kThreadCount) {
        return -kAgain;
    }
    for (Process& child : g_tasks) {
        if (child.id_ != 0) {
            continue;
        }
        Thread&   thread   = g_threads[slot];
        const int prepared = PrepareProgram(child.space_, thread.frame_, slot, executable, startup);
        if (prepared != 0) {
            return prepared;
        }

        child.working_directory_ = parent == nullptr ? 0 : parent->working_directory_;
        InitializeDescriptors(child, parent);
        if (actions != nullptr) {
            for (unsigned index = 0; index < actions->count_; ++index) {
                const int status = ApplyAction(child, actions->values_[index]);
                if (status != 0) {
                    CloseDescriptors(child);
                    child.space_.Reset();
                    return status;
                }
            }
        }
        CloseDescriptors(child, true);
        child.id_       = g_nextPid++;
        child.parent_   = parent == nullptr ? 0 : parent->id_;
        child.exited_   = false;
        child.status_   = 0;
        thread.process_ = &child;
        thread.id_      = g_nextTid++;
        thread.result_  = 0;
        thread.state_   = ThreadState::RUNNABLE;
        return child.id_;
    }
    return -kAgain;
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
 * @param process Parent with the caller's address space.
 * @param args Saved POSIX spawn argument registers.
 * @return Zero or a negative ABI error.
 */
int64_t SpawnFromUser(Process& process, const uint64_t* args) noexcept {
    const uintptr_t output = args[0];
    if (!process.space_.Allows(output, sizeof(int), MemoryAccess::READ_WRITE)) {
        return -kFault;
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
    const int pid = static_cast<int>(Spawn(&process, executable, startup, actions));
    if (pid < 0) {
        return pid;
    }
    static_cast<void>(process.space_.Write(output, &pid, sizeof(pid)));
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
    const auto  slot     = static_cast<unsigned>(&thread - g_threads);
    const int   prepared = PrepareProgram(g_exec_stage, frame, slot, executable, startup);
    if (prepared != 0) {
        return prepared;
    }

    for (Thread& peer : g_threads) {
        if (&peer != &thread && peer.process_ == &process) {
            peer.state_ = ThreadState::FREE;
        }
    }
    CloseDescriptors(process, true);
    ActivateKernelMemory();
    process.space_.ReplaceWith(g_exec_stage);
    thread.frame_ = frame;
    return 0;
}

/**
 * @brief Checks child exit state and reaps exactly one matching child when available.
 * @param process Calling parent.
 * @param pid Positive child PID or -1 for any direct child.
 * @param status Optional writable address for the wait status.
 * @param options Zero or WNOHANG.
 * @return PID, zero for WNOHANG, a negated error or kBlocked.
 */
int64_t WaitChild(Process& process, int pid, uintptr_t status, unsigned options) noexcept {
    if ((pid <= 0 && pid != -1) || (options & ~kWaitNoHang) != 0) {
        return -kInvalid;
    }
    bool found = false;
    for (Process& child : g_tasks) {
        if (child.id_ == 0 || child.parent_ != process.id_ ||
            (pid != -1 && child.id_ != static_cast<unsigned>(pid))) {
            continue;
        }
        found = true;
        if (child.exited_) {
            if (status != 0 &&
                !process.space_.Write(status, &child.status_, sizeof(child.status_))) {
                return -kFault;
            }
            const unsigned result = child.id_;
            child.id_             = 0;
            return result;
        }
    }
    return !found ? -kNoChild : ((options & kWaitNoHang) != 0 ? 0 : kBlocked);
}

/**
 * @brief Creates a joinable thread in the calling process.
 * @param process Owner of the new thread.
 * @param output Writable thread ID pointer.
 * @param entry EL0 pointer to the runtime's thread start trampoline.
 * @param function User callback address.
 * @param argument Opaque callback argument.
 * @return Zero or a negated ABI error.
 */
int64_t CreateThread(
    Process&  process,
    uintptr_t output,
    uintptr_t entry,
    uintptr_t function,
    uintptr_t argument) noexcept {
    if (!process.space_.Allows(output, sizeof(uint64_t), MemoryAccess::READ_WRITE)) {
        return -kFault;
    }
    if (!process.space_.Allows(entry, 4, MemoryAccess::EXECUTE) ||
        !process.space_.Allows(function, 4, MemoryAccess::EXECUTE) || entry % 4 || function % 4) {
        return -kInvalid;
    }
    Thread* thread = NewThread(process, entry, function, argument);
    if (thread == nullptr) {
        return -kAgain;
    }
    const uint64_t id = thread->id_;
    static_cast<void>(process.space_.Write(output, &id, sizeof(id)));
    return 0;
}

/**
 * @brief Collects a terminated thread of the same process.
 * @param caller Calling thread.
 * @param id Target thread ID.
 * @param output Optional destination for the return pointer value.
 * @return Zero, kBlocked or a negated ABI error.
 */
int64_t JoinThread(Thread& caller, uint64_t id, uintptr_t output) noexcept {
    if (id == caller.id_) {
        return -kDeadlock;
    }
    for (Thread& target : g_threads) {
        if (target.state_ == ThreadState::FREE || target.id_ != id ||
            target.process_ != caller.process_) {
            continue;
        }
        if (target.state_ != ThreadState::ZOMBIE) {
            return kBlocked;
        }
        if (output != 0 &&
            !caller.process_->space_.Write(output, &target.result_, sizeof(target.result_))) {
            return -kFault;
        }
        target.state_ = ThreadState::FREE;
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
    ReleaseStack(thread, ThreadState::ZOMBIE);
    Wake(ThreadState::JOIN);
    for (const Thread& other : g_threads) {
        if (other.state_ != ThreadState::FREE && other.state_ != ThreadState::ZOMBIE &&
            other.process_ == thread.process_) {
            return;
        }
    }
    ExitProcess(*thread.process_, 0);
}

/**
 * @brief Validates and maps a POSIX anonymous private allocation.
 * @param space Process address space.
 * @param args Saved syscall argument registers.
 * @return Allocated address or a negated ABI error.
 */
int64_t MapAnonymous(AddressSpace& space, const uint64_t* args) noexcept {
    if (args[1] == 0 || args[1] > kMapEnd - kMapStart || args[0] != 0 ||
        (args[2] != kProtRead && args[2] != (kProtRead | kProtWrite)) ||
        args[3] != (kMapPrivate | kMapAnonymous) || args[4] != UINT64_MAX || args[5] != 0) {
        return -kInvalid;
    }
    const size_t       pages = (args[1] + kUserPage - 1) / kUserPage;
    const uintptr_t    start = space.FindFree(pages);
    const MemoryAccess access =
        (args[2] & kProtWrite) ? MemoryAccess::READ_WRITE : MemoryAccess::READ_ONLY;
    if (start == 0 || !space.Map(start, pages, access)) {
        return -kNoMemory;
    }
    return start;
}

/**
 * @brief Removes pages from the anonymous allocation region.
 * @param space Caller address space.
 * @param address Page-aligned user virtual start.
 * @param length Number of bytes in the interval.
 * @return Zero on success or a negated ABI error.
 */
int64_t UnmapAnonymous(AddressSpace& space, uintptr_t address, size_t length) noexcept {
    if (address < kMapStart || address >= kMapEnd || address % kUserPage != 0 || length == 0 ||
        length > kMapEnd - address) {
        return -kInvalid;
    }
    space.Unmap(address, (length + kUserPage - 1) / kUserPage);
    return 0;
}

/**
 * @brief Copies a validated user stream into the UART output.
 * @param space Caller address space.
 * @param data User output bytes.
 * @param length Requested byte count.
 * @return Bytes written, possibly shortened, or a negated ABI error.
 */
int64_t WriteUser(AddressSpace& space, uintptr_t data, size_t length) noexcept {
    char         buffer[256];
    const size_t available = length > sizeof(buffer) ? sizeof(buffer) : length;
    if (!space.Read(buffer, data, available)) {
        return -kFault;
    }
    for (size_t index = 0; index < available; ++index) {
        WriteCharacter(buffer[index]);
    }
    return available;
}

/**
 * @brief Transfers already available serial bytes or arms the IRQ and parks the caller.
 * @param space Caller address space.
 * @param output Writable buffer address.
 * @param length Byte count requested.
 * @return Bytes received, an error, or kWaitForIo.
 */
int64_t ReadUserConsole(AddressSpace& space, uintptr_t output, size_t length) noexcept {
    char         buffer[256];
    const size_t limit = length < sizeof(buffer) ? length : sizeof(buffer);
    if (limit == 0) {
        return 0;
    }
    if (!space.Allows(output, limit, MemoryAccess::READ_WRITE)) {
        return -kFault;
    }

    size_t received = 0;
    while (received < limit) {
        const int value = TryReadConsoleByte();
        if (value < 0) {
            break;
        }
        buffer[received++] = static_cast<char>(value);
    }
    if (received == 0) {
        ArmConsoleInterrupt();
        return kWaitForIo;
    }
    static_cast<void>(space.Write(output, buffer, received));
    return received;
}

/**
 * @brief Runs read or write on the open description selected by the descriptor table.
 * @param process Caller and buffer owner.
 * @param call Read or write operation.
 * @param args System call registers.
 * @return Bytes transferred, an error, or kWaitForIo.
 */
int64_t DispatchIo(Process& process, Syscall call, const uint64_t* args) noexcept {
    const bool reading = call == Syscall::READ;
    switch (GetDescriptor(process, args[0])) {
    case DescriptorKind::CONSOLE_IN:
        return reading ? ReadUserConsole(process.space_, args[1], args[2]) : -kBadDescriptor;
    case DescriptorKind::CONSOLE_OUT:
        return reading ? -kBadDescriptor : WriteUser(process.space_, args[1], args[2]);
    case DescriptorKind::PIPE_READ:  return reading ? ReadPipe(process, args) : -kBadDescriptor;
    case DescriptorKind::PIPE_WRITE: return reading ? -kBadDescriptor : WritePipe(process, args);
    case DescriptorKind::STREAM:     return DispatchSocket(process, call, args);
    case DescriptorKind::FILE:       return DispatchFile(process, call, args);
    default:                         return -kBadDescriptor;
    }
}

/**
 * @brief Handles descriptor flags and the fcntl duplication commands.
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
    case kFcntlGetFd: return slot->Flags();
    case kFcntlSetFd:
        if ((args[2] & ~static_cast<uint64_t>(kCloseOnExec)) != 0) {
            return -kInvalid;
        }
        slot->SetFlags(args[2]);
        return 0;
    case kFcntlDuplicate:
    case kFcntlDuplicateCloexec:
        return args[2] >= kDescriptorCount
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
 * @brief Performs the current system call and updates the scheduler state when needed.
 * @param thread User caller with saved registers.
 * @return True if the caller requested a switch or can no longer run.
 */
bool Dispatch(Thread& thread) noexcept {
    uint64_t*   args    = thread.frame_.registers_;
    Process&    process = *thread.process_;
    int64_t     result  = 0;
    ThreadState blocked = ThreadState::FREE;
    switch (static_cast<Syscall>(args[8])) {
    case Syscall::WRITE:
    case Syscall::READ:         result = DispatchIo(process, static_cast<Syscall>(args[8]), args); break;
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
    case Syscall::FSTATAT:
    case Syscall::UNLINKAT:
    case Syscall::RENAMEAT:
    case Syscall::FSYNC:        result = DispatchFile(process, static_cast<Syscall>(args[8]), args); break;
    case Syscall::GETPID:       result = process.id_; break;
    case Syscall::YIELD:        args[0] = 0; return true;
    case Syscall::EXIT_PROCESS: ExitProcess(process, (args[0] & 0xff) << 8); return true;
    case Syscall::SPAWN:        result = SpawnFromUser(process, args); break;
    case Syscall::EXECVE:
        result = ReplaceProgram(thread, args);
        if (result == 0) {
            return true;
        }
        break;
    case Syscall::WAITPID:
        result  = WaitChild(process, args[0], args[1], args[2]);
        blocked = ThreadState::CHILD;
        break;
    case Syscall::CREATE_THREAD:
        result = CreateThread(process, args[0], args[1], args[2], args[3]);
        break;
    case Syscall::JOIN_THREAD:
        result  = JoinThread(thread, args[0], args[1]);
        blocked = ThreadState::JOIN;
        break;
    case Syscall::EXIT_THREAD: ExitThread(thread, args[0]); return true;
    case Syscall::MMAP:        result = MapAnonymous(process.space_, args); break;
    case Syscall::MUNMAP:      result = UnmapAnonymous(process.space_, args[0], args[1]); break;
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
    case Syscall::SHUTDOWN:
        result = DispatchSocket(process, static_cast<Syscall>(args[8]), args);
        break;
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
    case Syscall::CLOSE: result = CloseDescriptor(process, args[0]); break;
    default:             result = -kNotImplemented; break;
    }
    if (result == kWaitForIo) {
        result  = kBlocked;
        blocked = ThreadState::IO;
    }
    if (result == kBlocked) {
        // Restart the SVC with the original arguments once its resource state changes.
        thread.frame_.pc_ -= 4;
        thread.state_ = blocked;
        return true;
    }
    args[0] = result;
    return false;
}

/**
 * @brief Selects a runnable context or returns to the kernel if the process tree has stopped.
 * @return Context with its user mappings installed, or null for the invoking shell.
 */
const UserContext* Schedule() noexcept {
    StopTimer();
    for (;;) {
        if (PollNetwork()) {
            Wake(ThreadState::IO);
        }
        const unsigned next = FindRunnable();
        if (next != kThreadCount) {
            g_current      = next;
            Thread& thread = g_threads[next];
            thread.process_->space_.Activate();
            ArmTimer();
            return &thread.frame_;
        }
        ActivateKernelMemory();

        // Network arrivals and one-shot protocol timers wake the CPU for blocked sockets.
        bool waiting = false;
        for (const Thread& thread : g_threads) {
            waiting |= thread.state_ == ThreadState::IO;
        }
        if (!waiting) {
            return nullptr;
        }
        MiniOSWaitForInterrupt();
    }
}

}  // namespace

/**
 * @brief Enables EL1 translation and routes the virtual timer to the boot CPU.
 */
void InitializeProcesses() noexcept {
    InitializeMemory();
    StopTimer();
    EnableVirtInterrupt(kTimer);
    InitializeNetworkClock();
    InitializeEthernet();
    InitializeFileSystem();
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
 * @brief Wakes blocked descriptor users so the original system call can be retried.
 */
void WakeIo() noexcept {
    Wake(ThreadState::IO);
}

/**
 * @brief Clears the virtual timer interrupt source and records preemption.
 * @param interrupt IRQ ID returned by the interrupt controller.
 */
void HandleProcessInterrupt(unsigned interrupt) noexcept {
    if (interrupt == kTimer) {
        StopTimer();
        ++g_timerIrqs;
    } else if (interrupt == kVirtConsoleInterrupt) {
        WakeIo();
    } else if (interrupt == kNetworkTimerIrq) {
        SetNetworkDeadline(0);
    } else {
        AcknowledgeEthernet(interrupt);
        AcknowledgeBlockDevice(interrupt);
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

    const UserContext* context = Schedule();
    if (context != nullptr) {
        MiniOSEnterUser(context);
    }
    // A blocked join cycle has no way forward in a single foreground session.
    for (Process& process : g_tasks) {
        if (process.id_ != 0 && !process.exited_) {
            ExitProcess(process, 9);
        }
    }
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
    const XOS::MiniOS::Detail::UserContext* frame,
    bool                                    irq) noexcept {
    using namespace XOS::MiniOS::Detail;

    Thread& thread = g_threads[g_current];
    thread.frame_  = *frame;
    if (irq) {
        const unsigned interrupt = DispatchVirtInterrupt();
        if (PollNetwork()) {
            Wake(ThreadState::IO);
            return Schedule();
        }
        if (interrupt == kTimer) {
            return Schedule();
        }
    } else {
        uint64_t syndrome;
        asm volatile("mrs %0, esr_el1" : "=r"(syndrome));
        if ((syndrome >> 26) == 0x15) {
            if (Dispatch(thread)) {
                return Schedule();
            }
        } else {
            WriteText("posix: user fault pid ");
            WriteNumber(thread.process_->id_);
            WriteCharacter('\n');
            ExitProcess(*thread.process_, 11);
            return Schedule();
        }
    }
    if (PollNetwork()) {
        Wake(ThreadState::IO);
    }
    ArmTimer();
    return &thread.frame_;
}
