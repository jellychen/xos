/**
 * @file main.cc
 * @brief Shared kernel entry and fatal CPU exception handling.
 */

#include "arch/entry.h"

#include "arch/platform.h"
#include "kernel/console.h"
#include "kernel/shell.h"
#if defined(MINIOS_HAS_POSIX)
#include "process/process.h"
#endif

namespace {

// The UART is available to the fault path after platform initialization returns.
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
    WriteText("MiniOS " MINIOS_ARCH_NAME "\n");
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
