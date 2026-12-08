/**
 * @file resource-test.cc
 * @brief Samples live allocations and file descriptors across repeated connection cycles.
 */

#include "../../../components/net/core/stop-token.h"
#include "../../../components/net/protocol/http/client.h"
#include "../../../components/net/protocol/websocket/client.h"

#include <libproc.h>
#include <malloc/malloc.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <variant>

namespace Net {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Marker path armed only after the resource checks complete successfully.
 */
std::string resourceCompletionPath;

/**
 * @brief Record a successful run after the network workers have shut down.
 */
void RecordResourceCompletion() noexcept {
    if (resourceCompletionPath.empty()) {
        return;
    }
    if (auto* file = std::fopen(resourceCompletionPath.c_str(), "wb")) {
        std::fputs("complete\n", file);
        std::fclose(file);
    }
}

/**
 * @brief Counts resources held by the process while all test transfers are settled.
 */
struct ResourceSample {
    /**
     * @brief Number of all open process descriptors, including worker wake sockets.
     */
    std::size_t descriptors_;

    /**
     * @brief Number of open TCP sockets.
     */
    std::size_t sockets_;

    /**
     * @brief Allocator-reported bytes still in use.
     */
    std::size_t heap_bytes_;

    /**
     * @brief Allocator-reported blocks still in use.
     */
    std::size_t heap_blocks_;
};

/**
 * @brief Measure the process's live heap, descriptors and TCP sockets.
 * @return Snapshot of allocator and kernel counters.
 */
ResourceSample Sample() {
    std::size_t descriptors = 0;
    std::size_t sockets     = 0;
    {
        std::vector<proc_fdinfo> entries(256);
        for (;;) {
            const auto capacity = static_cast<int>(entries.size() * sizeof(proc_fdinfo));
            const int  bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, entries.data(), capacity);
            if (bytes <= 0 || bytes % sizeof(proc_fdinfo) != 0) {
                throw std::runtime_error("could not enumerate process descriptors");
            }
            if (bytes < capacity) {
                descriptors = static_cast<std::size_t>(bytes) / sizeof(proc_fdinfo);
                for (std::size_t index = 0; index < descriptors; ++index) {
                    if (entries[index].proc_fdtype == PROX_FDTYPE_SOCKET) {
                        socket_fdinfo socket{};
                        if (proc_pidfdinfo(
                                getpid(),
                                entries[index].proc_fd,
                                PROC_PIDFDSOCKETINFO,
                                &socket,
                                sizeof(socket)) == sizeof(socket) &&
                            socket.psi.soi_kind == SOCKINFO_TCP) {
                            ++sockets;
                        }
                    }
                }
                break;
            }
            entries.resize(entries.size() * 2);
        }
    }
    malloc_statistics_t memory{};
    malloc_zone_statistics(nullptr, &memory);
    return {descriptors, sockets, memory.size_in_use, memory.blocks_in_use};
}

/**
 * @brief Print one resource observation for regression comparison.
 * @param prefix Label identifying the measured phase.
 * @param sample Snapshot to report.
 */
void Print(std::string_view prefix, const ResourceSample& sample) {
    std::cout << prefix << ": fds=" << sample.descriptors_ << " tcp=" << sample.sockets_
              << " heap_in_use=" << sample.heap_bytes_ << " heap_blocks=" << sample.heap_blocks_
              << std::endl;
}

/**
 * @brief Retrieve a resource-test result without hanging the test runner.
 * @param value Future being inspected.
 * @return Result stored by the operation.
 * @throws std::runtime_error If the future remains pending past the fixture's operation budgets.
 */
template <typename Value>
Value Await(std::future<Value>& value) {
    if (value.wait_for(15s) != std::future_status::ready) {
        throw std::runtime_error("resource test operation did not finish");
    }
    return value.get();
}

/**
 * @brief Submit one concurrent HTTP resource measurement wave.
 * @param base HTTP origin used by the fixture.
 * @param count Number of distinct clients.
 * @param options Connection and trust settings.
 * @param keep Whether the fixture is holding the connections for reuse.
 */
