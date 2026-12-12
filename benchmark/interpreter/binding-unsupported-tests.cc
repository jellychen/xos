/**
 * @file binding-unsupported-tests.cc
 * @brief Verifies the complete extension startup path without a V8 dependency.
 */

#include <components/interpreter-binding/interpreter-binding.h>
#include <components/interpreter-binding/performance/performance.h>
#include <components/interpreter/interpreter.h>

#include <string_view>

/**
 * @brief Check support queries and both registration paths on inactive contexts.
 * @return Zero when every call reports UNSUPPORTED and the sink was never invoked.
 */
int main() {
    /**
     * @brief Expected result for the engine and all extensions.
     */
    constexpr auto kUnsupported = XOS::SystemSupport::UNSUPPORTED;
    if (XOS::Interpreter::IsCurrentSystemSupported() != kUnsupported ||
        XOS::InterpreterBinding::IsCurrentSystemSupported() != kUnsupported) {
        return 1;
    }

    /**
     * @brief Independent startup contexts and a callback that detects unwanted output.
     */
    XOS::Interpreter::Interpreter interpreter;
    auto                          sibling = interpreter.CreateContext();
    bool                          logged  = false;
    const auto                    sink = [&](std::string_view, std::string_view) { logged = true; };
    if (XOS::InterpreterBinding::InstallAll(interpreter, sink) != kUnsupported ||
        XOS::InterpreterBinding::Console::Install(sibling, sink) != kUnsupported ||
        XOS::InterpreterBinding::Performance::Install(sibling) != kUnsupported ||
        XOS::InterpreterBinding::InstallAll(interpreter) != kUnsupported || logged) {
        return 1;
    }
    return 0;
}
