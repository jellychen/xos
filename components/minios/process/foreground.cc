/**
 * @file foreground.cc
 * @brief Shared user mappings, foreground lifetime and native syscall checks.
 */

#include "arch/foreground.h"

#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "fs/vfs.h"
#include "kernel/frame-allocator.h"
#include "process/descriptor-table.h"
#include "arch/alarm.h"
#include "fs/rom.h"
#include "kernel/alarm.h"
#include "kernel/console.h"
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

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// Writable supervisor aliases are outside the user window.
alignas(kForegroundPageBytes) constinit unsigned char g_frames[kForegroundPageCount]
                                                              [kForegroundPageBytes]{};
constinit bool            g_present[kForegroundPageCount]{};
constinit bool            g_writable[kForegroundPageCount]{};
constinit DescriptorTable g_table{};
constinit OpenDescription g_input{DescriptorKind::CONSOLE_IN, 0, nullptr, kReadOnly};
constinit OpenDescription g_output{DescriptorKind::CONSOLE_OUT, 0, nullptr, kWriteOnly};

/** @brief Shared cursor and backend reference kept alive by descriptor aliases. */
struct Handle : OpenDescription {
    VfsNode node_;
    size_t  offset_;
};

constinit KernelObjectPool<Handle> g_handles;

// Bound time in the UART syscall while the watchdog interrupt is masked.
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

    // Write through supervisor aliases so the user code remains read-only.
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

/** @brief Returns the supervisor alias of a previously checked foreground address. */
unsigned char* Alias(uintptr_t address) noexcept {
    const size_t offset = address - kForegroundBase;
    return &g_frames[offset / kForegroundPageBytes][offset % kForegroundPageBytes];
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
            if (!g_table.Contains(entry.fd_)) {
                entry.result_ = kPollInvalid;
            } else {
                const auto     kind   = g_table[entry.fd_].Get()->kind_;
                const bool watch = kind == DescriptorKind::CONSOLE_IN &&
                                   (entry.events_ & kPollReadMask);
                input |= watch;
                const unsigned events = watch && HasConsoleByte() ? kPollReadMask
                                        : kind == DescriptorKind::FILE
                                            ? kPollReadMask | kPollWriteMask
                                        : kind == DescriptorKind::CONSOLE_OUT ? kPollWriteMask
                                                                              : 0;
                entry.result_         = entry.events_ & events;
            }
        }
        for (size_t j = offsetof(PollEntry, result_); j < sizeof(PollEntry); ++j) {
            *Alias(address + j) = bytes[j];
        }
        ready += entry.result_ != 0;
    }
    return ready;
}

/** @brief Borrow the watchdog only while blocked, then resume a fresh user slice. */
bool WaitForeground(bool input, int timeout) noexcept {
    DisarmForegroundTimer();
    bool received = false;
    if (input) {
        received = WaitKernelInput(timeout);
    } else {
        SleepKernel(static_cast<unsigned>(timeout));
    }
    static_cast<void>(ArmKernelAlarm(50));
    return received;
}

/** @brief Resolves all aliases again after a UART interrupt, without consuming input. */
intptr_t PollForeground(uintptr_t address, uintptr_t count, int timeout) noexcept {
    bool input = false;
    const intptr_t ready = SampleForeground(address, count, input);
    if (ready || !timeout) {
        return ready;
    }
    if (!input && timeout < 0) {
        // No signal source exists in the single foreground address space.
        return -kUnsupported;
    }
    return WaitForeground(input, timeout) ? SampleForeground(address, count, input) : 0;
}

/** @brief Closes the backend only when the last descriptor alias goes away. */
void ReleaseHandle(OpenDescription& file) noexcept {
    auto& handle = static_cast<Handle&>(file);
    if (handle.node_.close_) {
        handle.node_.close_(handle.node_.object_);
    }
    g_handles.Destroy(handle);
}