void HttpRound(
    const std::string&   base,
    std::size_t          count,
    const ClientOptions& options,
    bool                 keep) {
    // Exercise both response futures and callback completions under the same resource probe.
    using Pending = std::variant<std::future<Response>, std::future<void>>;
    std::vector<std::unique_ptr<Client>> clients;
    std::vector<Pending>                 requests;
    clients.reserve(count);
    requests.reserve(count);
    Net::StopSource stop;
    for (std::size_t index = 0; index < count; ++index) {
        clients.push_back(std::make_unique<Client>(options));
        const bool     interrupted = !keep && index % 10 == 0;
        const bool     stalled     = !keep && index % 10 == 1;
        const bool     cancelled   = !keep && index % 10 == 2;
        const char*    path        = keep          ? "/resource-keep"
                                     : interrupted ? "/resource-reset"
                                     : stalled     ? "/resource-stall"
                                     : cancelled   ? "/resource-cancel"
                                                   : "/resource-close";
        RequestOptions request;
        if (stalled) {
            request.timeout_ = 250ms;
        }
        if (cancelled) {
            request.stop_token_ = stop.get_token();
        }
        if (index % 3 == 0) {
            requests.emplace_back(clients.back()->GetWithCallbacks(
                base + path,
                {
                    .on_response_ =
                        [](const Response& response) {
                            if (response.status_ != 200 || response.body_ != "ok") {
                                throw std::runtime_error(
                                    "resource test HTTP callback response did not match");
                            }
                        },
                },
                std::move(request)));
        } else {
            requests.emplace_back(clients.back()->GetAsync(base + path, std::move(request)));
        }

        // Leave room for new connections in the listener backlog while the fixture holds the wave.
        if ((index + 1) % 64 == 0) {
            std::this_thread::sleep_for(options.ca_file_.empty() ? 5ms : 20ms);
        }
    }
    if (!keep && count >= 3) {
        Client monitor(options);
        // The barrier must allow every cancellable transfer its configured request timeout.
        // A shorter monitor timeout can fail the fixture before those transfers run out of time.
        try {
            if (monitor.Get(base + "/resource-cancel-ready").body_ != "ok") {
                throw std::runtime_error("HTTP cancellation fixture did not begin all transfers");
            }
        } catch (const Error& error) {
            throw std::runtime_error(
                "HTTP cancellation fixture readiness: " + std::string(error.what()));
        }
        stop.request_stop();
    }
    for (std::size_t index = 0; index < count; ++index) {
        const bool interrupted = !keep && index % 10 == 0;
        const bool stalled     = !keep && index % 10 == 1;
        const bool cancelled   = !keep && index % 10 == 2;
        try {
            if (auto* responseFuture = std::get_if<std::future<Response>>(&requests[index])) {
                const auto response = Await(*responseFuture);
                if (response.status_ != 200 || response.body_ != "ok") {
                    throw std::runtime_error("resource test HTTP response did not match");
                }
            } else {
                Await(std::get<std::future<void>>(requests[index]));
            }
            if (interrupted || stalled || cancelled) {
                throw std::runtime_error("a faulted HTTP request unexpectedly succeeded");
            }
        } catch (const Error& error) {
            if (!(interrupted && error.Kind() == ErrorKind::TRANSPORT) &&
                !(stalled && error.Kind() == ErrorKind::TIMEOUT) &&
                !(cancelled && error.Kind() == ErrorKind::CANCELLED)) {
                throw std::runtime_error(
                    "HTTP resource wave request " + std::to_string(index) + ": " + error.what());
            }
        }
    }
}

/**
 * @brief Open a WebSocket wave and wait for graceful and abrupt closures.
 * @param base WebSocket origin used by the fixture.
 * @param sockets Reusable WebSocket clients for this round.
 */
void SocketRound(
    const std::string&                                   base,
    const std::vector<std::unique_ptr<WebSocketClient>>& sockets) {
    const auto ended = std::make_shared<std::vector<std::promise<void>>>(sockets.size());
    std::vector<std::future<void>> connected;
    std::vector<std::future<void>> closed;
    for (std::size_t index = 0; index < sockets.size(); ++index) {
        const bool dropped = index % 4 == 0;
        closed.push_back((*ended)[index].get_future());
        auto ready = sockets[index]->ConnectAsync(
            base + (dropped ? "/resource-ws-drop" : "/resource-ws"),
            {
                .on_close_ =
                    [ended, index, dropped](const WebSocketMessage& close) {
                        const bool expected =
                            dropped ? !close.close_code_ : close.close_code_ == 1000;
                        if (expected) {
                            (*ended)[index].set_value();
                        } else {
                            (*ended)[index].set_exception(
                                std::make_exception_ptr(
                                    std::runtime_error(
                                        "resource test WebSocket closure did not match")));
                        }
                    },
            });
        connected.push_back(std::move(ready));
    }
    for (std::size_t index = 0; index < connected.size(); ++index) {
        try {
            Await(connected[index]);
        } catch (const Error& error) {
            throw std::runtime_error(
                "WebSocket resource wave upgrade " + std::to_string(index) + ": " + error.what());
        }
    }
    std::vector<std::future<void>> finished;
    for (std::size_t index = 0; index < sockets.size(); ++index) {
        if (index % 4 == 0) {
            finished.push_back(sockets[index]->SendTextAsync("drop"));
        } else {
            finished.push_back(sockets[index]->CloseAsync());
        }
    }
    for (auto& future : finished) {
        Await(future);
    }
    for (auto& future : closed) {
        Await(future);
    }
}

