/**
 * @file main.cc
 * @brief Verifies the installed SDK without using workspace headers or build targets.
 */

#include <ipc/ipc.h>

#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

/**
 * @brief Verifies the installed public APIs are linked and report the selected backend.
 * @return Zero for valid support or unsupported semantics.
 */
int main() {
    using XOS::Common::Deadline;
    using namespace XOS::Ipc;
    const auto invalid   = Endpoint::Named("..");
    const auto listener  = Listener::Bind(invalid);
    const auto channel   = Channel::Connect(invalid, Deadline::After(1s));
    const auto waiting   = Channel::ConnectWhenReady(invalid, Deadline::After(1s));
    const bool supported = IsSupported();
    const auto expected =
        supported ? std::errc::invalid_argument : std::errc::operation_not_supported;
    const auto category = supported ? ErrorKind::INVALID_ADDRESS : ErrorKind::UNSUPPORTED;
    const bool valid =
        !listener && listener.GetError() == expected && !channel &&
        channel.GetError() == expected && !waiting && waiting.GetError() == expected &&
        ClassifyError(waiting.GetError()) == category && !DescribeError(waiting.GetError()).empty();
    std::cout << (valid ? "IPC installed SDK passed\n" : "IPC installed SDK failed\n");
    return valid ? 0 : 1;
}