/** @brief Reserves descriptor storage before any filesystem mutation. */
int PathOperation(Syscall call, uintptr_t address, uintptr_t flags) noexcept {
    char path[64];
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
    if (call == Syscall::UNLINK) {
        return UnlinkVfs(path);
    }
    const unsigned fd = g_table.Find(0, false);
    if (fd >= kDefaultDescriptors) {
        return -kFileLimit;
    }
    Handle* file = g_handles.Create();
    if (!file) {
        return -kNoMemory;
    }
    file->kind_    = DescriptorKind::FILE;
    file->release_ = ReleaseHandle;
    file->status_  = flags;
    if (!g_table.Install(fd, *file, (flags & kOpenCloseOnExec) ? kCloseOnExec : 0)) {
        g_handles.Destroy(*file);
        return -kNoMemory;
    }
    const int result = OpenVfs(path, flags, file->node_);
    if (result < 0) {
        g_table.Reset(fd);
        return result;
    }
    return fd;
}

/** @brief Copies checked user ranges through supervisor aliases, including across pages. */
intptr_t Transfer(Handle& file, bool write, uintptr_t address, size_t count) noexcept {
    const unsigned access = file.status_ & kAccessMask;
    if ((write && access == kReadOnly) || (!write && access == kWriteOnly)) {
        return -kBadDescriptor;
    }
    auto&        node   = file.node_;
    const size_t size   = node.size_(node.object_);
    size_t       offset = write && (file.status_ & kAppend) ? size : file.offset_;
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
        file.offset_ = offset;
    }
    return done;
}

/** @brief Implements position changes with signed overflow and negative-offset checks. */
intptr_t Seek(Handle& file, intptr_t delta, uintptr_t origin) noexcept {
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

    // Launching is synchronous on the boot CPU. The board timer bounds the user execution.
    if (!g_table.Install(0, g_input, 0) || !g_table.Install(1, g_output, 0) ||
        !g_table.Install(2, g_output, 0)) {
        ResetUserMemory();
        WriteText("user: descriptor initialization failed\n");
        return;
    }
    SynchronizeForegroundCode();
    static_cast<void>(ArmKernelAlarm(50));
    constexpr uintptr_t stack  = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const unsigned      status = MiniOSEnterForeground(entry, stack);
    DisarmForegroundTimer();
    for (unsigned fd = g_table.Find(0, true); fd < kDescriptorCount;
         fd          = g_table.Find(fd + 1, true)) {
        g_table.Reset(fd);
    }
    ResetUserMemory();
    WriteText("user: status ");
    WriteNumber(status);
    WriteCharacter('\n');
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Dispatches the shared native console write and process exit syscall numbers.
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
    case Syscall::POLL:         return PollForeground(first, second, static_cast<int>(third));
    case Syscall::EXIT_PROCESS: MiniOSLeaveForeground(static_cast<unsigned>(first) & 0xff);
    case Syscall::OPEN:
    case Syscall::UNLINK:       return PathOperation(call, first, second);
    case Syscall::DUP:
    case Syscall::DUP2:
    case Syscall::CLOSE:
    case Syscall::LSEEK:
    case Syscall::READ:
    case Syscall::WRITE:        break;
    default:                    return -kNotImplemented;
    }
    if (!g_table.Contains(first)) {
        return -kBadDescriptor;
    }
    auto& file = *g_table[first].Get();
    if (call == Syscall::CLOSE) {
        g_table.Reset(first);
        return 0;
    }
    if (call == Syscall::DUP || call == Syscall::DUP2) {
        const uintptr_t target = call == Syscall::DUP ? g_table.Find(0, false) : second;
        if (target >= kDefaultDescriptors) {
            return call == Syscall::DUP ? -kFileLimit : -kBadDescriptor;
        }
        if (target != first) {
            if (g_table.Contains(target)) {
                g_table.Reset(target, &file);
            } else if (!g_table.Install(target, file, 0)) {
                return -kNoMemory;
            }
        }
        return target;
    }
    if (call == Syscall::LSEEK) {
        return file.kind_ == DescriptorKind::FILE ? Seek(static_cast<Handle&>(file), second, third)
                                                  : -kIllegalSeek;
    }
    if (file.kind_ == DescriptorKind::FILE) {
        return Transfer(static_cast<Handle&>(file), call == Syscall::WRITE, second, third);
    }
    if (file.kind_ == DescriptorKind::CONSOLE_IN && call == Syscall::READ) {
        if (!UserRange(second, third, true)) {
            return -kFault;
        }
        if (!third) {
            return 0;
        }
        if (!HasConsoleByte()) {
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
