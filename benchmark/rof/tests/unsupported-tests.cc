/**
 * @file unsupported-tests.cc
 * @brief Verify the public API without requiring threads, exceptions or a host filesystem.
 */

#include "run-tests.h"
#include "rof.h"

#include <array>

namespace {

/**
 * @brief Check the exact portable error, including its category.
 * @tparam T Successful result type.
 * @param result Operation attempted without a backend.
 * @return True when the operation reports the expected error.
 */
template <class T>
bool IsUnsupported(const XOS::Rof::Result<T>& result) {
    return !result && result.GetError() == std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Exercise every entry point available without an open archive or file.
 * @return Zero if the backend has no side effects and always reports unsupported.
 */
int XOS::Rof::Tests::RunRofTests() {
    if (IsCurrentSystemSupported() != SystemSupport::UNSUPPORTED ||
        !IsUnsupported(PackDirectory(".", "archive.rof")) ||
        !IsUnsupported(PackDirectory(".", "raw.rof", Compression::NONE)) ||
        !IsUnsupported(DumpArchive("archive.rof", "out")) ||
        !IsUnsupported(Archive::Open("archive.rof"))) {
        return 1;
    }

    /*
     * The singleton remains accessible. Even a root query must report missing support.
     */
    auto& files = FileSystem::Instance();
    if (&files != &FileSystem::Instance() ||
        !IsUnsupported(files.MountArchive("/", "archive.rof")) ||
        !IsUnsupported(files.MountDirectory("assets", ".")) || !IsUnsupported(files.Unmount("/")) ||
        !IsUnsupported(files.GetInfo("/")) || !IsUnsupported(files.OpenFile("data")) ||
        !IsUnsupported(files.ReadFile("/data", 1)) || !IsUnsupported(files.List())) {
        return 2;
    }

    /*
     * A failed read or walk must leave caller-owned state untouched.
     */
    std::array<std::uint8_t, 1> output{42};
    bool                        visited = false;
    const auto                  walk    = files.Walk("/", [&](const DirectoryEntry&) {
        visited = true;
        return true;
    });
    if (!IsUnsupported(files.ReadAt("data", 0, output)) || output.front() != 42 ||
        !IsUnsupported(walk) || visited) {
        return 3;
    }
    return 0;
}

#ifndef XOS_ROF_TEST_UIKIT_APP
/**
 * @brief Run the unsupported-backend checks from a command-line executable.
 * @return Status of the shared test suite.
 */
int main() {
    return XOS::Rof::Tests::RunRofTests();
}
#endif
