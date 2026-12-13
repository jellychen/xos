/**
 * @file main.cc
 * @brief Shared kernel entry and fatal CPU exception handling.
 */

#include "compat/driver/platform.h"
#include "arch/entry.h"

#include "arch/platform.h"
#include "kernel/console.h"
#include "kernel/shell.h"
#if defined(MINIOS_EMBEDDED_SYSTEM)
#include "fs/rom.h"

extern "C" const unsigned char MiniOSEmbeddedRom[];
extern "C" const unsigned char MiniOSEmbeddedRomEnd[];
#endif
#if defined(MINIOS_HAS_POSIX)
#include "arch/arm64/boot-info.h"
#include "process/process.h"
#include "graphics/session.h"
#endif

namespace {

/*
 * The UART is available to the fault path after platform initialization returns.
 */
constinit bool g_console_ready = false;

}  // namespace

/**
 * @brief Initializes platform hardware and starts the foreground kernel shell.
 */
extern "C" [[noreturn]] void MiniOSMain() noexcept {
    using namespace XOS::MiniOS::Detail;

    InitializePlatform();
    g_console_ready = true;
#if defined(MINIOS_HAS_POSIX)
    InitializeProcesses();
#endif
    InitializeCompatDrivers();
    WriteText("MiniOS " MINIOS_ARCH_NAME "\n");
#if defined(MINIOS_EMBEDDED_SYSTEM)
    const size_t bytes = reinterpret_cast<uintptr_t>(MiniOSEmbeddedRomEnd) -
                         reinterpret_cast<uintptr_t>(MiniOSEmbeddedRom);
    if (!MountRomFiles(MiniOSEmbeddedRom, bytes)) {
        WriteText("MiniOS: invalid /bin system image\n");
    }
#endif
#if defined(MINIOS_HAS_POSIX)
    if (IsUefiBoot()) {
        WriteText("boot: UEFI\n");
    }
    if (HasGraphicalSession()) {
        RunPosixProgram("/bin/desktop");
    }
#endif
    RunShell();
}

/**
 * @brief Reports a platform fault if the console is initialized and halts the boot CPU.
 */
extern "C" [[noreturn]] void MiniOSFault() noexcept {
    using namespace XOS::MiniOS::Detail;

    if (g_console_ready) {
        WriteText("\nMiniOS: CPU exception\n");
    }
    HaltCpu();
}