/**
 * @brief Allow asynchronous socket cleanup to finish before sampling.
 * @param expectedSockets Expected upper bound on TCP sockets when settled.
 * @return Most recent observation after convergence or the measurement deadline.
 */
ResourceSample Settled(std::size_t expectedSockets) {
    const auto deadline = std::chrono::steady_clock::now() + 500ms;
    auto       sample   = Sample();
    while (sample.sockets_ > expectedSockets && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
        sample = Sample();
    }
    return sample;
}

/**
 * @brief Verify a closed WebSocket releases resources captured by handlers.
 * @param url Loopback WebSocket URL.
 * @param caFile Optional fixture CA bundle.
 */
void CheckCallbackLifetime(const std::string& url, const std::filesystem::path& caFile) {
    WebSocketClient                        socket({.ca_file_ = caFile});
    auto                                   owned   = std::make_shared<std::string>(512 * 1024, 'x');
    const std::weak_ptr<const std::string> capture = owned;
    auto                                   opened  = socket.ConnectAsync(
        url,
        {
            .on_message_ =
                [owned = std::move(owned)](const WebSocketMessage&) { static_cast<void>(owned); },
        });
    Await(opened);
    auto closed = socket.CloseAsync();
    Await(closed);
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!capture.expired() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    if (!capture.expired()) {
        throw std::runtime_error("a closed WebSocket still retained its callback captures");
    }
}

/**
 * @brief Verify a completed HTTP operation releases captured callback resources.
 * @param url Loopback HTTP URL.
 * @param options Client defaults for the fixture.
 */
void CheckHttpCallbackLifetime(const std::string& url, const ClientOptions& options) {
    Client                                 client(options);
    auto                                   owned   = std::make_shared<std::string>(512 * 1024, 'x');
    const std::weak_ptr<const std::string> capture = owned;
    auto                                   completed = client.GetWithCallbacks(
        url,
        {
            .on_response_ = [owned =
                                 std::move(owned)](const Response&) { static_cast<void>(owned); },
        });
    Await(completed);
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!capture.expired() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    if (!capture.expired()) {
        throw std::runtime_error("a completed HTTP request still retained its callback captures");
    }
}

/**
 * @brief Verify blocked callbacks cannot grow unbounded across reconnects.
 * @param url Loopback WebSocket URL.
 * @param caFile Optional fixture CA bundle.
 */
void CheckReconnectBackpressure(const std::string& url, const std::filesystem::path& caFile) {
    std::promise<void> unblock;
    auto               hold = unblock.get_future().share();
    WebSocketClient    socket({.ca_file_ = caFile, .max_pending_operations_ = 1});
    try {
        for (int round = 0; round < 2; ++round) {
            auto opened = socket.ConnectAsync(url, {.on_open_ = [hold] { hold.wait(); }});
            Await(opened);
            auto closed = socket.CloseAsync();
            Await(closed);
        }
        try {
            auto next = socket.ConnectAsync(url);
            Await(next);
            throw std::runtime_error(
                "reconnecting admitted another generation of blocked callbacks");
        } catch (const Error& error) {
            if (error.Kind() != ErrorKind::BACKPRESSURE) {
                throw;
            }
        }
    } catch (...) {
        unblock.set_value();
        throw;
    }
    unblock.set_value();
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    for (;;) {
        try {
            auto next = socket.ConnectAsync(url);
            Await(next);
            auto done = socket.CloseAsync();
            Await(done);
            return;
        } catch (const Error& error) {
            if (error.Kind() != ErrorKind::BACKPRESSURE ||
                std::chrono::steady_clock::now() >= deadline) {
                throw;
            }
            std::this_thread::sleep_for(10ms);
        }
    }
}

