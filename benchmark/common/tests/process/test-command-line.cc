/**
 * @file test-command-line.cc
 * @brief Exercises Common's process contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/process/command-line.h"

#include <array>
#include <span>
#include <string_view>

using namespace std::string_view_literals;

namespace XOS::Common::Tests {

/**
 * @brief Check switch parsing, positional ordering and repeated switches.
 */
void TestCommandLine() {
    const CommandLine empty(std::span<const std::string_view>{});
    CHECK(empty.GetProgram().empty());
    CHECK(empty.GetArguments().empty() && !empty.FindSwitch("backend"));

    constexpr std::array kArguments{
        "app"sv,
        "model.glb"sv,
        "--software"sv,
        "--backend=first"sv,
        "--backend=key=value"sv,
        "--=invalid"sv,
        "--"sv,
        "--software=0"sv,
    };
    const XOS::Common::CommandLine command(kArguments);
    CHECK(command.GetProgram() == "app");
    CHECK(command.FindSwitch("software") == ""sv);
    CHECK(command.FindSwitch("backend") == "key=value"sv);
    CHECK(!command.FindSwitch("Software"));
    const auto arguments = command.GetArguments();
    CHECK(
        arguments.size() == 3 && arguments[0] == "model.glb" && arguments[1] == "--=invalid" &&
        arguments[2] == "--software=0");
}

}  // namespace XOS::Common::Tests
