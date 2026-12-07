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
        /** @brief Test modes use ephemeral ports and a short debugger timeout. */
        const std::string_view mode         = argc > 1 ? argv[1] : "";
        const bool             test         = mode.starts_with("--");
        const bool             pollWhenIdle = mode == "--idle" || mode == "--shared-context";
        const bool runImmediately = mode == "--unattached" || pollWhenIdle || mode == "--restart";

        /** @brief Idle completion flag outlives its bound native callback. */
        bool idleDone    = false;
        auto root        = mode == "--shared-context" ? std::make_unique<Interpreter>() : nullptr;
        auto interpreter = root ? root->CreateContext() : Interpreter();
        interpreter.Bind("START", 40)
            .Bind(
                "settings",
                {
                    {"step", 1}
        })
            .Bind(
                "host",
                {{"add", [](int left, int right) { return left + right; }},
                 {"report", [](int total) { std::printf("host.report(%d)\n", total); }}});

        /** @brief Separately owned debugger with bounded startup and pause timeouts. */
        const ServerOptions options{
            .port_ = static_cast<std::uint16_t>(test ? 0 : 9229),
            .break_on_start_timeout_ =
                mode == "--wait-timeout" ? 600ms : (runImmediately ? 0s : (test ? 3s : 180s)),
            .pause_timeout_ = mode == "--timeout" ? 600ms : (test ? 15s : 120s)};
        std::optional<Server> debugger(std::in_place, root ? *root : interpreter, options);
        if (root) {
            root->Bind("rootOnly", 42);
            bool rejected = false;
            try {
                Server duplicate(interpreter, options);
            } catch (const std::runtime_error& error) {
                rejected = std::string_view(error.what()).find("already attached") !=
                           std::string_view::npos;
            }
            if (!rejected) {
                throw std::runtime_error("a second debugger attached to the same isolate");
            }
            debugger.reset();
            debugger.emplace(interpreter, options);
            if (root->Evaluate<int>("rootOnly") != 42) {
                throw std::runtime_error("debugger handoff changed the sibling context");
            }
            root.reset();
        }
        if (mode == "--restart") {
            /** @brief Port reused after the first debugger is destroyed. */
            const auto port = debugger->GetPort();
            debugger.reset();
            if (interpreter.EvaluateAs<int>("START + 2") != 42) {
                throw std::runtime_error("interpreter did not run after debugger destruction");
            }
            debugger.emplace(interpreter, port);
        }
        std::printf("PORT %u\n", static_cast<unsigned>(debugger->GetPort()));
        std::printf("WS %s\n", debugger->GetWebSocketUrl().c_str());
        std::fflush(stdout);

        if (pollWhenIdle) {
            interpreter.Bind("finishIdle", [&] { idleDone = true; });

            /** @brief Fails the fixture if the host's idle loop did not receive a debugger command.
             */
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while (!idleDone && std::chrono::steady_clock::now() < deadline) {
                debugger->Poll();
                std::this_thread::sleep_for(10ms);
            }
            if (!idleDone) {
                throw std::runtime_error("debugger did not finish the idle poll");
            }
        }

        /** @brief Named script and source locations used by the protocol stepping tests. */
        const auto result = interpreter.EvaluateAs<int>(
            "function plusOne(value) {\n"
            "  return host.add(value, settings.step);\n"
            "}\n"
            "let total = plusOne(START);\n"
            "total = host.add(total, settings.step);\n"
            "host.report(total);\n"
            "total;\n",
            "inspect-demo.js");
        if (mode == "--native-pause" && interpreter.EvaluateAs<int>("40 + 2") != result) {
            throw std::runtime_error("the next script did not return the expected result");
        }
        std::printf("RESULT %d\n", result);
        return result == 42 ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