/**
 * @brief Run the closed-connection soak and verify the idle cache budget.
 * @param authority Host and port of the loopback fixture.
 * @param httpCount Number of HTTP clients per wave.
 * @param wsCount Number of WebSockets in each connection wave.
 * @param caFile Fixture CA path, or empty for plaintext connections.
 */
void Run(
    const std::string&           authority,
    std::size_t                  httpCount,
    std::size_t                  wsCount,
    const std::filesystem::path& caFile) {
    const auto          httpBase = (caFile.empty() ? "http://" : "https://") + authority;
    const auto          wsBase   = (caFile.empty() ? "ws://" : "wss://") + authority;
    const ClientOptions options{.timeout_ = 12s, .ca_file_ = caFile};
    CheckCallbackLifetime(wsBase + "/resource-ws", caFile);
    CheckReconnectBackpressure(wsBase + "/resource-ws", caFile);
    CheckHttpCallbackLifetime(httpBase + "/resource-close", options);
    std::vector<std::unique_ptr<WebSocketClient>> sockets;
    for (std::size_t index = 0; index < wsCount; ++index) {
        sockets.push_back(
            std::make_unique<WebSocketClient>(WebSocketOptions{
                .handshake_timeout_ = 10s,
                .receive_timeout_   = 12s,
                .ca_file_           = caFile,
            }));
    }
    const auto before = Settled(0);
    if (before.sockets_ != 0) {
        throw std::runtime_error("callback lifetime tests left open TCP sockets");
    }
    constexpr int  kRounds = 12;
    constexpr int  kWarmup = 2;
    ResourceSample baseline{};
    ResourceSample last{};
    std::size_t    maxHeap = 0;
    for (int round = -kWarmup; round < kRounds; ++round) {
        SocketRound(wsBase, sockets);
        HttpRound(httpBase, httpCount, options, false);
        last = Settled(before.sockets_);
        Print("mixed round " + std::to_string(round + 1), last);
        if (round == -1) {
            baseline = last;
        }
        if (round >= 0) {
            maxHeap = std::max(maxHeap, last.heap_bytes_);
        }
        if (last.sockets_ != before.sockets_ ||
            (round >= 0 && last.descriptors_ > baseline.descriptors_)) {
            throw std::runtime_error(
                "descriptors did not return to baseline after the mixed round");
        }
    }
    if (last.heap_bytes_ > baseline.heap_bytes_ + 256 * 1024 ||
        last.heap_blocks_ > baseline.heap_blocks_ + 512) {
        throw std::runtime_error("live heap grew across closed and failed transfers");
    }
    Print("warm baseline", baseline);
    std::cout << "Closed-connection soak: " << (kWarmup + kRounds) * httpCount << " HTTP requests, "
              << (kWarmup + kRounds) * wsCount << " WebSocket lifecycles, peak settled heap "
              << maxHeap << " bytes\n";

    // Keep-alive sockets are reusable. The budget applies to idle sockets after a wave.
    constexpr std::size_t kIdleBudget = 4 * 64;
    for (int round = 1; round <= 3; ++round) {
        HttpRound(httpBase, httpCount, options, true);
        const auto sample = Settled(before.sockets_ + kIdleBudget);
        Print("keep-alive round " + std::to_string(round), sample);
        if (sample.sockets_ > before.sockets_ + kIdleBudget) {
            throw std::runtime_error("HTTP keep-alive sockets exceeded the idle cache budget");
        }
    }
}

}  // namespace
}  // namespace Net

/**
 * @brief Run the regression test against the configured loopback fixture.
 * @param argc Number of command-line arguments.
 * @param argv Fixture addressing and workload arguments.
 * @return Process exit status for the test runner.
 */
int main(int argc, char** argv) {
    if (argc != 4 && argc != 5) {
        return 2;
    }
    try {
        const auto* marker         = std::getenv("NET_RESOURCE_COMPLETION_FILE");
        std::string completionPath = marker ? marker : "";

        // Register before libcurl and its workers so their exit handlers run before the marker.
        if (!completionPath.empty() && std::atexit(Net::RecordResourceCompletion) != 0) {
            throw std::runtime_error("could not register the resource test completion marker");
        }
        Net::Run(argv[1], std::stoul(argv[2]), std::stoul(argv[3]), argc == 5 ? argv[4] : "");
        Net::resourceCompletionPath = std::move(completionPath);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
