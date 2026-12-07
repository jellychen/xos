/**
 * @file ipc-bench.cc
 * @brief Measures local round trips between an application and an independent child process.
 */

#include <ipc/ipc.h>

#include <common/functional/scope-exit.h>
#include <common/process/process.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace {

using XOS::Common::Deadline;
using XOS::Common::Process;
using XOS::Common::ScopeExit;
using namespace XOS::Ipc;
using namespace std::chrono_literals;

/**
 * @brief Bounds each request, reply, or child startup independently.
 */
constexpr auto kOperationTimeout = 5s;

/**
 * @brief Extracts the result of a successful operation or stops the benchmark.
 * @param result Owned operation result.
 * @return Owned result payload, or no value for void.
 * @throws std::system_error If the operation failed.
 */
template <class T>
T Take(Result<T> result) {
    if (!result) {
        throw std::system_error(result.GetError());
    }
    return std::move(result).GetValue();
}

/**
 * @brief Echoes payloads until the parent sends an empty end marker.
 * @param endpoint Private address bound by the parent process.
 * @return Zero when the end marker has been consumed.
 */
int Echo(const Endpoint& endpoint) {
    auto peer = Take(Channel::ConnectWhenReady(endpoint, Deadline::After(kOperationTimeout)));
    std::vector<std::uint8_t> message;
    for (;;) {
        const auto deadline = Deadline::After(kOperationTimeout);
        Take(peer.ReceiveInto(message, deadline));
        if (message.empty()) {
            return 0;
        }
        Take(peer.Send(message, deadline));
    }
}

/**
 * @brief Measures one payload size after warming up an independent child process.
 * @param executable Path to this benchmark executable.
 * @param endpoint Private listening address.
 * @param size Payload size in bytes.
 * @param iterations Number of measured round trips.
 */
void Measure(
    const std::filesystem::path& executable,
    const Endpoint&              endpoint,
    std::size_t                  size,
    std::size_t                  iterations) {
    constexpr std::size_t                 kWarmup   = 200;
    auto                                  listener  = Take(Listener::Bind(endpoint));
    const auto                            directory = endpoint.directory_.string();
    const std::array<std::string_view, 3> arguments{"--peer", directory, endpoint.name_};
    auto                                  child = Take(Process::Launch(executable, arguments));
    ScopeExit                             stopChild([&]() noexcept {
        static_cast<void>(child.Terminate());
        static_cast<void>(child.WaitUntil(Deadline::After(2s)));
    });
    auto channel = Take(listener.Accept(Deadline::After(kOperationTimeout)));

    const std::vector<std::uint8_t> payload(size, 42);
    std::vector<std::uint8_t>       reply(size);
    const auto                      exchange = [&] {
        const auto start    = Deadline::Clock::now();
        const auto deadline = Deadline::After(kOperationTimeout, start);
        Take(channel.Send(payload, deadline));
        Take(channel.ReceiveInto(reply, deadline));
        const auto elapsed = Deadline::Clock::now() - start;
        if (reply.size() != payload.size() || reply.front() != payload.front() ||
            reply.back() != payload.back()) {
            throw std::runtime_error("unexpected benchmark payload");
        }
        return std::chrono::duration<double, std::micro>(elapsed).count();
    };
    for (std::size_t index = 0; index < kWarmup; ++index) {
        static_cast<void>(exchange());
    }

    std::vector<double> samples(iterations);
    const auto          started = Deadline::Clock::now();
    for (auto& sample : samples) {
        sample = exchange();
    }
    const std::chrono::duration<double> elapsed = Deadline::Clock::now() - started;
    Take(channel.Send({}, Deadline::After(kOperationTimeout)));
    const auto exit = Take(child.WaitUntil(Deadline::After(kOperationTimeout)));
    stopChild.Release();
    if (exit.kind_ != Process::ExitKind::EXITED || exit.code_ != 0) {
        throw std::runtime_error("IPC benchmark child exited unsuccessfully");
    }

    std::ranges::sort(samples);
    constexpr double kBytesPerMebibyte = 1024.0 * 1024.0;
    const double     measured          = static_cast<double>(iterations);
    const double     microseconds      = elapsed.count() * 1e6 / measured;
    const double     payloadRate =
        2.0 * static_cast<double>(size) * measured / elapsed.count() / kBytesPerMebibyte;
    const double p50 = samples[(iterations - 1) / 2];
    const double p99 = samples[iterations - 1 - iterations / 100];
    std::cout << size << '\t' << iterations << '\t' << std::fixed << std::setprecision(3)
              << microseconds << '\t' << p50 << '\t' << p99 << '\t' << payloadRate << '\n';
}

/**
 * @brief Dispatches the echo process or runs the measured workloads.
 * @param argc Command-line argument count.
 * @param argv Native executable path and optional internal child parameters.
 * @return Zero on success, 77 when unsupported, or one on failure.
 */
template <class Char>
int Run(int argc, Char** argv) {
    if (!IsSupported()) {
        std::cerr << "IPC unsupported\n";
        return 77;
    }
    if (argc == 4 && std::filesystem::path(argv[1]) == "--peer") {
        return Echo({argv[2], std::filesystem::path(argv[3]).string()});
    }
    if (argc != 1) {
        throw std::invalid_argument("usage: ipc_bench");
    }

#if defined(_WIN32)
    const std::filesystem::path directory{};
#else
    // Keep the Unix socket endpoint within the native pathname limit.
    char pattern[] = "/tmp/xos-bench-XXXXXX";
    if (!mkdtemp(pattern)) {
        throw std::system_error(errno, std::generic_category(), "create IPC benchmark directory");
    }
    const std::filesystem::path directory(pattern);
    const ScopeExit             cleanup([&]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    });
#endif
    const auto     executable = std::filesystem::absolute(argv[0]);
    const auto     id         = Process::CurrentId();
    const Endpoint endpoint{directory, "org.xos.ipc.bench." + std::to_string(id)};
    std::cout << "bytes\titerations\tmean_rtt_us\tp50_rtt_us\tp99_rtt_us\tpayload_mib_per_s\n";
    Measure(executable, endpoint, 32, 8000);
    Measure(executable, endpoint, 4096, 4000);
    Measure(executable, endpoint, kMaxMessageSize, 1500);
    return 0;
}

}  // namespace

/**
 * @brief Runs the benchmark using native command-line strings.
 * @param argc Command-line argument count.
 * @param argv Native executable path and optional internal arguments.
 * @return Benchmark exit status.
 */
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        return Run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
