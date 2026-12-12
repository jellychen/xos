/**
 * @file portable-tests.cc
 * @brief Checks INI loading on targets with restricted file access or exception support.
 */

#include "components/ini/ini.h"

#include <cstdio>

namespace {

/**
 * @brief Validate status reporting without relying on a writable directory.
 * @param fixture Optional path to a host-provided INI file containing "key=file".
 * @return Zero on success or a nonzero code identifying the failed check.
 */
int TestLoading(const char* fixture) {
    using Status = XOS::Ini::LoadStatus;

    XOS::Ini ini;
    if (ini.Load("[app]\nkey=memory\nempty=\nport=8080\nflag=no\ntime=1.25e2\nbad=12x") !=
            Status::LOADED ||
        ini.Get("app", "key") != "memory" || ini.Get("app", "empty").value_or("missing") != "" ||
        ini.Get("app", "missing").value_or("default") != "default") {
        return 1;
    }
    if (ini.Get<int>("app", "port", 80) != 8080 || ini.Get<bool>("app", "flag", true) ||
        ini.Get<double>("app", "time") != 125.0 || ini.Get<long double>("app", "time") != 125.0L ||
        ini.Get<float>("app", "bad") || ini.Get("app", "missing", "fallback") != "fallback") {
        return 8;
    }

    // Check that a failed reload preserves both the snapshot and previously borrowed views.
    const auto value = ini.Get("app", "key");
#if !defined(__cpp_exceptions) && !defined(_CPPUNWIND)
    if (ini.Load("key=new\n[broken") != Status::INVALID_INPUT) {
        return 2;
    }
#endif

#if defined(XOS_INI_TEST_MEMORY_ONLY) || !defined(__cpp_lib_filesystem)
    const auto path = fixture ? fixture : "unused.ini";
    if (XOS::Ini::IsCurrentSystemSupported() != XOS::SystemSupport::PARTIALLY_SUPPORTED ||
        ini.LoadFile(path) != Status::UNSUPPORTED) {
        return 3;
    }
#else
    if (XOS::Ini::IsCurrentSystemSupported() != XOS::SystemSupport::SUPPORTED) {
        return 4;
    }
#if !defined(__cpp_exceptions) && !defined(_CPPUNWIND)
    // The empty path cannot identify a readable file, even with a preopened directory.
    if (ini.LoadFile("") != Status::IO_ERROR) {
        return 5;
    }
#endif
#endif
    if (value != "memory" || ini.Get("app", "key") != value) {
        return 6;
    }
#if !defined(XOS_INI_TEST_MEMORY_ONLY) && defined(__cpp_lib_filesystem)
    if (fixture && (ini.LoadFile(fixture) != Status::LOADED || ini.Get("key") != "file")) {
        return 7;
    }
#endif
    return 0;
}

}  // namespace

/**
 * @brief Run portable checks with an optional fixture in an accessible directory.
 * @param argc Number of arguments including the program name.
 * @param argv Argument strings borrowed for this call.
 * @return Zero on success or the failed check number.
 */
int main(int argc, char** argv) {
    const int result = TestLoading(argc > 1 ? argv[1] : nullptr);
    if (result != 0) {
        std::fprintf(stderr, "INI portable check %d failed\n", result);
    }
    return result;
}
