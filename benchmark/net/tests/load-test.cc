/**
 * @file load-test.cc
 * @brief Checks mixed HTTP and WebSocket concurrency under controlled faults.
 */

#include "../../../components/net/protocol/http/client.h"
#include "../../../components/net/protocol/websocket/websocket-client.h"
#include <common/functional/scope-exit.h>

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <cstdlib>
#include <iostream>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * @brief Retrieve a load-test result within its shared deadline.
 * @param result Future being inspected.
 * @param deadline Absolute deadline for the load test.
 * @return Result stored by the operation.
 */
template <typename Value>
Value Await(std::future<Value>& result, Clock::time_point deadline) {
    if (result.wait_until(deadline) != std::future_status::ready) {
        throw std::runtime_error("load-test operation did not finish");
    }
    return result.get();
}

/**
 * @brief Run the mixed HTTP and WebSocket load wave while checking every result.
 * @param authority Host and port of the loopback fixture.
 * @param httpCount Number of simultaneous HTTP sessions.
 * @param wsCount Number of simultaneous WebSocket clients.
 * @param caFile Fixture CA path, or empty for plaintext connections.
 * @param injectFaults Whether the fixture is configured to drop selected transfers.
 */
void RunLoad(
    const std::string&           authority,
    std::size_t                  httpCount,
    std::size_t                  wsCount,
    const std::filesystem::path& caFile,
    bool                         injectFaults) {
    constexpr std::size_t kMessagesPerSocket = 5;
    const auto            started            = Clock::now();
    const auto            deadline           = started + 45s;
    const auto            httpOrigin = (caFile.empty() ? "http://" : "https://") + authority;
    const auto            httpUrl = httpOrigin + "/data";
    const auto            wsUrl   = (caFile.empty() ? "ws://" : "wss://") + authority + "/ws";
    const auto            drops   = [injectFaults](std::size_t index) {
        return injectFaults && index % 10 == 0;
    };
    const auto dropCount        = injectFaults ? (wsCount + 9) / 10 : 0;
    const auto expectedMessages = (wsCount - dropCount) * kMessagesPerSocket + dropCount;
    std::mutex mutex;
    std::condition_variable                       ready;
    std::size_t                                   received      = 0;
    std::size_t                                   observedDrops = 0;
    std::optional<std::string>                    error;
    std::vector<std::size_t>                      messages(wsCount);
    std::vector<bool>                             reported(wsCount);
    std::vector<bool>                             dropped(wsCount);
    std::vector<std::unique_ptr<WebSocketClient>> sockets;
    std::vector<std::future<void>>                opened;
    sockets.reserve(wsCount);
    opened.reserve(wsCount);
    for (std::size_t index = 0; index < wsCount; ++index) {
        auto socket = std::make_unique<WebSocketClient>(WebSocketOptions{
            .handshake_timeout_ = 20s, .receive_timeout_ = 45s, .ca_file_ = caFile});
        opened.push_back(socket->ConnectAsync(
            drops(index) ? wsUrl + "-drop" : wsUrl,
            {
                .on_message_ =
                    [&, index](const WebSocketMessage& message) {
                        std::lock_guard lock(mutex);
                        const auto      expected =
                            std::to_string(index) + ":" + std::to_string(messages[index]);
                        if (message.type_ != WebSocketMessageType::TEXT ||
                            message.data_ != expected ||
                            messages[index] >= (drops(index) ? 1 : kMessagesPerSocket)) {
                            error = "WebSocket echo was corrupted, duplicated or out of order";
                        }
                        ++messages[index];
                        ++received;
                        ready.notify_one();
                    },
                .on_error_ =
                    [&, index](const Error& failure) {
                        std::lock_guard lock(mutex);
                        if (!drops(index) || reported[index] ||
                            failure.Kind() != ErrorKind::TRANSPORT) {
                            error = failure.what();
                        }
                        reported[index] = true;
                        ready.notify_one();
                    },
                .on_close_ =
                    [&, index](const WebSocketMessage& close) {
                        if (!drops(index)) {
                            return;
                        }
                        std::lock_guard lock(mutex);
                        if (dropped[index] || !reported[index] || close.close_code_ ||
                            messages[index] != 1) {
                            error =
                                "abrupt WebSocket close lost its error or delivered an incomplete "
                                "frame";
                        }
                        dropped[index] = true;
                        ++observedDrops;
                        ready.notify_one();
                    },
            }));
        sockets.push_back(std::move(socket));
    }
    for (auto& future : opened) {
        Await(future, deadline);
    }

    std::vector<std::unique_ptr<Client>> clients;
    std::vector<std::future<Response>>  requests(httpCount);
    Net::StopSource                     stop;
    const XOS::Common::ScopeExit              cancelOutstanding([&]() noexcept { stop.request_stop(); });
    clients.reserve(httpCount);
    for (std::size_t index = 0; index < httpCount; ++index) {
        clients.push_back(
            std::make_unique<Client>(
                ClientOptions{.timeout_ = 40s, .connect_timeout_ = 25s, .ca_file_ = caFile}));
    }
    const auto setupDeadline = std::min(deadline, Clock::now() + 18s);
    Client monitor({.connect_timeout_ = 3s, .ca_file_ = caFile});
    std::size_t submitted = 0;
    std::size_t arrived   = 0;
    const auto waitForArrivals = [&](std::size_t required, Clock::time_point cutoff) {
        if (arrived >= required) {
            return;
        }
        try {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(cutoff - Clock::now());
            if (remaining <= 0ms) {
                throw std::runtime_error("setup deadline expired");
            }
            const auto response = monitor.Get(
                httpOrigin + "/load-arrived/" + std::to_string(required),
                {.timeout_ = remaining, .throw_on_http_error_ = false});
            if (response.status_ != 200) {
                throw std::runtime_error(response.body_);
            }
            std::size_t receivedCount = 0;
            const auto* end = response.body_.data() + response.body_.size();
            const auto [last, code] = std::from_chars(response.body_.data(), end, receivedCount);
            if (code != std::errc{} || last != end || receivedCount < required ||
                receivedCount > submitted) {
                throw std::runtime_error("invalid HTTP arrival count from fixture");
            }
            arrived = receivedCount;
        } catch (const std::exception& error) {
            throw std::runtime_error(
                "HTTP peak setup reached " + std::to_string(arrived) + " confirmed requests, waiting for " +
                std::to_string(required) + " of " + std::to_string(httpCount) + ": " + error.what());
        }
    };
    const auto submit = [&](std::size_t index, std::string_view suffix, RequestOptions options,
                            Clock::time_point cutoff) {
        options.stop_token_ = stop.get_token();
        requests[index] = clients[index]->GetAsync(httpUrl + std::string(suffix), std::move(options));
        if (++submitted - arrived >= 96) {
            // Leave some room for slow handshakes while limiting the total in-flight window.
            waitForArrivals(submitted - 24, cutoff);
        }
    };
    for (std::size_t index = 0; index < httpCount; ++index) {
        const auto fault = injectFaults ? index % 20 : 3;
        if (fault != 1) {
            submit(index, fault == 0 ? "-reset" : fault == 2 ? "-slow" : "", {}, setupDeadline);
        }
    }
    waitForArrivals(submitted, setupDeadline);
    if (injectFaults) {
        // Start short request deadlines only after the other connections have reached the fixture.
        const auto stallSetup = std::min(setupDeadline, Clock::now() + 3s);
        for (std::size_t index = 1; index < httpCount; index += 20) {
            submit(index, "-stall", {.timeout_ = 5s}, stallSetup);
        }
        waitForArrivals(submitted, stallSetup);
    }
    std::vector<std::future<void>> writes;
    writes.reserve(wsCount * kMessagesPerSocket);
    for (std::size_t wave = 0; wave < kMessagesPerSocket; ++wave) {
        for (std::size_t index = 0; index < sockets.size(); ++index) {
            if (wave == 0 || !drops(index)) {
                writes.push_back(
                    sockets[index]->SendTextAsync(
                        std::to_string(index) + ":" + std::to_string(wave)));
            }
        }
    }
    for (auto& future : writes) {
        Await(future, deadline);
    }
    std::size_t resets = 0;
    std::size_t stalls = 0;
    for (std::size_t index = 0; index < requests.size(); ++index) {
        const bool reset = injectFaults && index % 20 == 0;
        const bool stall = injectFaults && index % 20 == 1;
        try {
            auto response = Await(requests[index], deadline);
            if (reset || stall || response.status_ != 200 || response.body_ != "ok") {
                throw std::runtime_error("load-test HTTP response did not match");
            }
        } catch (const Error& failure) {
            if (reset && failure.Kind() == ErrorKind::TRANSPORT) {
                ++resets;
            } else if (stall && failure.Kind() == ErrorKind::TIMEOUT) {
                ++stalls;
            } else {
                throw std::runtime_error(
                    "HTTP request " + std::to_string(index) +
                    " failed during the load test: " + failure.what());
            }
        }
    }
    {
        std::unique_lock lock(mutex);
        if (!ready.wait_until(
                lock,
                deadline,
                [&] {
                    return error || (received >= expectedMessages && observedDrops >= dropCount);
                }) ||
            error || received != expectedMessages || observedDrops != dropCount) {
            throw std::runtime_error(
                error.value_or("load-test WebSocket echo count did not match"));
        }
    }
    std::vector<std::future<void>> closed;
    closed.reserve(wsCount);
    for (std::size_t index = 0; index < sockets.size(); ++index) {
        if (!drops(index)) {
            closed.push_back(sockets[index]->CloseAsync());
        } else if (sockets[index]->IsOpen()) {
            throw std::runtime_error("dropped WebSocket remained open");
        }
    }
    for (auto& future : closed) {
        Await(future, deadline);
    }
    if (injectFaults) {
        auto probe = clients.front()->GetAsync(httpOrigin + "/probe");
        if (Await(probe, deadline).body_ != "ok") {
            throw std::runtime_error("HTTP client failed to recover after the interrupted load");
        }
    }

    const auto elapsed = std::chrono::duration<double>(Clock::now() - started);
    std::cout << "Completed " << httpCount - resets - stalls << " HTTP responses and " << received
              << " WebSocket echoes in " << elapsed.count() << " s\n";
    if (injectFaults) {
        std::cout << "Observed " << resets << " HTTP transport errors, " << stalls
                  << " HTTP timeouts and " << observedDrops << " WebSocket transport closures\n";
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
        const auto* faults = std::getenv("NET_LOAD_FAULTS");
        Net::RunLoad(
            argv[1],
            std::stoul(argv[2]),
            std::stoul(argv[3]),
            argc == 5 ? argv[4] : "",
            faults && std::string_view(faults) == "1");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
