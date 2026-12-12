/**
 * @file compile.cc
 * @brief Compile a JavaScript source file to version-specific QuickJS-NG script bytecode.
 */

#include "../../interpreter.h"

#include <cstdio>
#include <fstream>
#include <random>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;

/**
 * @brief Publish a complete binary file in one rename and clean up any interrupted write.
 * @param output Destination bytecode path.
 * @param bytes Borrowed compiled script.
 * @throws std::runtime_error If the binary cannot be staged or published.
 */
void Write(const fs::path& output, std::span<const std::byte> bytes) {
    /**
     * @brief Unique staging directory on the destination filesystem.
     */
    auto temporary = output;
    temporary += ".tmp-" + std::to_string(std::random_device{}());
    if (!fs::create_directory(temporary)) {
        throw std::runtime_error("cannot prepare output directory");
    }

    /**
     * @brief Binary path and cleanup status used on all exits.
     */
    const auto      staging = temporary / "script.qjbc";
    std::error_code ignored;
    try {
        /**
         * @brief Binary output checked after closing to catch partial writes.
         */
        std::ofstream stream(staging, std::ios::binary);
        stream.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (!stream) {
            throw std::runtime_error("cannot write bytecode");
        }
        fs::rename(staging, output);
    } catch (...) {
        fs::remove(staging, ignored);
        fs::remove(temporary, ignored);
        throw;
    }
    fs::remove(temporary, ignored);
}

}  // namespace

/**
 * @brief Compile one source file without executing it.
 * @param argc Number of command-line arguments including the executable.
 * @param argv Borrowed platform-native argument strings.
 * @return Zero on success, one for a script or file error, two for invalid usage.
 */
#if defined(_WIN32) && !defined(__MINGW32__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3) {
        std::fputs("Usage: qjs_compile input.js output.qjbc\n", stderr);
        return argc == 2 && fs::path(argv[1]) == "--help" ? 0 : 2;
    }
    try {
        /**
         * @brief Native paths checked for aliases before writing any bytes.
         */
        const fs::path input(argv[1]);
        const fs::path output(argv[2]);
        if (fs::exists(output) && fs::equivalent(input, output)) {
            throw std::invalid_argument("source and output paths must differ");
        }

        /**
         * @brief Compilation context and owned serialized script.
         */
        XOS::Interpreter::Interpreter js;
        XOS::Interpreter::Bytecode    code;
        if (js.CompileBytecodeFile(input, code) != XOS::SystemSupport::SUPPORTED) {
            throw std::runtime_error("bytecode compilation unsupported");
        }
        Write(output, code);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "qjs_compile: %s\n", error.what());
        return 1;
    }
}
