/**
 * @file tests.cc
 * @brief Exercises initialization and optional child-process crash capture.
 */

#include "components/crash-catcher/crash-catcher.h"

#include <cstdlib>
#include <exception>
#include <string_view>

/**
 * @brief Checks retry and idempotence, with fatal paths reserved for the subprocess test.
 * @param argc Argument count including the executable.
 * @param argv Optional capture mode and database path.
 * @return Zero on success or a diagnostic exit code on failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::CrashCatcher;

    /*
     * Keep normal tests inside the disposable build tree.
     */
    const auto root      = std::getenv("NXR_TEST_RUN_DIR");
    const auto directory = argc == 3 ? std::filesystem::path(argv[2])
                                     : std::filesystem::path(root ? root : ".") / "test-reports";
    if (Start({}) || Start(directory, directory / "missing") || !Start(directory) ||
        !Start(directory)) {
        return 1;
    }

    /*
     * Normal test discovery must never terminate the test process abnormally.
     */
    if (argc == 3 && std::string_view(argv[1]) == "capture") {
        if (!HasCrashpad()) {
            std::terminate();
        }
#ifdef _MSC_VER
        __debugbreak();
#else
        __builtin_trap();
#endif
    }
    return 0;
}
