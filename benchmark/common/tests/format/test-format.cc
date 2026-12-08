/**
 * @file test-format.cc
 * @brief Exercises Common's bundled {fmt} API.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/format/fmt/args.h"
#include "../../../../common/format/fmt/chrono.h"
#include "../../../../common/format/format.h"

#include <array>
#include <chrono>
#include <iterator>
#include <locale>
#include <string>
#include <string_view>

namespace XOS::Common::Tests {

/**
 * @brief Verify checked literals, bounded output and runtime format arguments.
 */
void TestFormat() {
    CHECK(Common::Format("{} = {:.2f}", "pi", 3.14159) == "pi = 3.14");
    CHECK(Common::Format("{:%H:%M:%S}", std::chrono::seconds{3661}) == "01:01:01");
    CHECK(Common::Format(std::locale::classic(), "{:L}", 1234) == "1234");
    CHECK(Common::Format(Fmt::runtime("{:x}"), 255) == "ff");
    CHECK(Common::formatted_size("{:04}", 7) == 4);

    // Verify the output iterator and the untouched byte after the write limit.
    std::array<char, 4> buffer{'?', '?', '?', '?'};
    const auto          result = Common::format_to_n(buffer.begin(), 3, "{}", "hello");
    CHECK(result.out == buffer.begin() + 3);
    CHECK(result.size == 5);
    CHECK(std::string_view(buffer.data(), buffer.size()) == "hel?");

    // Use a borrowed argument in a runtime-selected template.
    const std::string                                  name = "Common";
    Fmt::dynamic_format_arg_store<Fmt::format_context> values;
    values.push_back(Fmt::arg("name", std::string_view(name)));
    CHECK(Common::vformat("Hello {name}", values) == "Hello Common");

    // Appending directly preserves the destination's existing contents.
    std::string destination = "value=";
    Common::format_to(std::back_inserter(destination), Fmt::runtime("{:x}"), 255);
    CHECK(destination == "value=ff");

    // An invalid runtime template must surface the upstream error type.
    bool rejected = false;
    try {
        static_cast<void>(Common::vformat("{", values));
    } catch (const Fmt::format_error&) {
        rejected = true;
    }
    CHECK(rejected);
}

}  // namespace XOS::Common::Tests
