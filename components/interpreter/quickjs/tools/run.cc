/**
 * @file run.cc
 * @brief Execute an application-provided QuickJS script binary.
 */

#include "../../interpreter.h"
#ifdef XOS_QJS_TOOL_BINDINGS
#include "../../../interpreter-binding/interpreter-binding.h"
#endif

#include <cstdio>
#include <stdexcept>

/**
 * @brief Run one trusted bytecode file, forwarding script exceptions to standard error.
 * @param argc Number of command-line arguments including the executable.
 * @param argv Borrowed platform-native argument strings.
 * @return Zero on success, one for a script or file error, two for invalid usage.
 */
#if defined(_WIN32) && !defined(__MINGW32__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    /**
     * @brief Explicit help requests succeed without reading a script.
     */
    const bool help = argc == 2 && std::filesystem::path(argv[1]) == "--help";
    if (argc != 2 || help) {
        std::fputs("Usage: qjs_run input.qjbc\n", stderr);
        return help ? 0 : 2;
    }
    try {
        /**
         * @brief Local context kept alive through execution and pending jobs.
         */
        XOS::Interpreter::Interpreter js;
#ifdef XOS_QJS_TOOL_BINDINGS
        XOS::InterpreterBinding::InstallAll(js);
#endif
        if (js.RunBytecodeFile(argv[1]) != XOS::SystemSupport::SUPPORTED) {
            throw std::runtime_error("bytecode execution unsupported");
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "qjs_run: %s\n", error.what());
        return 1;
    }
}
