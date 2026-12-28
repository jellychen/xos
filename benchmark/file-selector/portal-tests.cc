/**
 * @file portal-tests.cc
 * @brief Exercises the Unix backend against the local protocol fixture.
 */

#include "../../components/file-selector/file-selector.h"

#include <string_view>

/**
 * @brief Run one portable picker call against the synthetic session.
 * @param argc Argument count including the test name.
 * @param argv Scenario chosen by the fixture.
 * @return Zero when the paths or portable error match the scenario.
 * @throws std::bad_alloc If test resources cannot be allocated.
 */
int main(int argc, char** argv) {
    using namespace XOS::FileSelector;
    if (argc != 2) {
        return 1;
    }

    /*
     * Older portals must fail before OpenFile is sent for a folder.
     */
    const std::string_view scenario(argv[1]);
    if (scenario == "old" || scenario == "folder") {
        const auto result = SelectFolder();
        if (scenario == "old") {
            return !result && result.GetError() == std::errc::operation_not_supported ? 0 : 1;
        }
        return result && result.GetValue() == "/tmp/folder" ? 0 : 1;
    }
    if (scenario == "cancel") {
        const auto result = SelectFile();
        return !result && result.GetError() == std::errc::operation_canceled ? 0 : 1;
    }

    /*
     * Check both decoded names, including percent escapes and a literal plus.
     */
    const auto result = SelectFiles({
        {"*.Tar.gz", ".PNG"},
        "选择", "/tmp"
    });
    if (scenario == "disconnect") {
        return !result && result.GetError() == std::errc::connection_aborted ? 0 : 1;
    }
    if (scenario == "bad") {
        return !result && result.GetError() == std::errc::protocol_error ? 0 : 1;
    }
    return result && result.GetValue().size() == 2 && result.GetValue()[0] == "/tmp/a b+.PNG" &&
                   result.GetValue()[1] == "/tmp/猫.tar.gz"
               ? 0
               : 1;
}
