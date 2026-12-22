/**
 * @file windows-runtime-tests.cc
 * @brief Check Windows error mapping and reactor notifications without a network.
 */

#include <lanhello/io-wakeup.h>
#include <lanhello/network-error.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <thread>

int main() try {
    using namespace XOS::LanHello::Detail;
    using namespace std::chrono_literals;

    if (NetworkError(ERROR_CALL_NOT_IMPLEMENTED) != std::errc::operation_not_supported ||
        NetworkError(ERROR_NOT_SUPPORTED) != std::errc::operation_not_supported ||
        NetworkError(ERROR_ACCESS_DENIED) != std::errc::permission_denied ||
        NetworkError(ERROR_BUFFER_OVERFLOW) !=
            std::error_code(ERROR_BUFFER_OVERFLOW, std::system_category())) {
        std::fprintf(stderr, "Unexpected IP Helper error classification\n");
        return 1;
    }

    // Do not call WSAStartup here. The library owns its Winsock lifetime.
    IoWakeup wake;
    DWORD flags = 0;
    if (!GetHandleInformation(wake.Handle(), &flags) ||
        (flags & HANDLE_FLAG_INHERIT)) {
        std::fprintf(stderr, "Wake event is invalid or inheritable\n");
        return 2;
    }

    std::vector<Transport> sockets;
    for (int round = 0; round < 8; ++round) {
        const auto start = std::chrono::steady_clock::now();
        std::jthread sender([&wake] {
            std::this_thread::sleep_for(5ms);
            wake.Signal();
        });
        if (Transport::Receive(sockets, 2s, {}, &wake) ||
            std::chrono::steady_clock::now() - start >= 1s) {
            std::fprintf(stderr, "Missed notification in round %d\n", round);
            return 3;
        }
        sender.join();
        if (WaitForSingleObject(wake.Handle(), 0) != WAIT_TIMEOUT) {
            std::fprintf(stderr, "Reactor did not drain notification in round %d\n", round);
            return 4;
        }
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 5;
}
