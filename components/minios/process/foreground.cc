/**
 * @file foreground.cc
 * @brief Shared user mappings, foreground lifetime and native syscall checks.
 */

#include "arch/foreground.h"

#include "abi/syscall.h"
#include "arch/alarm.h"
#include "fs/rom.h"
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
constinit bool g_present[kForegroundPageCount]{};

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
    g_present[page] = true;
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
bool ReadableUserRange(uintptr_t address, size_t count) noexcept {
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
        if (!g_present[page]) {
            return false;
        }
    }
    return true;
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
    SynchronizeForegroundCode();
    static_cast<void>(ArmKernelAlarm(50));
    constexpr uintptr_t stack  = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const unsigned      status = MiniOSEnterForeground(entry, stack);
    DisarmForegroundTimer();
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
    switch (static_cast<Syscall>(number)) {
    case Syscall::EXIT_PROCESS: MiniOSLeaveForeground(static_cast<unsigned>(first) & 0xff);
    case Syscall::WRITE:        {
        if (first != 1 && first != 2) {
            return -kBadDescriptor;
        }
        if (!ReadableUserRange(second, third)) {
            return -kFault;
        }
        const auto*  bytes = reinterpret_cast<const char*>(second);
        const size_t count = third < kMaximumConsoleWrite ? third : kMaximumConsoleWrite;
        for (size_t index = 0; index < count; ++index) {
            WriteCharacter(bytes[index]);
        }
        return static_cast<intptr_t>(count);
    }
    default: return -kNotImplemented;
    }
}
