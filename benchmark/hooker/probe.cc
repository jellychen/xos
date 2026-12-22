/**
 * @file probe.cc
 * @brief Verifies native startup and offers a manual input smoke test.
 */

#if defined(_WIN32)
// Exercise the public header with the Windows SDK's min/max macros in scope.
#include <windows.h>
#endif
#include <components/hooker/hooker.h>

#include <chrono>
#include <iostream>
#include <string_view>

/**
 * @brief Open the native hook and optionally observe input for ten seconds.
 * @param argc Number of command-line arguments.
 * @param argv Pass --check to verify startup without requiring interactive input.
 * @return Zero for clean capture or an expected environment limitation in check mode.
 */
int main(int argc, char** argv) {
    using namespace XOS::Hooker;
    using namespace std::chrono_literals;

    const bool checkOnly = argc == 2 && std::string_view(argv[1]) == "--check";
    const auto support   = IsCurrentSystemSupported();
    auto       opened    = Hook::Start();

    // A build without capture support must refuse startup with the matching diagnostic.
    if (support == XOS::SystemSupport::UNSUPPORTED &&
        (opened || opened.GetError().code_ != ErrorCode::UNSUPPORTED)) {
        std::cerr << "The input hook disagreed with its build support classification.\n";
        return 1;
    }
    if (!opened) {
        const auto& error = opened.GetError();
        std::cerr << error.message_ << " [" << error.native_code_ << "]\n";
        const bool environmentLimitation = error.code_ == ErrorCode::PERMISSION_DENIED ||
                                           error.code_ == ErrorCode::SESSION_UNAVAILABLE ||
                                           error.code_ == ErrorCode::UNSUPPORTED;
        return checkOnly && environmentLimitation ? 0 : 1;
    }
    auto& hook = *opened.GetValue();
    if (checkOnly) {
        hook.Stop();
        const auto stopped = hook.Next(0ms);
        return !stopped && stopped.GetError().code_ == ErrorCode::STOPPED ? 0 : 1;
    }

    const auto  deadline = std::chrono::steady_clock::now() + 10s;
    std::size_t count    = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto next = hook.Next(100ms);
        if (!next) {
            std::cerr << next.GetError().message_ << '\n';
            if (next.GetError().code_ == ErrorCode::QUEUE_OVERFLOW) {
                continue;
            }
            return 1;
        }
        if (next.GetValue()) {
            ++count;
        }
    }
    std::cout << "Received " << count << " events.\n";
    return count == 0 ? 1 : 0;
}
