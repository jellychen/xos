/**
 * @file support-tests.cc
 * @brief Checks engine and optional debugger support without loading either backend.
 */

#include <components/interpreter/interpreter.h>

#if defined(XOS_INTERPRETER_TEST_INSPECTOR)
#include <components/interpreter/inspector/system-support.h>
#endif

#include <cstdio>

namespace {

/**
 * @brief Verify that a component reports the support advertised by its build.
 * @param name Component name used in diagnostics.
 * @param actual Reported support level.
 * @param hasBackend Whether the build selected a native backend.
 * @return True if the reported support is correct.
 */
bool CheckSupport(const char* name, XOS::SystemSupport actual, bool hasBackend) {
    const auto expected =
        hasBackend ? XOS::SystemSupport::SUPPORTED : XOS::SystemSupport::UNSUPPORTED;
    if (actual != expected) {
        std::fprintf(stderr, "%s reported an unexpected support level\n", name);
        return false;
    }
    std::printf("%s: %s\n", name, hasBackend ? "supported" : "unsupported");
    return true;
}

}  // namespace

/**
 * @brief Exercise the public support queries without starting a runtime or opening sockets.
 * @return Zero when all configured support levels agree with the build.
 */
int main() {
    using XOS::Interpreter::Backend;

    /**
     * @brief Compare public startup queries against the backend selected by the build.
     */
    constexpr auto kExpected = XOS_INTERPRETER_HAS_QUICKJS ? Backend::QUICKJS
                               : XOS_INTERPRETER_HAS_V8    ? Backend::V8
                                                           : Backend::UNSUPPORTED;
    if (XOS::Interpreter::GetBackend() != kExpected ||
        bool(XOS_INTERPRETER_AVAILABLE) != (kExpected != Backend::UNSUPPORTED)) {
        std::fputs("unexpected interpreter backend\n", stderr);
        return 1;
    }
    if (XOS::Interpreter::SupportsBytecode() != (kExpected == Backend::QUICKJS) ||
        XOS::Interpreter::Interpreter::SupportsBytecode() != XOS::Interpreter::SupportsBytecode()) {
        std::fputs("unexpected bytecode capability\n", stderr);
        return 1;
    }
    if (XOS::Interpreter::Interpreter::SupportsBufferAccess() !=
            XOS::Interpreter::SupportsBufferAccess() ||
        (kExpected == Backend::V8 && !XOS::Interpreter::SupportsBufferAccess()) ||
        (kExpected == Backend::UNSUPPORTED && XOS::Interpreter::SupportsBufferAccess()) ||
        (XOS::Interpreter::SupportsSharedBuffer() && !XOS::Interpreter::SupportsBufferAccess())) {
        std::fputs("unexpected buffer access capability\n", stderr);
        return 1;
    }
    if (XOS::Interpreter::Interpreter::SupportsSharedBuffer() !=
            XOS::Interpreter::SupportsSharedBuffer() ||
        (kExpected == Backend::UNSUPPORTED && XOS::Interpreter::SupportsSharedBuffer())) {
        std::fputs("unexpected shared storage capability\n", stderr);
        return 1;
    }
    const bool engine = CheckSupport(
        "interpreter",
        XOS::Interpreter::IsCurrentSystemSupported(),
        XOS_INTERPRETER_HAS_V8 || XOS_INTERPRETER_HAS_QUICKJS);
#if defined(XOS_INTERPRETER_TEST_INSPECTOR)
    const bool inspector = CheckSupport(
        "inspector",
        XOS::Interpreter::Inspector::IsCurrentSystemSupported(),
        XOS_INTERPRETER_HAS_INSPECTOR);
    return engine && inspector ? 0 : 1;
#else
    return engine ? 0 : 1;
#endif
}
