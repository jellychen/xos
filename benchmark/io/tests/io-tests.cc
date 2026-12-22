/**
 * @file io-tests.cc
 * @brief Runs native I/O tests as independent xmake cases.
 */

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <windows.h>
#include <components/io/position.h>
#endif
#include "test-support.h"

#include <cstdio>

static_assert(XOS::IO::TextOptions{}.errors_ == XOS::IO::ErrorPolicy::STRICT_ERRORS);
static_assert(XOS::IO::ErrorPolicy::IGNORE_ERRORS != XOS::IO::ErrorPolicy::STRICT_ERRORS);

namespace {

/**
 * @brief Maps a command-line case name to a native test function.
 */
struct Case {
    /**
     * @brief Name accepted by this executable.
     */
    std::string_view name_;

    /**
     * @brief Function to execute.
     */
    void (*run_)();
};

/**
 * @brief Case names registered in benchmark/io/xmake.lua.
 */
constexpr Case kCases[] = {
    {         "io",      XOS::IO::Test::TestMemory},
    {   "buffered",    XOS::IO::Test::TestBuffered},
    {"nonblocking", XOS::IO::Test::TestNonblocking},
    {       "text",        XOS::IO::Test::TestText},
    {      "files",       XOS::IO::Test::TestFiles},
};

}  // namespace

/**
 * @brief Select and run one release test.
 * @param argc Number of arguments.
 * @param argv Executable name followed by an optional case name.
 * @return Zero for success, one for failed assertions, or two for an invalid selection.
 */
int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "io";
    for (const auto& test : kCases) {
        if (test.name_ == name && argc <= 2) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            try {
                test.run_();
                return 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s\n", error.what());
                return 1;
            }
#else
            test.run_();
            return 0;
#endif
        }
    }
    std::fputs("unknown I/O test case\n", stderr);
    return 2;
}
