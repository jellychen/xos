/**
 * @file shell.cc
 * @brief Serial line editing and commands for the MiniOS console.
 */

#include "kernel/shell.h"

#include "compat/driver/platform.h"
#include "compat/driver/include/driver/channel.h"
#if defined(__i386__) || defined(__x86_64__)
#include "arch/pc-common/pci.h"
#endif

#include "drivers/platform-bus.h"
#include "kernel/alarm.h"
#include "kernel/console.h"
#include "kernel/page-pool.h"
#include "kernel/ram-fs.h"
#include "kernel/text.h"
#include "kernel/statistics.h"
#include "arch/platform.h"
#if defined(MINIOS_EMBEDDED_SYSTEM)
#include "fs/rom.h"
#endif
#if defined(MINIOS_FOREGROUND_USER)
#include "abi/startup.h"
#include "arch/foreground.h"
#endif
#if defined(MINIOS_HAS_POSIX)
#include "graphics/session.h"
#include "arch/arm64/physical-pages.h"
#include "drivers/virtio-block.h"
#include "process/profile.h"
#include "process/process.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/virt-topology.h"
#include "fs/file-system.h"
#include "arch/arm64/virt-devices.h"
#endif

#if defined(__i386__) || defined(__x86_64__)
extern "C" int MiniOSAuxWrite(const char* text);
extern "C" int MiniOSAuxRead();
#else
extern "C" int MiniOSReadBoard(uint32_t* value);
#endif

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The buffer includes space for the final NUL. Input beyond it is discarded as one line.
 */
constexpr size_t   kLineCapacity = 256;
constexpr unsigned kMaximumSleep = 60000;

/**
 * @brief Skips command delimiters without consuming any printable text.
 * @param text Writable NUL-terminated command text.
 * @return Borrowed pointer to the first non-space byte or the terminator.
 */
char* SkipSpaces(char* text) noexcept {
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    return text;
}

/**
 * @brief Splits the next space-delimited token in place.
 * @param remainder Borrowed cursor updated to the rest of the input.
 * @return Start of the token, or the NUL terminator if there is none.
 */
char* TakeWord(char*& remainder) noexcept {
    /*
     * Replace only the delimiter at the end of the token with a NUL.
     */
    char* word = SkipSpaces(remainder);
    remainder  = word;
    while (*remainder != '\0' && *remainder != ' ' && *remainder != '\t') {
        ++remainder;
    }
    if (*remainder != '\0') {
        *remainder++ = '\0';
    }
    remainder = SkipSpaces(remainder);
    return word;
}

/**
 * @brief Parses one unsigned command word without truncating invalid input.
 */
