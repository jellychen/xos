/**
 * @file inspect-demo.cc
 * @brief Starts a local target for Chrome single-step debugging and protocol smoke tests.
 */

#include <components/interpreter/inspector/server.h>
#include <components/interpreter/interpreter.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

/**
 * @brief Command-line modes shared with the DevTools test driver.
 */
constexpr char kModePrefix[]        = "--";
constexpr char kInteractiveMode[]   = "--interactive";
constexpr char kIdleMode[]          = "--idle";
constexpr char kSharedContextMode[] = "--shared-context";
constexpr char kUnattachedMode[]    = "--unattached";
constexpr char kRestartMode[]       = "--restart";
constexpr char kWaitTimeoutMode[]   = "--wait-timeout";
constexpr char kTimeoutMode[]       = "--timeout";
constexpr char kNativePauseMode[]   = "--native-pause";

/**
 * @brief Bindings used by the named script and debugger expressions.
 */
constexpr char kStart[]      = "START";
constexpr char kSettings[]   = "settings";
constexpr char kStep[]       = "step";
constexpr char kHost[]       = "host";
constexpr char kAdd[]        = "add";
constexpr char kReport[]     = "report";
constexpr char kRootOnly[]   = "rootOnly";
constexpr char kFinishIdle[] = "finishIdle";

/**
 * @brief Output formats for the test driver and interactive sessions.
 */
constexpr char kPortFormat[]      = "PORT %u\n";
constexpr char kWebSocketFormat[] = "WS %s\n";
constexpr char kResultFormat[]    = "RESULT %d\n";
constexpr char kReportFormat[]    = "host.report(%d)\n";
constexpr char kErrorFormat[]     = "%s\n";

/**
 * @brief Expected attachment error and fixture failure messages.
 */
constexpr char kAlreadyAttached[]        = "already attached";
constexpr char kDuplicateDebuggerError[] = "a second debugger attached to the same isolate";
constexpr char kContextError[]           = "debugger handoff changed the sibling context";
constexpr char kRestartError[]           = "interpreter did not run after debugger destruction";
constexpr char kIdleError[]              = "debugger did not finish the idle poll";
constexpr char kNextScriptError[]        = "the next script did not return the expected result";

/**
 * @brief Script name and expressions for restart and pause checks.
 */
constexpr char kScriptName[]        = "inspect-demo.js";
constexpr char kRestartExpression[] = "START + 2";
constexpr char kNextExpression[]    = "40 + 2";

/**
 * @brief Keep these line numbers aligned with the DevTools stepping tests.
 */
constexpr char kDemoSource[] =
    "function plusOne(value) {\n"
    "  return host.add(value, settings.step);\n"
    "}\n"
    "let total = plusOne(START);\n"
    "total = host.add(total, settings.step);\n"
    "host.report(total);\n"
    "total;\n";

}  // namespace

/**
 * @brief Run a small named script with optional debugger startup gating.
 * @param argc Command argument count.
 * @param argv Command arguments selecting a smoke test mode or the interactive demo.
 * @return Zero if the script finished successfully.
 */
int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    using XOS::Interpreter::Interpreter;
    using XOS::Interpreter::Inspector::Server;
    using XOS::Interpreter::Inspector::ServerOptions;

    try {
        /*
         * Manual sessions and protocol tests can run side by side on assigned ports.
         * Idle and restart tests drive the server without blocking the first script.
         */
        const std::string_view mode = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
        const bool             interactive  = mode == kInteractiveMode;
        const bool             test         = mode.starts_with(kModePrefix) && !interactive;
        const bool             pollWhenIdle = mode == kIdleMode || mode == kSharedContextMode;
        const bool runImmediately = mode == kUnattachedMode || pollWhenIdle || mode == kRestartMode;

        /*
         * The completion flag outlives its native callback. Only the context handoff
         * test needs a second global environment on the same heap.
         */
        bool idleDone = false;
        auto root     = mode == kSharedContextMode ? std::make_unique<Interpreter>() : nullptr;

        /*
         * Separate returns avoid a copy of the non-movable interpreter on MSVC.
         */
        auto interpreter = [&root] {
            if (root) {
                return root->CreateContext();
            }
            return Interpreter();
        }();
        interpreter.Bind(kStart, 40)
            .Bind(
                kSettings,
                {
                    {kStep, 1}
        })
            .Bind(
                kHost,
                {{kAdd, [](int left, int right) { return left + right; }},
                 {kReport, [](int total) { std::printf(kReportFormat, total); }}});

        /*
         * Leave 30 minutes per manual pause while keeping the automatic tests short.
         * The optional owner releases the old server before a restart on the same port.
         */
        const ServerOptions options{
            .port_ = static_cast<std::uint16_t>(test || interactive ? 0 : 9229),
            .break_on_start_timeout_ =
                mode == kWaitTimeoutMode ? 600ms : (runImmediately ? 0s : (test ? 3s : 180s)),
            .pause_timeout_ =
                interactive ? 30min : (mode == kTimeoutMode ? 600ms : (test ? 15s : 120s))};
        std::optional<Server> debugger(std::in_place, root ? *root : interpreter, options);
        if (root) {
            root->Bind(kRootOnly, 42);
            bool rejected = false;
            try {
                Server duplicate(interpreter, options);
            } catch (const std::runtime_error& error) {
                rejected =
                    std::string_view(error.what()).find(kAlreadyAttached) != std::string_view::npos;
            }
            if (!rejected) {
                throw std::runtime_error(kDuplicateDebuggerError);
            }
            debugger.reset();
            debugger.emplace(interpreter, options);
            if (root->Evaluate<int>(kRootOnly) != 42) {
                throw std::runtime_error(kContextError);
            }
            root.reset();
        }
        if (mode == kRestartMode) {
            /*
             * Reusing the original port checks that shutdown released the listener.
             */
            const auto port = debugger->GetPort();
            debugger.reset();
            if (interpreter.EvaluateAs<int>(kRestartExpression) != 42) {
                throw std::runtime_error(kRestartError);
            }
            debugger.emplace(interpreter, port);
        }
        std::printf(kPortFormat, static_cast<unsigned>(debugger->GetPort()));
        std::printf(kWebSocketFormat, debugger->GetWebSocketUrl().c_str());
        std::fflush(stdout);

        if (pollWhenIdle) {
            interpreter.Bind(kFinishIdle, [&] { idleDone = true; });

            /*
             * Limit the wait for the debugger to call the idle callback.
             */
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while (!idleDone && std::chrono::steady_clock::now() < deadline) {
                debugger->Poll();
                std::this_thread::sleep_for(10ms);
            }
            if (!idleDone) {
                throw std::runtime_error(kIdleError);
            }
        }

        const auto result = interpreter.EvaluateAs<int>(kDemoSource, kScriptName);
        if (mode == kNativePauseMode && interpreter.EvaluateAs<int>(kNextExpression) != result) {
            throw std::runtime_error(kNextScriptError);
        }
        std::printf(kResultFormat, result);
        return result == 42 ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, kErrorFormat, error.what());
        return 1;
    }
}