bool ParseWord(const char* text, u32& value) noexcept {
    value = 0;
    if (!*text) {
        return false;
    }
    for (; *text; ++text) {
        const unsigned digit = static_cast<unsigned>(*text - '0');
        if (digit > 9 || value > (UINT32_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    return true;
}

/**
 * @brief Dispatches a request only to a unique active instance.
 */
void CallDriver(char* line) noexcept {
    const auto* name = TakeWord(line);
    u32         operation, value, reply;
    if (ParseWord(TakeWord(line), operation) && ParseWord(TakeWord(line), value) && !*line &&
        !minios_driver_call(name, nullptr, operation, value, &reply)) {
        WriteNumber(reply);
        WriteCharacter('\n');
    } else {
        WriteText("driver error\n");
    }
}

/**
 * @brief Prints the file write result after parsing its name.
 * @param arguments Writable command arguments containing a name and optional text.
 */
void RunWrite(char* arguments) noexcept {
    const char* name = TakeWord(arguments);
    if (*name == '\0') {
        WriteText("usage: write NAME [TEXT]\n");
        return;
    }

    switch (WriteFile(name, arguments)) {
    case FileWriteResult::WRITTEN:      WriteText("ok\n"); break;
    case FileWriteResult::INVALID_NAME: WriteText("invalid name\n"); break;
    case FileWriteResult::TOO_LARGE:    WriteText("file too large\n"); break;
    case FileWriteResult::FULL:         WriteText("filesystem full\n"); break;
    }
}

/**
 * @brief Looks up a filename for reading or deletion.
 * @param arguments Writable command arguments containing exactly one name.
 * @param remove True for deletion, false for displaying content.
 */
void RunFileCommand(char* arguments, bool remove) noexcept {
    const char* name = TakeWord(arguments);
    if (*name == '\0' || *arguments != '\0') {
        WriteText(remove ? "usage: rm NAME\n" : "usage: cat NAME\n");
        return;
    }

    if (remove) {
        WriteText(RemoveFile(name) ? "ok\n" : "file not found\n");
        return;
    }

    /*
     * Both file data and its terminator are borrowed until the next mutation of this file.
     */
    const char* content = FindFile(name);
    WriteText(content != nullptr ? content : "file not found");
    WriteCharacter('\n');
}

/**
 * @brief Checks a decimal interval and waits for the timer interrupt.
 * @param argument Milliseconds from the kernel command line.
 */
void RunSleep(const char* argument) noexcept {
    if (*argument == '\0') {
        WriteText("usage: sleep MILLISECONDS (0-60000)\n");
        return;
    }
    unsigned milliseconds = 0;
    for (; *argument != '\0'; ++argument) {
        const unsigned digit = static_cast<unsigned>(*argument - '0');
        if (digit > 9 || milliseconds > (kMaximumSleep - digit) / 10) {
            WriteText("usage: sleep MILLISECONDS (0-60000)\n");
            return;
        }
        milliseconds = milliseconds * 10 + digit;
    }
    SleepKernel(milliseconds);
    WriteText("slept\n");
}

/**
 * @brief Prints each discovered device, including hardware without a driver.
 * @param name Stable bus name.
 * @param bus Boot-time inventory.
 */
void ListDevices(const char* name, const DriverBus& bus) noexcept {
    for (const Device* device = bus.First(); device; device = device->Next()) {
        WriteText(name);
        WriteCharacter(' ');
        WriteNumber(device->Resource().id_);
        WriteText(" irq ");
        WriteNumber(device->Resource().irq_);
        WriteCharacter(' ');
        WriteText(
            device->Owner() ? device->Owner()->name_
                            : (device->Deferred() ? "deferred" : "unbound"));
        WriteCharacter('\n');
    }
}

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_foreground_tools
/**
 * @brief Removes console quoting in place without interpreting shell operators.
 * @param line Nonempty cursor advanced past the argument and its trailing spaces.
 * @return The argument, including a possible empty string, or null on invalid quoting.
 */
[[nodiscard]] const char* TakeArgument(char*& line) noexcept {
    char* const argument = line;
    char*       output   = line;
    char        quote    = '\0';
    while (*line) {
        const char value = *line++;
        if (!quote && (value == ' ' || value == '\t')) {
            break;
        }
        if (value == quote) {
            quote = '\0';
        } else if (!quote && (value == '\'' || value == '"')) {
            quote = value;
        } else if (value == '\\' && quote != '\'') {
            if (!*line) {
                return nullptr;
            }
            if (quote && *line != '"' && *line != '\\') {
                *output++ = value;
            } else {
                *output++ = *line++;
            }
        } else {
            *output++ = value;
        }
    }
    *output = '\0';
    line    = SkipSpaces(line);
    return quote ? nullptr : argument;
}
#endif

/**
 * @brief Dispatches a complete, bounded command line.
 * @param line Writable, NUL-terminated serial input.
 */
void RunCommand(char* line) noexcept {
    const char* command = TakeWord(line);
    if (*command == '\0') {
        return;
    }
    if (MatchesText(command, "help")) {
        WriteText("devices, drivers, driver load NAME, driver unload NAME, driver retry\n");
        WriteText("driver call NAME OP VALUE\n");
#if MINIOS_MODULE_driver_modules && defined(__aarch64__)
        WriteText("driver insert FILE.drv\n");
#endif
#if defined(__i386__) || defined(__x86_64__)
#if MINIOS_MODULE_entropy
        WriteText("aux TEXT, aux-read, pci, pci-rng\n");
#else
        WriteText("aux TEXT, aux-read, pci\n");
#endif
#else
        WriteText("board\n");
#endif
        WriteText(
            "help, info, mem, stats, sleep MILLISECONDS, echo [TEXT], ls, write NAME [TEXT], cat "
            "NAME, "
            "rm NAME, halt\n");
#if MINIOS_MODULE_cp
        WriteText("cp SOURCE TARGET\n");
#endif
#if MINIOS_MODULE_mv
        WriteText("mv SOURCE TARGET\n");
#endif
#if MINIOS_MODULE_wc
        WriteText("wc -c NAME\n");
#endif
#if defined(MINIOS_EMBEDDED_SYSTEM)
        WriteText("romls, romcat NAME\n");
#endif
#if defined(MINIOS_FOREGROUND_USER)
        WriteText("run NAME [ARG ...]\n");
#if MINIOS_MODULE_foreground_tools && MINIOS_MODULE_shell
        WriteText("sh\n");
#endif
#endif
#if defined(MINIOS_HAS_POSIX)
        WriteText(
            "posix, sh, desktop, cpus, net, tcp, tcp-connect PORT, disk-save, disk-update, "
            "disk-read, block-queues, profile on|show|reset|off, poweroff, reboot\n");
#if MINIOS_MODULE_profile
    } else if (MatchesText(command, "profile")) {
        ControlProfile(line);
#endif
    } else if ((MatchesText(command, "poweroff") || MatchesText(command, "reboot")) && !*line) {
        const bool restart = MatchesText(command, "reboot");
        if (SyncFileSystem() != 0) {
            WriteText("power: disk sync failed\n");
            return;
        }
        WriteText(restart ? "restarting\n" : "powering off\n");
        RequestSystemPower(restart);
        WriteText("power: firmware request failed\n");
    } else if (MatchesText(command, "posix") && *line == '\0') {
        RunPosixProgram("/bin/check");
    } else if (MatchesText(command, "sh") && *line == '\0') {
        RunPosixProgram("/bin/sh");
    } else if (MatchesText(command, "desktop") && *line == '\0') {
        if (HasGraphicalSession()) {
            RunPosixProgram("/bin/desktop");
        } else {
            WriteText("desktop: start MiniOS with --desktop\n");
        }
    } else if (MatchesText(command, "cpus") && *line == '\0') {
        WriteText("online cpus ");
        WriteNumber(OnlineCpuCount());
        WriteCharacter('\n');
    } else if (MatchesText(command, "net") && *line == '\0') {
        RunPosixProgram("/bin/udp-echo");
    } else if (MatchesText(command, "tcp") && *line == '\0') {
        RunPosixProgram("/bin/tcp-echo");
    } else if (MatchesText(command, "tcp-connect")) {
        RunPosixProgram("/bin/tcp-connect", line);
    } else if (MatchesText(command, "block-queues") && !*line) {
        PrintBlockQueues();
    } else if (MatchesText(command, "disk-save") && *line == '\0') {
        RunPosixProgram("/bin/disk-save");
    } else if (MatchesText(command, "disk-update") && *line == '\0') {
        RunPosixProgram("/bin/disk-update");
    } else if (MatchesText(command, "disk-read") && *line == '\0') {
        RunPosixProgram("/bin/disk-read");
#endif
#if defined(MINIOS_EMBEDDED_SYSTEM)
    } else if (MatchesText(command, "romls") && *line == '\0') {
        for (unsigned index = 0; const RomFile* file = GetRomFile(index); ++index) {
            WriteText(file->name_);
            WriteCharacter('\n');
        }
    } else if (MatchesText(command, "romcat")) {
        const char* name  = TakeWord(line);
        const int   index = FindRomFile(name);
        if (index < 0 || *line != '\0') {
            WriteText("file not found\n");
        } else {
            const RomFile& file = *GetRomFile(static_cast<unsigned>(index));
            for (const unsigned char* byte = file.bytes_; byte != file.end_; ++byte) {
                WriteCharacter(static_cast<char>(*byte));
            }
        }
#endif
#if defined(MINIOS_FOREGROUND_USER)
#if MINIOS_MODULE_foreground_tools && MINIOS_MODULE_shell
    } else if (MatchesText(command, "sh") && !*line) {
        RunForegroundProgram(1, &command);
#endif
    } else if (MatchesText(command, "run")) {
        const char* arguments[Abi::kStartupStrings];
        unsigned    count = 0;
        while (*line && count < Abi::kStartupStrings) {
#if MINIOS_MODULE_foreground_tools
            const char* argument = TakeArgument(line);
            if (!argument) {
                WriteText("user: invalid quoting\n");
                return;
            }
            arguments[count++] = argument;
#else
            arguments[count++] = TakeWord(line);
#endif
        }
        if (!count || *line) {
            WriteText("usage: run NAME [ARG ...]\n");
        } else {
            RunForegroundProgram(count, arguments);
        }
#endif
    } else if (MatchesText(command, "drivers") && !*line) {
        ListCompatDrivers();
    } else if (MatchesText(command, "driver")) {
        const char* operation = TakeWord(line);
        if (MatchesText(operation, "call")) {
            CallDriver(line);
        } else {
            WriteText(ControlCompatDriver(operation, line) ? "ok\n" : "driver error\n");
        }
#if defined(__i386__) || defined(__x86_64__)
    } else if (MatchesText(command, "pci") && !*line) {
        ListPci();
#if MINIOS_MODULE_entropy
    } else if (MatchesText(command, "pci-rng") && !*line) {
        uint8_t bytes[64];
        if (ReadPciEntropy(bytes)) {
            uint32_t checksum = 0;
            for (auto byte : bytes) {
                checksum = checksum * 31 + byte;
            }
            WriteNumber(checksum);
            WriteCharacter('\n');
        } else {
            WriteText("unavailable\n");
        }
#endif
    } else if (MatchesText(command, "aux")) {
        WriteText(MiniOSAuxWrite(line) ? "unavailable\n" : "ok\n");
    } else if (MatchesText(command, "aux-read") && !*line) {
        const int data = MiniOSAuxRead();
        if (data < 0) {
            WriteText("unavailable");
        } else {
            WriteNumber(data);
        }
        WriteCharacter('\n');
#else
    } else if (MatchesText(command, "board") && !*line) {
        uint32_t data;
        if (MiniOSReadBoard(&data)) {
            WriteText("unavailable");
        } else {
            WriteNumber(data);
        }
        WriteCharacter('\n');
#endif
    } else if (MatchesText(command, "devices") && *line == '\0') {
        ListDevices("platform", PlatformBus());
#if defined(MINIOS_HAS_POSIX)
        ListDevices("virtio-mmio", VirtDevices());
#endif
    } else if (MatchesText(command, "info")) {
        WriteText("arch " MINIOS_ARCH_NAME "\n");
    } else if (MatchesText(command, "sleep")) {
        RunSleep(line);
    } else if (MatchesText(command, "stats")) {
        PrintStatistics();
#if defined(MINIOS_HAS_POSIX)
    } else if (MatchesText(command, "ram") && !*line) {
        ReportPhysicalMemory();
#endif
    } else if (MatchesText(command, "mem")) {
        WriteText("free pages ");
        WriteNumber(CountFreePages());
        WriteCharacter('/');
        WriteNumber(PageCapacity());
        WriteCharacter('\n');
    } else if (MatchesText(command, "echo")) {
        WriteText(line);
        WriteCharacter('\n');
    } else if (MatchesText(command, "ls")) {
        ListFiles();
#if MINIOS_MODULE_cp || MINIOS_MODULE_mv
    } else if (
#if MINIOS_MODULE_cp
        MatchesText(command, "cp") ||
#endif
#if MINIOS_MODULE_mv
        MatchesText(command, "mv") ||
#endif
        false) {
        const char* source = TakeWord(line);
        const char* target = TakeWord(line);
        if (!*source || !*target || *line) {
            WriteText("expected SOURCE TARGET\n");
        } else {
            WriteText(CopyRamFile(source, target, command[0] == 'm'));
        }
#endif
#if MINIOS_MODULE_wc
    } else if (MatchesText(command, "wc")) {
        const char* option = TakeWord(line);
        const char* name   = TakeWord(line);
        if (!MatchesText(option, "-c") || !*name || *line) {
            WriteText("usage: wc -c NAME\n");
        } else if (const int size = RamFileSize(name); size >= 0) {
            WriteNumber(size);
            WriteCharacter(' ');
            WriteText(name);
            WriteCharacter('\n');
        } else {
            WriteText("file not found\n");
        }
#endif
    } else if (MatchesText(command, "write")) {
        RunWrite(line);
    } else if (MatchesText(command, "cat") || MatchesText(command, "rm")) {
        RunFileCommand(line, MatchesText(command, "rm"));
    } else if (MatchesText(command, "halt") && *line == '\0') {
        WriteText("halted\n");
        HaltCpu();
    } else {
        WriteText("unknown command\n");
    }
}

}  // namespace

/**
 * @brief Tracks a serial input line and executes it when the user presses Enter.
 */
[[noreturn]] void RunShell() noexcept {
    /*
     * Only bytes below length are initialized. CRLF counts as one line ending.
     */
    char   line[kLineCapacity];
    size_t length     = 0;
    bool   overflow   = false;
    bool   previousCr = false;

    WriteText("mini> ");
    for (;;) {
        const uint8_t byte = ReadByte();
        if (byte == '\n' && previousCr) {
            previousCr = false;
            continue;
        }
        previousCr = byte == '\r';

        if (byte == '\r' || byte == '\n') {
            WriteCharacter('\n');
            if (overflow) {
                WriteText("line too long\n");
            } else {
                line[length] = '\0';
                RunCommand(line);
            }
            length   = 0;
            overflow = false;
            WriteText("mini> ");
        } else if (overflow) {
            /*
             * Never execute a truncated prefix, even if more input arrives before Enter.
             */
            continue;
        } else if (byte == '\b' || byte == 127) {
            if (length > 0) {
                --length;
                WriteText("\b \b");
            }
        } else if ((byte >= ' ' && byte <= '~') || byte == '\t') {
            if (length == kLineCapacity - 1) {
                overflow = true;
                WriteCharacter('\a');
                continue;
            }
            line[length++] = static_cast<char>(byte);
            WriteCharacter(static_cast<char>(byte));
        }
    }
}

}  // namespace XOS::MiniOS::Detail
