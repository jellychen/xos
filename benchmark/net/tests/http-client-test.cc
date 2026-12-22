/**
 * @file http-client-test.cc
 * @brief Checks HTTP, TLS, cookie and WebSocket behavior against loopback fixtures.
 */

#ifdef _WIN32
#include "async-callback-test.h"
#include <winsock2.h>
#endif

#include "../../../components/net/core/stop-token.h"
#include "../../../components/net/net.h"
#include "../../../components/net/core/curl-support.h"
#include "../../../components/net/protocol/http/transfer.h"
#include "http-download-test.h"
#include <common/functional/scope-exit.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <latch>
#include <memory>
#include <optional>
#include <thread>

#ifdef _WIN32
static_assert(DELETE == 0x10000L);
#endif

namespace Net {
namespace {

using namespace std::chrono_literals;

using TestSupport::Expect;
using TestSupport::ExpectError;
using TestSupport::Take;
using TestSupport::TestHttpDownloads;

/**
 * @brief Round-trip complete, ordered frames from competing senders on one client.
 * @param origin Loopback WS or WSS origin.
 * @param caFile Optional trust bundle for WSS.
 */
void TestWebSocketConcurrentSends(
    std::string_view             origin,
    const std::filesystem::path& caFile = {}) {
    constexpr std::size_t producers           = 6;
    constexpr std::size_t messagesPerProducer = 12;
    const auto            payload             = [](std::size_t producer, std::size_t index) {
        std::string bytes(1, static_cast<char>('0' + producer));
        bytes += ":" + std::to_string(index) + ":";
        bytes.append(128 * 1024, index % 2 ? '\0' : static_cast<char>('a' + producer));
        return bytes;
    };

    const auto endpoint = std::string(origin) + "/ws";
    for (const bool asynchronous : {false, true}) {
        WebSocketClient socket({
            .headers_                  = {{"X-Test", "websocket"}},
            .ca_file_                  = caFile,
            .max_pending_operations_   = producers * messagesPerProducer,
            .buffer_received_messages_ = asynchronous,
        });
        if (asynchronous) {
            auto opened = socket.ConnectAsync(endpoint);
            Take(opened, "Concurrent-sends WebSocket did not connect");
        } else {
            socket.Connect(endpoint);
        }

        std::latch                     start(1);
        std::vector<std::future<void>> senders;
        senders.reserve(producers);
        {
            const XOS::Common::ScopeExit release([&]() noexcept { start.count_down(); });
            for (std::size_t producer = 0; producer < producers; ++producer) {
                senders.push_back(std::async(std::launch::async, [&, producer] {
                    start.wait();
                    for (std::size_t index = 0; index < messagesPerProducer; ++index) {
                        const bool binary = index % 2 != 0;
                        if (!asynchronous) {
                            if (binary) {
                                socket.SendBinary(payload(producer, index));
                            } else {
                                socket.SendText(payload(producer, index));
                            }
                        } else if (index % 4 < 2) {
                            auto sent = binary ? socket.SendBinaryAsync(payload(producer, index))
                                               : socket.SendTextAsync(payload(producer, index));
                            Take(sent, "Concurrent WebSocket send future stalled");
                        } else {
                            TestSupport::CallbackResult<void>([&](auto callback) {
                                const auto bytes = payload(producer, index);
                                return binary ? socket.SendBinaryWithCallback(
                                                    bytes, std::move(callback))
                                              : socket.SendTextWithCallback(
                                                    bytes, std::move(callback));
                            });
                        }
                    }
                }));
            }
        }
        std::array<std::size_t, producers> received{};
        for (std::size_t count = 0; count < producers * messagesPerProducer; ++count) {
            const auto message = socket.Receive(5s);
            Expect(
                !message.data_.empty() && message.data_.front() >= '0' &&
                    message.data_.front() < static_cast<char>('0' + producers),
                "Concurrent WebSocket echo lost its producer");
            const auto producer = static_cast<std::size_t>(message.data_.front() - '0');
            const auto index    = received[producer]++;
            const auto type = index % 2 ? WebSocketMessageType::BINARY : WebSocketMessageType::TEXT;
            Expect(
                index < messagesPerProducer && message.type_ == type &&
                    message.data_ == payload(producer, index),
                "Concurrent WebSocket sends interleaved, duplicated or reordered frame data");
        }
        for (auto& sender : senders) {
            Take(sender, "Concurrent WebSocket sender stalled");
        }
        if (asynchronous) {
            auto closed = socket.CloseAsync();
            Take(closed, "Concurrent-sends WebSocket did not close");
        } else {
            socket.Close();
        }
    }
}

/**
 * @brief Disconnect during a blocked write, then prove its work stays on the old connection.
 * @param origin Loopback WS or WSS origin.
 * @param caFile Optional trust bundle for WSS.
 */
void TestWebSocketConcurrentDisconnect(
    std::string_view             origin,
    const std::filesystem::path& caFile = {}) {
    const auto endpoint = std::string(origin);
    for (const bool asynchronous : {false, true}) {
        WebSocketClient socket({
            .headers_                  = {{"X-Test", "websocket"}},
            .send_timeout_             = 8s,
            .ca_file_                  = caFile,
            .buffer_received_messages_ = asynchronous,
        });
        const auto      connect = [&](std::string_view path) {
            if (asynchronous) {
                auto opened = socket.ConnectAsync(endpoint + std::string(path));
                Take(opened, "Disconnect-race WebSocket did not connect");
            } else {
                socket.Connect(endpoint + std::string(path));
            }
        };
        connect("/ws-disconnect-write");
        const std::string body(8 * 1024 * 1024, 'x');
        auto              writing = std::async(std::launch::async, [&] {
            if (asynchronous) {
                socket.SendBinaryAsync(body).get();
            } else {
                socket.SendBinary(body);
            }
        });
        Expect(
            socket.Receive(4s).data_ == "write blocked" &&
                writing.wait_for(0ms) == std::future_status::timeout,
            "The peer did not stall a concurrent WebSocket write");
        std::future<void> queued;
        std::future<void> closing;
        if (asynchronous) {
            queued = socket.SendTextWithCallback("old connection", [](std::exception_ptr error) {
                Expect(static_cast<bool>(error), "A queued send succeeded after disconnect");
            });
            closing = socket.CloseAsync();
            Expect(!socket.IsOpen(), "WebSocket reported open after queuing close");
            auto rejected = socket.SendTextAsync("after close");
            ExpectError(
                [&] { Take(rejected, "Send after a queued close did not settle"); },
                ErrorKind::TRANSPORT);
        }

        socket.Disconnect();
        Expect(!socket.IsOpen(), "Disconnected WebSocket still accepted traffic");
        connect("/ws");
        ExpectError(
            [&] { Take(writing, "Disconnect did not wake the blocked writer"); },
            ErrorKind::TRANSPORT);
        if (asynchronous) {
            ExpectError(
                [&] { Take(queued, "Disconnect did not settle the queued send"); },
                ErrorKind::TRANSPORT);
            ExpectError(
                [&] { Take(closing, "Disconnect did not settle the queued close"); },
                ErrorKind::TRANSPORT);
            socket.SendTextAsync("new connection").get();
        } else {
            socket.SendText("new connection");
        }
        Expect(socket.Receive(2s).data_ == "new connection",
               "A concurrent send leaked into the replacement WebSocket");
        socket.Disconnect();
    }
}

/**
 * @brief Check peer failure, read deadlines and isolation between clients on one reactor.
 * @param options Options for the loopback HTTP fixture.
 */
void TestHttpFaults(const ClientOptions& options) {
    Client affected(options);

    // The fourth neighbor shares the affected client's reactor.
    std::vector<std::unique_ptr<Client>> neighbors;
    for (int index = 0; index < 4; ++index) {
        neighbors.push_back(std::make_unique<Client>(options));
    }
    auto& healthy = *neighbors.back();

    auto interrupted = affected.GetAsync("/fault-reset", {.timeout_ = 1s});
    auto stalled     = affected.GetAsync("/fault-stall", {.timeout_ = 250ms});
    auto slow        = affected.GetAsync("/fault-slow", {.timeout_ = 1s});
    auto independent = healthy.GetAsync("/inspect");
    Expect(
        Take(independent, "HTTP sibling did not finish").status_ == 200,
        "HTTP transport failure affected another client");
    Expect(
        stalled.wait_for(0ms) == std::future_status::timeout,
        "test stall ended before the HTTP sibling responded");
    ExpectError(
        [&] { static_cast<void>(Take(interrupted, "HTTP reset did not finish")); },
        ErrorKind::TRANSPORT);
    ExpectError(
        [&] { static_cast<void>(Take(stalled, "HTTP stall did not time out")); },
        ErrorKind::TIMEOUT);
    Expect(
        Take(slow, "slow HTTP response did not finish").body_ == "slow but complete",
        "slow HTTP response was truncated or reordered");
    auto chunk = affected.GetAsync("/fault-chunk", {.timeout_ = 1s});
    ExpectError(
        [&] { static_cast<void>(Take(chunk, "truncated chunked HTTP response stalled")); },
        ErrorKind::TRANSPORT);
    Expect(
        affected.Get("/inspect", {.timeout_ = 1s}).status_ == 200,
        "HTTP client could not make a new request after transport failure");
}

/**
 * @brief Ensure protocol faults reject invalid messages and permit reconnect on WS and WSS.
 * @param origin WebSocket fixture origin.
 * @param caFile Optional CA bundle for WSS.
 */
void TestWebSocketInvalidFrames(std::string_view origin, const std::filesystem::path& caFile = {}) {
    const auto      endpoint = std::string(origin) + "/ws";
    WebSocketClient socket({.headers_ = {{"X-Test", "websocket"}}, .ca_file_ = caFile});
    for (const auto trigger : {"invalid-text", "invalid-close"}) {
        auto failed = std::make_shared<std::promise<ErrorKind>>();
        auto result = failed->get_future();
        socket
            .ConnectAsync(
                endpoint,
                {.on_message_ =
                     [failed](const WebSocketMessage&) {
                         failed->set_exception(
                             std::make_exception_ptr(
                                 std::runtime_error("invalid WebSocket data delivered")));
                     },
                 .on_error_ = [failed](const Error& error) { failed->set_value(error.Kind()); }})
            .get();
        socket.SendTextAsync(trigger).get();
        Expect(
            Take(result, "invalid WebSocket frame stalled") == ErrorKind::TRANSPORT,
            "invalid WebSocket frame reported the wrong error");
        Expect(!socket.IsOpen(), "invalid WebSocket frame left the connection open");
    }
    socket.Connect(endpoint);
    socket.SendText("after invalid frame");
    Expect(socket.Receive().data_ == "after invalid frame", "WebSocket failed after reconnect");
    socket.Close();
}

/**
 * @brief Check that a Ping split across socket reads gets one Pong with the complete payload.
 * @param origin WebSocket fixture origin.
 * @param caFile Optional CA bundle for WSS.
 */
void TestWebSocketSplitPing(std::string_view origin, const std::filesystem::path& caFile = {}) {
    const auto             endpoint = std::string(origin) + "/ws";
    const WebSocketOptions options{
        .headers_ = {{"X-Test", "websocket"}}, .receive_timeout_ = 2s, .ca_file_ = caFile};
    WebSocketClient synchronous(options);
    synchronous.Connect(endpoint);
    synchronous.SendText("split-ping");
    Expect(synchronous.Receive().data_ == "pong verified", "synchronous Pong changed the payload");
    synchronous.Close();

    WebSocketClient asynchronous(options);
    auto            reply  = std::make_shared<std::promise<std::string>>();
    auto            result = reply->get_future();
    asynchronous
        .ConnectAsync(
            endpoint,
            {.on_message_ =
                 [reply](const WebSocketMessage& message) { reply->set_value(message.data_); }})
        .get();
    asynchronous.SendTextAsync("split-ping").get();
    Expect(
        Take(result, "asynchronous Pong stalled") == "pong verified",
        "asynchronous Pong changed the payload");
    asynchronous.CloseAsync().get();

    reply  = std::make_shared<std::promise<std::string>>();
    result = reply->get_future();
    asynchronous
        .ConnectAsync(
            std::string(origin) + "/ws-ping-during-write",
            {.on_message_ =
                 [reply](const WebSocketMessage& message) { reply->set_value(message.data_); }})
        .get();
    auto sending = asynchronous.SendBinaryAsync(std::string(8 * 1024 * 1024, 'x'));
    Take(sending, "WebSocket send stalled while receiving a Ping");
    Expect(
        Take(result, "Pong after a large frame stalled") == "pong verified",
        "Pong interfered with an in-progress WebSocket frame");
    asynchronous.CloseAsync().get();
}

/**
 * @brief Exercise shared outgoing admission and budget recovery after cancellation.
 * @param origin Plain WebSocket fixture origin.
 */
void TestWebSocketSendBudget(std::string_view origin) {
    constexpr std::size_t  kSendCount = 16;
    const auto             endpoint   = std::string(origin) + "/ws-handshake-timeout";
    const std::string      payload(8 * 1024 * 1024, 'q');
    const WebSocketOptions options{.headers_ = {{"X-Test", "websocket"}}, .handshake_timeout_ = 3s};
    std::vector<std::unique_ptr<WebSocketClient>> sockets;
    std::vector<std::future<void>>                sends;
    for (std::size_t index = 0; index < kSendCount; ++index) {
        auto socket = std::make_unique<WebSocketClient>(options);
        static_cast<void>(socket->ConnectAsync(endpoint));
        sends.push_back(socket->SendBinaryAsync(payload));
        Expect(
            sends.back().wait_for(0ms) == std::future_status::timeout, "queued send ended early");
        sockets.push_back(std::move(socket));
    }

    WebSocketClient contender(options);
    static_cast<void>(contender.ConnectAsync(endpoint));
    auto rejected = contender.SendBinaryAsync(payload);
    Expect(
        rejected.wait_for(0ms) == std::future_status::ready,
        "WebSocket outgoing budget was exceeded");
    ExpectError([&] { rejected.get(); }, ErrorKind::BACKPRESSURE);

    sockets.front()->Disconnect();
    ExpectError(
        [&] { Take(sends.front(), "cancelled WebSocket could not release send budget"); },
        ErrorKind::TRANSPORT);
    auto accepted = contender.SendBinaryAsync(payload);
    Expect(
        accepted.wait_for(0ms) == std::future_status::timeout,
        "WebSocket outgoing budget did not recover after cancellation");
    contender.Disconnect();
    ExpectError(
        [&] { Take(accepted, "queued WebSocket cancellation stalled"); }, ErrorKind::TRANSPORT);
    for (std::size_t index = 1; index < sockets.size(); ++index) {
        sockets[index]->Disconnect();
        ExpectError(
            [&] { Take(sends[index], "queued WebSocket cancellation stalled"); },
            ErrorKind::TRANSPORT);
    }
}

/**
 * @brief Verify caller cancellation for queued requests, active transfers and callback dispatch.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestHttpCancellation(ClientOptions options) {
    constexpr std::size_t kFanOut = 12;
    Client                monitor(options);
    auto                  verifyCount = [&](std::string_view path, std::size_t count) {
        const auto expected = std::to_string(count);
        const auto response =
            monitor.Get(path, {.headers_ = {{"X-Test-Count", expected}}, .timeout_ = 5s});
        Expect(response.body_ == expected, "unexpected HTTP cancellation fixture count");
    };

    options.max_concurrent_requests_        = 1;
    options.max_pending_operations_         = 2;
    options.max_pending_request_body_bytes_ = 4;
    Client serial(options);
    Expect(
        serial.Post("/login", "").body_ == "session=one",
        "cookie setup failed before cancellation");

    Net::StopSource alreadyStopped;
    alreadyStopped.request_stop();
    auto skipped = serial.GetAsync("/cancel-hold", {.stop_token_ = alreadyStopped.get_token()});
    ExpectError(
        [&] { static_cast<void>(Take(skipped, "pre-cancelled request did not settle")); },
        ErrorKind::CANCELLED);

    Net::StopSource activeStop;
    auto             active =
        serial.GetAsync("/cancel-hold", {.timeout_ = 8s, .stop_token_ = activeStop.get_token()});
    verifyCount("/cancel-started", 1);

    Net::StopSource queueStop;
    auto queued   = serial.PostAsync("/echo", "1234", {.stop_token_ = queueStop.get_token()});
    auto clearing = serial.ClearCookiesAsync();
    queueStop.request_stop();
    ExpectError(
        [&] { static_cast<void>(Take(queued, "queued cancellation waited on active I/O")); },
        ErrorKind::CANCELLED);
    auto next = serial.PostAsync("/echo", "5678");
    Expect(
        clearing.wait_for(0ms) == std::future_status::timeout,
        "cookie barrier ran before active request stopped");
    Expect(
        next.wait_for(0ms) == std::future_status::timeout,
        "a later request bypassed the cookie barrier");

    activeStop.request_stop();
    ExpectError(
        [&] { static_cast<void>(Take(active, "active cancellation waited on the peer")); },
        ErrorKind::CANCELLED);
    Take(clearing, "cookie barrier stalled after cancellation");
    Expect(
        Take(next, "next request did not reuse the released queue capacity").body_ == "5678",
        "request body changed after cancellation");
    Expect(serial.Get("/private/cookies").body_.empty(), "cookie survived the barrier");
    verifyCount("/cancel-closed", 1);

    Net::StopSource callbackStop;
    auto             callbacks = std::make_shared<std::atomic<int>>(0);
    auto             callback  = serial.GetWithCallbacks(
        "/cancel-hold",
        {.on_response_ =
             [](const Response&) { throw std::logic_error("cancelled response was delivered"); },
         .on_error_ =
             [callbacks](const Error& failure) {
                 Expect(
                     failure.Kind() == ErrorKind::CANCELLED,
                     "cancellation callback delivered the wrong error");
                 ++*callbacks;
             }},
        {.timeout_ = 8s, .stop_token_ = callbackStop.get_token()});
    verifyCount("/cancel-started", 2);
    callbackStop.request_stop();
    ExpectError(
        [&] { Take(callback, "active cancellation callback did not settle"); },
        ErrorKind::CANCELLED);
    Expect(callbacks->load() == 1, "cancellation callback was not delivered exactly once");
    verifyCount("/cancel-closed", 2);

    Net::StopSource syncStop;
    auto             sync = std::async(std::launch::async, [&] {
        return serial.Get("/cancel-hold", {.timeout_ = 8s, .stop_token_ = syncStop.get_token()});
    });
    verifyCount("/cancel-started", 3);
    syncStop.request_stop();
    ExpectError(
        [&] { static_cast<void>(Take(sync, "synchronous cancellation did not settle")); },
        ErrorKind::CANCELLED);
    verifyCount("/cancel-closed", 3);

    Net::StopSource                             groupStop;
    std::array<std::unique_ptr<Client>, kFanOut> clients;
    std::array<std::future<Response>, kFanOut>   transfers;
    for (std::size_t i = 0; i < kFanOut; ++i) {
        clients[i]   = std::make_unique<Client>(options);
        transfers[i] = clients[i]->GetAsync(
            "/cancel-hold", {.timeout_ = 8s, .stop_token_ = groupStop.get_token()});
    }
    verifyCount("/cancel-started", 3 + kFanOut);
    groupStop.request_stop();
    for (auto& transfer : transfers) {
        ExpectError(
            [&] { static_cast<void>(Take(transfer, "shared cancellation missed a transfer")); },
            ErrorKind::CANCELLED);
    }
    verifyCount("/cancel-closed", 3 + kFanOut);
    Expect(
        monitor.Get("/inspect").status_ == 200, "healthy HTTP traffic failed after cancellation");

    Net::StopSource   lateStop;
    std::promise<void> unblock;
    auto               callbackStarted = std::make_shared<std::promise<void>>();
    auto               entered         = callbackStarted->get_future();
    auto               completed       = serial.GetWithCallbacks(
        "/inspect",
        {.on_response_ =
             [callbackStarted, hold = unblock.get_future().share()](const Response&) {
                 callbackStarted->set_value();
                 hold.wait();
             }},
        {.stop_token_ = lateStop.get_token()});
    try {
        Take(entered, "HTTP success callback did not start");
        lateStop.request_stop();
    } catch (...) {
        unblock.set_value();
        throw;
    }
    unblock.set_value();
    Take(completed, "late cancellation changed the completed HTTP result");
}

/**
 * @brief Exit with an active transfer and a queued request on an application-wide client.
 * @param origin Fresh loopback fixture with a partial response that waits for disconnect.
 */
void TestHttpShutdown(std::string_view origin) {
    // Register curl cleanup before the holder, and reactor cleanup after it.
    Detail::InitializeCurl();
    static std::optional<Client> session;
    const ClientOptions options{
        .base_url_ = std::string(origin) + "/api", .max_concurrent_requests_ = 1};
    session.emplace(options);
    auto active = session->GetAsync("/cancel-hold", {.timeout_ = 30s});
    Client monitor(options);
    const auto arrived = monitor.Get(
        "/cancel-started", {.headers_ = {{"X-Test-Count", "1"}}, .timeout_ = 2s});
    Expect(arrived.status_ == 200, "HTTP shutdown fixture did not receive the request");
    auto queued = session->GetAsync("/inspect", {.timeout_ = 30s});
    Expect(
        active.wait_for(0ms) == std::future_status::timeout &&
            queued.wait_for(0ms) == std::future_status::timeout,
        "HTTP shutdown requests did not remain pending");
}

/**
 * @brief Check HTTP redirect semantics for native and custom methods with binary bodies.
 * @param options Settings for the loopback HTTP or HTTPS fixture.
 */
void TestRedirectMethods(const ClientOptions& options) {
    Client                                    client(options);
    const std::string                         binary("a\0b", 3);
    const std::pair<Method, std::string_view> methods[]{
        {   Method::POST,    "POST"},
        {    Method::PUT,     "PUT"},
        {  Method::PATCH,   "PATCH"},
        { Method::Delete,  "DELETE"},
        {Method::OPTIONS, "OPTIONS"},
    };
    for (const auto& [method, verb] : methods) {
        for (const auto code : {301, 302, 303, 307, 308}) {
            const bool readBack = code == 303 || (method == Method::POST && code < 303);
            const auto path     = "/method-redirect/" + std::to_string(code);
            auto       pending  = client.RequestAsync(method, path, binary, {});
            const auto response = Take(pending, "HTTP method redirect stalled");
            if (response.Header("X-Method") != (readBack ? "GET" : verb) ||
                response.body_ != (readBack ? std::string_view{} : std::string_view(binary))) {
                throw std::runtime_error(
                    std::string(verb) + " method or body changed on redirect " +
                    std::to_string(code));
            }
        }
    }
    const auto head = client.Request(Method::HEAD, "/method-redirect/303", {});
    Expect(head.Header("X-Method") == "HEAD" && head.body_.empty(), "303 changed a HEAD request");
}

/**
 * @brief Preserve resource locations and skip an intermediate redirect body.
 * @param options Settings for the loopback HTTP or HTTPS fixture.
 */
void TestRedirectBodies(const ClientOptions& options) {
    Client client(options);
    const auto created = client.Post("/created", "created");
    Expect(created.status_ == 201 && created.body_ == "created" &&
        created.Header("Location") == "/api/inspect", "201 response followed its resource location");

    const auto followed = client.Get("/redirect-with-body", {.timeout_ = 500ms});
    Expect(followed.status_ == 200 && followed.body_ == "/api/inspect?key=a%20b",
        "redirect waited for its body or changed the encoded query");

    const auto returned = client.Get("/redirect-with-body", {
        .timeout_ = 3s, .follow_redirects_ = false, .throw_on_http_error_ = false});
    Expect(returned.status_ == 302 && returned.body_ == "intermediate",
        "disabled redirect did not deliver the original body");
}

/**
 * @brief Verify default redirect origin checks and the per-request override.
 */
void TestRedirectPolicy(const ClientOptions& options, std::string_view plainOrigin) {
    Client client(options);
    const auto port = Url(plainOrigin).Port().value();
    const auto target = "http://localhost:" + std::to_string(port) + "/api/inspect";
    RequestOptions redirect{.headers_ = {{"X-Redirect-Target", target}}};
    ExpectError(
        [&] { static_cast<void>(client.Get("/redirect-to", redirect)); }, ErrorKind::TRANSPORT);

    redirect.allow_cross_origin_redirects_ = true;
    Expect(
        client.Get("/redirect-to", redirect).status_ == 200, "trusted cross-origin redirect failed");
    redirect.follow_redirects_    = false;
    redirect.throw_on_http_error_ = false;
    Expect(client.Get("/redirect-to", redirect).status_ == 302, "disabled redirect was followed");

    RequestOptions loop{.headers_ = {{"X-Redirect-Target", "/api/redirect-to"}}};
    ExpectError([&] { static_cast<void>(client.Get("/redirect-to", loop)); }, ErrorKind::TRANSPORT);
}

/**
 * @brief Verify callback thread affinity, error delivery, and isolation from application
 * exceptions.
 * @param options Options for the loopback HTTP fixture.
 */
void TestHttpCallbacks(const ClientOptions& options) {
    Client      client(options);
    const auto  caller    = std::this_thread::get_id();
    std::size_t responses = 0;
    auto        success   = client.GetWithCallbacks(
        "/inspect",
        {
            .on_response_ =
                [&](const Response& response) {
                    Expect(
                        std::this_thread::get_id() != caller && response.status_ == 200,
                        "HTTP success callback did not run asynchronously");
                    Expect(
                        client.Get("/inspect", {.timeout_ = 1s}).status_ == 200,
                        "HTTP callback prevented another transfer on the same reactor");
                    ++responses;
                },
        });
    Take(success, "HTTP success callback did not finish");
    Expect(responses == 1, "HTTP success callback was not delivered exactly once");

    std::size_t failures = 0;
    auto        missing  = client.GetWithCallbacks(
        "/missing",
        {
            .on_error_ =
                [&](const Error& error) {
                    const auto* response = error.GetResponse();
                    Expect(
                        error.Kind() == ErrorKind::HTTP && response && response->status_ == 404 &&
                            response->body_ == "missing",
                        "HTTP error callback lost its response");
                    ++failures;
                },
        });
    ExpectError([&] { Take(missing, "HTTP error callback did not finish"); }, ErrorKind::HTTP);
    Expect(failures == 1, "HTTP error callback was not delivered exactly once");

    auto bad = client.GetWithCallbacks(
        "ftp://example.test/resource",
        {
            .on_error_ =
                [](const Error& error) {
                    Expect(
                        error.Kind() == ErrorKind::INVALID_REQUEST,
                        "invalid HTTP URL was misclassified");
                },
        });
    try {
        Take(bad, "invalid HTTP URL callback did not finish");
        throw std::runtime_error("invalid HTTP URL unexpectedly succeeded");
    } catch (const std::invalid_argument&) {
    }

    auto throwing = client.PostJsonWithCallbacks(
        "/echo",
        R"({"callback":true})",
        {
            .on_response_ =
                [](const Response& response) {
                    Expect(
                        response.body_ == R"({"callback":true})" &&
                            response.Header("X-Type") == "application/json",
                        "JSON callback lost the payload or content type");
                    throw std::logic_error("application callback threw");
                },
        });
    try {
        Take(throwing, "throwing HTTP callback did not complete");
        throw std::runtime_error("callback exception disappeared");
    } catch (const std::logic_error& error) {
        Expect(
            std::string_view(error.what()) == "application callback threw",
            "callback exception changed before reaching the caller");
    }
    auto recovery = client.GetWithCallbacks("/inspect", {});
    Take(recovery, "HTTP callback pool did not recover");
}

/**
 * @brief Verify that retiring unused callbacks cannot stall their client's HTTP work.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestHttpCallbackOwner(const ClientOptions& options) {
    auto serial                                = options;
    serial.max_concurrent_requests_            = 1;
    auto                        activeOwner    = std::make_shared<Client>(serial);
    const std::weak_ptr<Client> activeLifetime = activeOwner;
    auto                        failed         = activeOwner->GetWithCallbacks(
        "/callback-owner-gate", {.on_response_ = [keep = activeOwner](const Response&) {
            static_cast<void>(keep);
            throw std::logic_error("unexpected success on the gated request");
        }});
    auto follow = activeOwner->GetAsync("/inspect", {.timeout_ = 3s});
    activeOwner.reset();

    auto                        queuedOwner    = std::make_shared<Client>(serial);
    const std::weak_ptr<Client> queuedLifetime = queuedOwner;
    auto                        held           = queuedOwner->GetAsync("/callback-owner-gate");
    auto                        expired        = queuedOwner->GetWithCallbacks(
        "/inspect",
        {.on_response_ =
             [keep = queuedOwner](const Response&) {
                 static_cast<void>(keep);
                 throw std::logic_error("a queued request completed after expiring");
             }},
        {.timeout_ = 100ms});
    queuedOwner.reset();
    ExpectError(
        [&] { Take(expired, "queued callback request did not expire"); }, ErrorKind::TIMEOUT);

    Client monitor(options);
    Expect(
        monitor.Get("/callback-owner-release", {.timeout_ = 1s}).status_ == 200,
        "the HTTP reactor stalled while releasing a queued callback");
    ExpectError([&] { Take(failed, "gated callback request did not fail"); }, ErrorKind::HTTP);
    ExpectError([&] { Take(held, "gated future did not settle"); }, ErrorKind::HTTP);
    Expect(
        Take(follow, "releasing the callback owner blocked the following request").status_ == 200,
        "the following request failed after the callback was released");
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while ((!activeLifetime.expired() || !queuedLifetime.expired()) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    Expect(
        activeLifetime.expired() && queuedLifetime.expired(),
        "an unused callback retained its client");
}

/**
 * @brief Verify callback backpressure and one dispatch thread across HTTP and WebSocket.
 * @param options Settings for the loopback HTTP fixture.
 * @param wsOrigin Origin for the loopback WebSocket fixture.
 */
void TestHttpCallbackPressure(const ClientOptions& options, std::string_view wsOrigin) {
    std::promise<void>             unblock;
    const auto                     hold    = unblock.get_future().share();
    auto                           started = std::make_shared<std::promise<std::thread::id>>();
    auto                           running = started->get_future();
    std::future<void>              blocked;
    std::future<void>              rejectedError;
    Client                         client(options);
    auto received = std::make_shared<std::promise<std::pair<std::thread::id, std::string>>>();
    auto message = received->get_future();
    WebSocketClient socket({.headers_ = {{"X-Test", "websocket"}}, .ca_file_ = options.ca_file_});
    std::thread::id dispatcher;
    try {
        blocked = client.GetWithCallbacks(
                "/callback-block-large",
                {.on_response_ = [started, hold](const Response& response) {
                    Expect(
                        response.body_.size() == 48 * 1024 * 1024,
                        "blocked response was truncated");
                    started->set_value(std::this_thread::get_id());
                    hold.wait();
                }}, {.max_response_body_bytes_ = 48 * 1024 * 1024});
        dispatcher = Take(running, "HTTP callback did not start");
        auto rejected =
            client.GetWithCallbacks("/callback-pressure", {.on_response_ = [](const Response&) {}});
        ExpectError(
            [&] { Take(rejected, "HTTP response was retained past the byte limit"); },
            ErrorKind::BACKPRESSURE);

        {
            Client errorClient(options);
            rejectedError = errorClient.GetWithCallbacks(
                "/callback-pressure-error", {.on_error_ = [](const Error& error) {
                    Expect(
                        error.Kind() == ErrorKind::BACKPRESSURE && !error.GetResponse(),
                        "HTTP error callback retained a response above the byte limit");
                }});
        }

        Expect(
            client.Get("/inspect", {.timeout_ = 1s}).status_ == 200,
            "slow HTTP callbacks prevented ordinary HTTP transfers");

        auto opened = socket.ConnectAsync(
            std::string(wsOrigin) + "/ws",
            {.on_message_ = [received](const WebSocketMessage& value) {
                received->set_value({std::this_thread::get_id(), value.data_});
            }});
        Take(opened, "WebSocket upgrade stalled with blocked HTTP callbacks");
        auto sent = socket.SendTextAsync("healthy websocket");
        Take(sent, "WebSocket send stalled with blocked HTTP callbacks");
        auto pong = socket.PingAsync();
        Take(pong, "Shared callback dispatcher stalled WebSocket I/O");
        Expect(message.wait_for(0ms) == std::future_status::timeout,
               "WebSocket dispatched while the shared callback thread was occupied");
    } catch (...) {
        unblock.set_value();
        throw;
    }
    unblock.set_value();
    Take(blocked, "blocked HTTP callback did not finish after release");
    const auto [socketDispatcher, echo] = Take(message, "WebSocket callback did not resume");
    Expect(socketDispatcher == dispatcher && echo == "healthy websocket",
           "WebSocket and HTTP used different callback threads or corrupted the echo");
    auto closed = socket.CloseAsync();
    Take(closed, "WebSocket close stalled after releasing the dispatcher");
    ExpectError(
        [&] { Take(rejectedError, "HTTP error backpressure callback stalled"); },
        ErrorKind::BACKPRESSURE);

    auto recovered = client.GetWithCallbacks(
        "/callback-pressure", {.on_response_ = [](const Response& response) {
            Expect(
                response.body_.size() == 16 * 1024 * 1024,
                "HTTP callback payload space did not recover");
        }});
    Take(recovered, "HTTP callback dispatch did not recover");
}

/**
 * @brief Verify WebSocket callback backpressure and budget recovery after cancellation.
 * @param options Settings for the loopback HTTP fixture.
 * @param wsOrigin Origin for the loopback WebSocket fixture.
 */
void TestWebSocketCallbackPressure(const ClientOptions& options, std::string_view wsOrigin) {
    const WebSocketOptions socketOptions{
        .headers_ = {{"X-Test", "websocket"}}, .ca_file_ = options.ca_file_};
    const auto         endpoint = std::string(wsOrigin) + "/ws-callback-pressure";
    std::promise<void> unblock;
    const auto         hold    = unblock.get_future().share();
    auto               started = std::make_shared<std::promise<void>>();
    auto               count   = std::make_shared<std::atomic<int>>(0);
    auto               running = started->get_future();
    std::vector<std::unique_ptr<WebSocketClient>> blocked;
    auto            cancelledCalls = std::make_shared<std::atomic<int>>(0);
    auto            failure        = std::make_shared<std::promise<ErrorKind>>();
    auto            rejectedKind   = failure->get_future();
    auto            recovery       = std::make_shared<std::promise<std::string>>();
    auto            recovered      = recovery->get_future();
    WebSocketClient rejected(socketOptions);
    WebSocketClient available(socketOptions);
    try {
        for (int i = 0; i < 4; ++i) {
            blocked.push_back(std::make_unique<WebSocketClient>(socketOptions));
            auto opened = blocked.back()->ConnectAsync(
                endpoint, {.on_message_ = [started, count, hold](const WebSocketMessage& message) {
                    Expect(
                        message.data_.size() == 8 * 1024 * 1024, "blocked message was truncated");
                    if (++*count == 1) {
                        started->set_value();
                    }
                    hold.wait();
                }});
            Take(opened, "callback pressure socket did not connect");
            auto sent = blocked.back()->SendTextAsync("large");
            Take(sent, "callback pressure socket could not request a large message");
            auto ping = blocked.back()->PingAsync();
            Take(ping, "large message did not reach the shared callback queue");
        }
        Take(running, "WebSocket callback did not start");

        Client client(options);
        Expect(client.Get("/inspect").status_ == 200,
               "WebSocket callbacks prevented HTTP I/O");

        auto cancelled = std::make_unique<WebSocketClient>(socketOptions);
        auto opened    = cancelled->ConnectAsync(
            endpoint,
            {.on_message_ = [cancelledCalls](const WebSocketMessage&) { ++*cancelledCalls; }});
        Take(opened, "cancellation socket did not connect");

        // The server sends the large message before answering the subsequent ping.
        for (auto* socket :
             {cancelled.get(), blocked[0].get(), blocked[1].get(), blocked[2].get()}) {
            auto sent = socket->SendTextAsync("large");
            Take(sent, "could not queue another large WebSocket message");
            auto ping = socket->PingAsync();
            Take(ping, "large WebSocket message did not reach the callback queue");
        }

        auto saturated = rejected.ConnectAsync(
            endpoint,
            {.on_message_ =
                 [](const WebSocketMessage&) {
                     throw std::runtime_error("callback payload above the budget was delivered");
                 },
             .on_error_ = [failure](const Error& error) { failure->set_value(error.Kind()); }});
        Take(saturated, "backpressure probe did not connect");
        auto sent = rejected.SendTextAsync("small");
        Take(sent, "backpressure probe could not send");
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (rejected.IsOpen() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(5ms);
        }
        Expect(!rejected.IsOpen(), "WebSocket callback payload exceeded its byte limit");

        cancelled.reset();
        auto ready = available.ConnectAsync(
            endpoint, {.on_message_ = [recovery](const WebSocketMessage& message) {
                recovery->set_value(message.data_);
            }});
        Take(ready, "WebSocket could not connect after cancelling a queued callback");
        auto retry = available.SendTextAsync("recovered");
        Take(retry, "WebSocket could not send after cancelling a queued callback");
        auto ping = available.PingAsync();
        Take(ping, "cancelled WebSocket callback did not return its payload space");
    } catch (...) {
        unblock.set_value();
        throw;
    }
    unblock.set_value();
    Expect(
        Take(rejectedKind, "WebSocket backpressure callback stalled") == ErrorKind::BACKPRESSURE,
        "WebSocket callback overflow returned the wrong error");
    Expect(
        Take(recovered, "WebSocket dispatch did not recover") == "recovered",
        "WebSocket recovery message was corrupted");
    Expect(cancelledCalls->load() == 0, "cancelled WebSocket callback ran");
}

/**
 * @brief Confirm destruction retires WebSocket handlers on the shared dispatcher.
 * @param options Options for the loopback HTTP fixture.
 * @param wsOrigin Origin for the loopback WebSocket fixture.
 */
void TestWebSocketCallbackOwnership(const ClientOptions& options, std::string_view wsOrigin) {
    Client     http(options);
    const auto dispatcher = std::make_shared<std::promise<std::thread::id>>();
    auto       expected   = dispatcher->get_future();
    auto       marker     = http.GetWithCallbacks(
        "/inspect",
        {
                      .on_response_ =
                [dispatcher](const Response&) {
                    dispatcher->set_value(std::this_thread::get_id());
                },
        });
    Take(marker, "HTTP callback thread marker did not settle");
    const auto dispatcherThread = Take(expected, "HTTP callback thread was not recorded");

    const auto retired = std::make_shared<std::promise<std::thread::id>>();
    auto       thread  = retired->get_future();
    auto       owner   = std::shared_ptr<int>(new int{}, [retired](int* value) {
        delete value;
        retired->set_value(std::this_thread::get_id());
    });
    {
        WebSocketClient socket(
            {.headers_ = {{"X-Test", "websocket"}}, .ca_file_ = options.ca_file_});
        auto opened = socket.ConnectAsync(
            std::string(wsOrigin) + "/ws",
            {
                .on_message_ = [owner = std::move(owner)](
                                   const WebSocketMessage&) { static_cast<void>(owner); },
            });
        Take(opened, "WebSocket ownership fixture did not connect");
    }
    Expect(
        Take(thread, "WebSocket destruction retained application state") == dispatcherThread,
        "WebSocket destruction retired application state on the I/O thread");
}

/**
 * @brief Saturate incomplete WebSocket messages and verify capacity returns on disconnect.
 * @param origin Loopback WS or WSS origin.
 * @param caFile Optional trust bundle for the WSS fixture.
 */
void TestWebSocketReceiveBudget(std::string_view origin, const std::filesystem::path& caFile = {}) {
    const WebSocketOptions options{.headers_ = {{"X-Test", "websocket"}}, .ca_file_ = caFile};
    const auto             endpoint = std::string(origin) + "/ws-receive-pressure";
    std::vector<std::unique_ptr<WebSocketClient>> clients;
    auto                                          released = std::make_shared<std::promise<void>>();
    auto                                          dropped  = released->get_future();
    for (std::size_t index = 0; index < 8; ++index) {
        auto socket = std::make_unique<WebSocketClient>(options);
        auto opened = socket->ConnectAsync(
            endpoint,
            {
                .on_close_ =
                    [released, index](const WebSocketMessage&) {
                        if (index == 0) {
                            released->set_value();
                        }
                    },
            });
        Take(opened, "receive budget socket did not connect");
        auto sent = socket->SendTextAsync("large");
        Take(sent, "receive budget socket could not request a fragment");

        // A subsequent pong establishes that the preceding unfinished message was read.
        auto pong = socket->PingAsync();
        Take(pong, "incomplete message prevented the control pong");
        clients.push_back(std::move(socket));
    }

    WebSocketClient probe(options);
    auto            failure  = std::make_shared<std::promise<ErrorKind>>();
    auto            rejected = failure->get_future();
    auto            opened   = probe.ConnectAsync(
        endpoint,
        {
            .on_error_ = [failure](const Error& error) { failure->set_value(error.Kind()); },
        });
    Take(opened, "receive budget probe did not connect");
    auto sent = probe.SendTextAsync("small");
    Take(sent, "receive budget probe could not send");
    Expect(
        Take(rejected, "WS assembly ignored the aggregate byte limit") == ErrorKind::BACKPRESSURE,
        "WS assembly exhaustion returned the wrong error");
    Expect(!probe.IsOpen(), "WebSocket remained open after exhausting the assembly budget");

    clients.front()->Disconnect();
    Take(dropped, "discarded WebSocket did not close");
    auto recovery    = std::make_shared<std::promise<std::string>>();
    auto complete    = recovery->get_future();
    auto reconnected = probe.ConnectAsync(
        endpoint,
        {
            .on_message_ =
                [recovery](const WebSocketMessage& message) { recovery->set_value(message.data_); },
        });
    Take(reconnected, "receive budget probe did not reconnect");
    auto retry = probe.SendTextAsync("recovered");
    Take(retry, "receive budget probe could not retry");
    Expect(
        Take(complete, "discarding unfinished messages did not free receive space") == "recovered",
        "WebSocket recovery message was corrupted");
    auto closed = probe.CloseAsync();
    Take(closed, "reassembled WebSocket did not close cleanly");
}

/**
 * @brief Verify message deadlines during idle and continuous fragment delivery.
 * @param origin Loopback WS or WSS origin.
 * @param caFile Optional trust bundle for the WSS fixture.
 */
void TestWebSocketMessageTimeout(
    std::string_view             origin,
    const std::filesystem::path& caFile = {}) {
    const WebSocketOptions options{
        .headers_         = {{"X-Test", "websocket"}},
        .receive_timeout_ = 1s,
        .ca_file_         = caFile,
        .message_timeout_ = 200ms,
    };
    const auto      endpoint  = std::string(origin) + "/ws";
    auto            failure   = std::make_shared<std::promise<ErrorKind>>();
    auto            result    = failure->get_future();
    auto            delivered = std::make_shared<std::atomic<bool>>(false);
    WebSocketClient asynchronous(options);
    auto            opened = asynchronous.ConnectAsync(
        endpoint,
        {
            .on_message_ = [delivered](const WebSocketMessage&) { delivered->store(true); },
            .on_error_   = [failure](const Error& error) { failure->set_value(error.Kind()); },
        });
    Take(opened, "assembly deadline socket did not connect");
    auto sent = asynchronous.SendTextAsync("idle-fragment");
    Take(sent, "assembly deadline request did not send");
    Expect(
        Take(result, "asynchronous message assembly did not time out") == ErrorKind::TIMEOUT,
        "asynchronous message assembly returned the wrong error");
    Expect(!asynchronous.IsOpen() && !delivered->load(), "timed-out fragments remained active");

    WebSocketClient synchronous(options);
    synchronous.Connect(endpoint);
    synchronous.SendText("steady-fragments");
    ExpectError([&] { static_cast<void>(synchronous.Receive()); }, ErrorKind::TIMEOUT);
    Expect(!synchronous.IsOpen(), "synchronous message assembly timeout left the socket open");
}

/**
 * @brief Interrupt an incoming message and verify callback order and reconnection.
 * @param endpoint Loopback WebSocket origin.
 * @param fault Fixture path selecting the disconnection mode.
 * @param caFile Optional trust bundle for the WSS fixture.
 */
void TestWebSocketFault(
    std::string_view             endpoint,
    std::string_view             fault,
    const std::filesystem::path& caFile = {}) {
    std::mutex                     mutex;
    std::vector<std::string>       events;
    std::promise<void>             marker;
    auto                           marked = marker.get_future();
    std::promise<WebSocketMessage> closed;
    auto                           closing = closed.get_future();
    std::promise<std::string>      afterReconnect;
    auto                           reconnectedMessage = afterReconnect.get_future();
    std::promise<std::string>      siblingEcho;
    auto                           echo = siblingEcho.get_future();
    const WebSocketOptions         options{
        .headers_         = {{"X-Test", "websocket"}},
        .receive_timeout_ = 4s,
        .ping_timeout_    = 3s,
        .ca_file_         = caFile};
    WebSocketClient affected(options);
    auto            connected = affected.ConnectAsync(
        std::string(endpoint) + std::string(fault),
        {
            .on_message_ =
                [&](const WebSocketMessage& message) {
                    std::lock_guard lock(mutex);
                    events.push_back(message.data_);
                    if (message.data_ == "before drop") {
                        marker.set_value();
                    }
                },
            .on_error_ =
                [&](const Error& error) {
                    std::lock_guard lock(mutex);
                    events.emplace_back(
                        error.Kind() == ErrorKind::TRANSPORT ? "transport error" : "other error");
                },
            .on_close_ =
                [&](const WebSocketMessage& message) {
                    std::lock_guard lock(mutex);
                    events.emplace_back("close");
                    closed.set_value(message);
                },
        });
    Take(connected, "fault WebSocket did not connect");

    // The fourth neighbor shares the affected connection's reactor.
    std::vector<std::unique_ptr<WebSocketClient>> neighbors;
    for (int index = 0; index < 4; ++index) {
        auto            socket = std::make_unique<WebSocketClient>(options);
        WebSocketEvents callbacks;
        if (index == 3) {
            callbacks.on_message_ = [&](const WebSocketMessage& message) {
                siblingEcho.set_value(message.data_);
            };
        }
        auto ready = socket->ConnectAsync(std::string(endpoint) + "/ws", std::move(callbacks));
        Take(ready, "WebSocket sibling did not connect");
        neighbors.push_back(std::move(socket));
    }

    auto ping = affected.PingAsync("drop before pong");
    Take(marked, "the server did not begin the WebSocket fault");
    auto write = neighbors.back()->SendTextAsync("sibling is healthy");
    Take(write, "WebSocket sibling send did not finish");
    Expect(
        Take(echo, "WebSocket sibling echo did not arrive") == "sibling is healthy",
        "WebSocket peer data was corrupted during a sibling failure");
    ExpectError(
        [&] { Take(ping, "pending ping did not fail after link loss"); }, ErrorKind::TRANSPORT);
    const auto close = Take(closing, "abrupt WebSocket close was not reported");
    Expect(
        !affected.IsOpen() && !close.close_code_,
        "abrupt close was reported as a peer close frame");
    {
        std::lock_guard lock(mutex);
        Expect(
            events == std::vector<std::string>{"before drop", "transport error", "close"},
            "fragment leak, duplicate event or out-of-order close after link loss");
    }

    auto reconnect = affected.ConnectAsync(
        std::string(endpoint) + "/ws",
        {
            .on_message_ =
                [&](const WebSocketMessage& message) { afterReconnect.set_value(message.data_); },
        });
    Take(reconnect, "WebSocket client could not reconnect after link loss");
    auto sent = affected.SendTextAsync("new connection");
    Take(sent, "send after WebSocket reconnect did not finish");
    Expect(
        Take(reconnectedMessage, "reconnected WebSocket echo did not arrive") == "new connection",
        "incomplete message from the old WebSocket leaked into the new connection");
    auto graceful = affected.CloseAsync();
    Take(graceful, "reconnected WebSocket did not close gracefully");
}

/**
 * @brief Reset the peer while output is blocked and check that every write settles.
 * @param endpoint Loopback WebSocket origin.
 * @param caFile Optional trust bundle for the WSS fixture.
 */
void TestWebSocketWriteFault(std::string_view endpoint, const std::filesystem::path& caFile = {}) {
    std::promise<std::string>      marker;
    auto                           marked = marker.get_future();
    std::promise<WebSocketMessage> closed;
    auto                           closing         = closed.get_future();
    std::atomic<int>               transportErrors = 0;
    WebSocketClient                socket({
        .headers_      = {{"X-Test", "websocket"}},
        .send_timeout_ = 6s,
        .ca_file_      = caFile,
    });
    auto                           connected = socket.ConnectAsync(
        std::string(endpoint) + "/ws-fault-write",
        {
            .on_message_ =
                [&](const WebSocketMessage& message) { marker.set_value(message.data_); },
            .on_error_ =
                [&](const Error& error) {
                    if (error.Kind() == ErrorKind::TRANSPORT) {
                        ++transportErrors;
                    }
                },
            .on_close_ = [&](const WebSocketMessage& message) { closed.set_value(message); },
        });
    Take(connected, "write-fault WebSocket did not connect");
    auto active = socket.SendBinaryAsync(std::string(8 * 1024 * 1024, 'x'));
    auto queued = socket.SendTextAsync("queued during write");
    Expect(
        Take(marked, "server did not begin the fault during send") == "before write drop" &&
            active.wait_for(0ms) == std::future_status::timeout,
        "socket was not blocked when the server reset it");
    Client monitor({.ca_file_ = caFile});
    const auto release = "http" + std::string(endpoint.substr(2)) + "/api/write-fault-release";
    Expect(monitor.Get(release, {.timeout_ = 2s}).status_ == 200, "could not reset the blocked write");
    ExpectError([&] { Take(active, "active send hung after TCP reset"); }, ErrorKind::TRANSPORT);
    ExpectError([&] { Take(queued, "queued send hung after TCP reset"); }, ErrorKind::TRANSPORT);
    const auto close = Take(closing, "write failure did not report a close event");
    Expect(
        !socket.IsOpen() && !close.close_code_ && transportErrors.load() == 1,
        "write failure left a socket open or reported duplicate transport errors");
}

/**
 * @brief Verify URL parsing and borrowed component values.
 */
void TestUrl() {
    const Url url("https://[::1]:8443/a%20b?repeat=1&repeat=2#top");
    Expect(
        url.Scheme() == "https" && url.Host() == "[::1]" && url.Port() == 8443,
        "URL authority parsing failed");
    Expect(
        url.Path() == "/a%20b" && url.Query() == "repeat=1&repeat=2" && url.Fragment() == "top",
        "URL component parsing failed");
    Expect(
        Url("https://example.test").Path() == "/" && !Url("https://example.test").Port(),
        "URL defaults are incorrect");
    Expect(Url("wss://example.test/socket").Scheme() == "wss", "WebSocket URL parsing failed");
}

/**
 * @brief Check HTTP methods, response handling and deadlines.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestRequests(const ClientOptions& options) {
    Client     client(options);
    const auto response = client.Get(
        "/inspect?first=1#fragment",
        {
            .headers_ = {{"x-default", "request"}},
            .params_  = {{"k&", "a b"}, {"dup", "1"}, {"dup", "2"}}
    });
    Expect(response.status_ == 200, "GET failed");
    Expect(response.body_ == "/api/inspect?first=1&k%26=a%20b&dup=1&dup=2", response.body_);
    Expect(response.Header("X-DEFAULT") == "request", "header override failed");
    Expect(
        std::count_if(response.headers_.begin(), response.headers_.end(),
                      [](const auto& header) { return header.first == "X-Repeat"; }) == 2,
        "repeated response headers were lost");

    const auto json = client.PostJson("/echo", R"({"ok":true})");
    Expect(
        json.body_ == R"({"ok":true})" && json.Header("X-Type") == "application/json",
        "JSON POST failed");
    const std::string binary("a\0b", 3);
    const auto        patch = client.Request(Method::PATCH, "/echo", binary);
    Expect(patch.body_ == binary && patch.Header("X-Method") == "PATCH", "PATCH echo failed");
    Expect(client.Request(Method::HEAD, "/inspect").body_.empty(), "HEAD returned a body");
    Expect(client.Get("/compressed").body_ == "compressed response", "gzip decoding failed");

    bool caught = false;
    try {
        static_cast<void>(client.Get("/missing"));
    } catch (const Error& error) {
        caught = true;
        Expect(
            error.Kind() == ErrorKind::HTTP && error.GetResponse() &&
                error.GetResponse()->status_ == 404 && error.GetResponse()->body_ == "missing",
            "HTTP status error lost its response");
    }
    Expect(
        caught && client.Get("/missing", {.throw_on_http_error_ = false}).status_ == 404,
        "HTTP status policy failed");

    ExpectError(
        [&] { static_cast<void>(client.Get("/slow", {.timeout_ = 30ms})); }, ErrorKind::TIMEOUT);
    auto first  = client.GetAsync("/parallel-first");
    auto second = client.GetAsync("/parallel-second");
    Expect(
        first.get().status_ == 200 && second.get().status_ == 200,
        "async transfers did not run concurrently");

    auto serialOptions                     = options;
    serialOptions.max_concurrent_requests_ = 1;
    Client serial(serialOptions);
    auto   slow   = serial.GetAsync("/slow");
    auto   queued = serial.GetAsync("/inspect", {.timeout_ = 30ms});
    Expect(queued.wait_for(500ms) == std::future_status::ready, "queued deadline was missed");
    ExpectError([&] { static_cast<void>(queued.get()); }, ErrorKind::TIMEOUT);
    Expect(slow.get().status_ == 200, "queued timeout affected another request");
}

/**
 * @brief Verify HTTP size limits, queue backpressure and capacity recovery.
 * @param options Settings for the loopback HTTP fixture.
 * @throws std::runtime_error If a bound is missed or healthy work cannot proceed afterward.
 */
void TestHttpLimits(ClientOptions options) {
    options.max_request_body_bytes_         = 4;
    options.max_response_body_bytes_        = 1024;
    options.max_response_header_bytes_      = 256;
    options.max_pending_operations_         = 2;
    options.max_pending_request_body_bytes_ = 4;
    options.max_concurrent_requests_        = 1;
    Client limited(options);

    ExpectError(
        [&] { static_cast<void>(limited.Post("/echo", "12345")); }, ErrorKind::INVALID_REQUEST);
    Expect(limited.Post("/echo", "1234").body_ == "1234", "request at its byte limit failed");
    ExpectError(
        [&] { static_cast<void>(limited.Get("/oversized-header")); },
        ErrorKind::RESPONSE_TOO_LARGE);
    ExpectError(
        [&] { static_cast<void>(limited.Get("/fault-slow", {.max_response_body_bytes_ = 6})); },
        ErrorKind::RESPONSE_TOO_LARGE);

    std::promise<ErrorKind> callbackError;
    auto                    callbackKind = callbackError.get_future();
    auto                    oversized    = limited.GetWithCallbacks(
        "/compressed-large",
        {.on_error_ = [&](const Error& error) { callbackError.set_value(error.Kind()); }});
    ExpectError(
        [&] { Take(oversized, "decoded body limit did not settle"); },
        ErrorKind::RESPONSE_TOO_LARGE);
    Expect(
        Take(callbackKind, "decoded body limit did not reach on_error") ==
            ErrorKind::RESPONSE_TOO_LARGE,
        "decoded body limit had the wrong error kind");
    Expect(
        limited.Get("/compressed-large", {.max_response_body_bytes_ = 4096}).body_.size() == 4096,
        "response at the overridden body byte limit failed");
    Expect(
        limited.Request(Method::HEAD, "/inspect", {}, {.max_response_body_bytes_ = 0})
            .body_.empty(),
        "HEAD failed with a zero response body limit");

    Client monitor(options);
    auto   active = limited.GetAsync("/queue-blocker");
    Expect(monitor.Get("/queue-ready").status_ == 200, "queue fixture did not start");
    auto admitted      = limited.PostAsync("/echo", "1234");
    auto bytesRejected = limited.PostAsync("/echo", "1");
    ExpectError(
        [&] { static_cast<void>(Take(bytesRejected, "HTTP byte rejection stalled")); },
        ErrorKind::BACKPRESSURE);
    auto follow   = limited.GetAsync("/inspect");
    auto rejected = limited.GetAsync("/inspect");
    auto clear    = limited.ClearCookiesAsync();
    ExpectError(
        [&] { static_cast<void>(Take(rejected, "HTTP queue rejection stalled")); },
        ErrorKind::BACKPRESSURE);
    ExpectError([&] { Take(clear, "cookie queue rejection stalled"); }, ErrorKind::BACKPRESSURE);
    Expect(monitor.Get("/queue-release").status_ == 200, "queue fixture did not release");
    Expect(Take(active, "active HTTP request stalled").status_ == 200, "active request failed");
    Expect(Take(admitted, "queued HTTP upload stalled").body_ == "1234", "admitted upload failed");
    Expect(Take(follow, "queued HTTP request stalled").status_ == 200, "admitted request failed");
    limited.ClearCookies();
    Expect(limited.Post("/echo", "1234").body_ == "1234", "HTTP queue capacity was not restored");
}

/**
 * @brief Verify that independent HTTP sessions share and return request capacity.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestHttpRequestBudget(const ClientOptions& options) {
    constexpr std::size_t                kUploadBytes = 24 * 1024 * 1024;
    const std::string                    body(kUploadBytes, 'x');
    Net::StopSource                     stop;
    std::vector<std::unique_ptr<Client>> clients;
    std::array<std::future<Response>, 5> held;
    for (auto& upload : held) {
        clients.push_back(std::make_unique<Client>(options));
        upload = clients.back()->PostAsync(
            "/upload-budget-hold", body, {.timeout_ = 8s, .stop_token_ = stop.get_token()});
    }

    Client probe(options);
    auto   excess = probe.PostAsync("/upload-budget-hold", body);
    ExpectError(
        [&] { static_cast<void>(Take(excess, "HTTP request backpressure did not settle")); },
        ErrorKind::BACKPRESSURE);
    bool reported = false;
    auto callback =
        probe.PostWithCallbacks("/upload-budget-hold", body, {.on_error_ = [&](const Error& error) {
                                    reported = error.Kind() == ErrorKind::BACKPRESSURE;
                                }});
    ExpectError(
        [&] { Take(callback, "HTTP request backpressure callback did not settle"); },
        ErrorKind::BACKPRESSURE);
    Expect(reported, "request budget error did not reach the callback");
    Expect(probe.Get("/inspect").status_ == 200, "large uploads blocked a small request");

    stop.request_stop();
    for (auto& upload : held) {
        ExpectError(
            [&] { static_cast<void>(Take(upload, "cancelled upload did not settle")); },
            ErrorKind::CANCELLED);
    }
    const auto response = probe.Post("/echo", body);
    Expect(response.body_ == body, "upload capacity did not return after cancellation");
    Expect(probe.Get("/upload-budget-release").status_ == 200, "upload fixture did not release");
}

/**
 * @brief Fill the process-wide request count with small operations and verify recovery.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestHttpAdmission(ClientOptions options) {
    constexpr std::size_t kAdmissionLimit = 8192;
    Client probe(options);
    options.max_concurrent_requests_ = 1;
    options.max_pending_operations_  = kAdmissionLimit;
    Client serial(options);
    Net::StopSource stop;
    std::vector<std::future<Response>> requests;
    requests.reserve(kAdmissionLimit);
    const RequestOptions request{.timeout_ = 20s, .stop_token_ = stop.get_token()};
    requests.push_back(serial.GetAsync("/admission-hold", request));
    try {
        for (std::size_t index = 1; index < kAdmissionLimit; ++index) {
            requests.push_back(serial.GetAsync("/inspect", request));
        }
        auto overflow = probe.GetAsync("/inspect");
        ExpectError(
            [&] { static_cast<void>(Take(overflow, "HTTP admission rejection stalled")); },
            ErrorKind::BACKPRESSURE);
    } catch (...) {
        stop.request_stop();
        throw;
    }
    stop.request_stop();
    for (auto& pending : requests) {
        ExpectError(
            [&] { static_cast<void>(Take(pending, "HTTP cancellation stalled at capacity")); },
            ErrorKind::CANCELLED);
    }
    Expect(probe.Get("/inspect").status_ == 200, "global HTTP admission did not recover");
}

/**
 * @brief Verify live response budget recovery after completion, reset and cancellation.
 * @param options Settings for the loopback HTTP fixture.
 */
void TestHttpReceiveBudget(const ClientOptions& options) {
    Client                               holder(options);
    Client                               probe(options);
    Net::StopSource                     stop;
    std::array<std::future<Response>, 7> held;
    for (std::size_t index = 0; index < held.size(); ++index) {
        held[index] = holder.GetAsync(
            index == 0 ? "/receive-hold-reset" : "/receive-hold",
            {.timeout_ = 8s, .stop_token_ = index == 1 ? stop.get_token() : Net::StopToken{}});
    }
    Expect(
        probe.Get("/receive-ready", {.timeout_ = 5s}).status_ == 200,
        "the server did not buffer the outstanding HTTP bodies");
    // Probing while socket buffers are still draining can reject a held transfer instead.
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (Detail::BufferedHttpResponseBytes() < held.size() * 18 * 1024 * 1024) {
        Expect(std::chrono::steady_clock::now() < deadline, "HTTP receive budget did not fill");
        std::this_thread::sleep_for(10ms);
    }
    ExpectError([&] { static_cast<void>(probe.Get("/callback-pressure", {.timeout_ = 1s})); },
                ErrorKind::BACKPRESSURE);
    Expect(probe.Get("/inspect").status_ == 200, "the HTTP receive budget blocked a small request");
    stop.request_stop();
    ExpectError(
        [&] { static_cast<void>(Take(held[1], "cancelled response did not release its budget")); },
        ErrorKind::CANCELLED);
    Expect(
        probe.Get("/callback-pressure").body_.size() == 16 * 1024 * 1024,
        "cancellation did not return receive capacity while other transfers were active");
    Expect(probe.Get("/receive-release").status_ == 200, "held HTTP responses were not released");
    ExpectError(
        [&] { static_cast<void>(Take(held.front(), "reset HTTP response did not finish")); },
        ErrorKind::TRANSPORT);
    for (std::size_t index = 2; index < held.size(); ++index) {
        Expect(
            Take(held[index], "held HTTP response did not finish").body_.size() ==
                18 * 1024 * 1024 + 1,
            "held HTTP response was truncated");
    }
    Expect(
        probe.Get("/callback-block").body_.size() == 12 * 1024 * 1024,
        "live HTTP receive budget did not recover");
}

/**
 * @brief Exercise automatic cookie use, persistence and clearing.
 * @param options Settings for the persistent loopback session.
 */
void TestCookies(const ClientOptions& options) {
    {
        Client     client(options);
        const auto login = client.Post("/login", "");
        Expect(
            login.body_ == "session=one" && login.url_.ends_with("/api/private/cookies"),
            "redirect did not apply a cookie");
        Expect(login.Header("X-Intermediate").empty(), "redirect headers leaked into response");
        Expect(std::filesystem::is_regular_file(options.cookie_file_), "cookie file missing");
        Expect(client.Get("/cookies").body_.empty(), "cookie escaped its path");
        for (int index = 0; index < 4; ++index) {
            Expect(
                Client({.base_url_ = options.base_url_}).Get("/private/cookies").body_.empty(),
                "new session inherited another client's cookies");
        }
    }
    {
        Client client(options);
        Expect(client.Get("/private/cookies").body_ == "session=one", "saved cookie did not load");
        static_cast<void>(client.Get("/delete-cookie"));
        Expect(client.Get("/private/cookies").body_.empty(), "server could not delete cookie");

        auto request = client.GetAsync("/late-cookie");
        auto clear   = client.ClearCookiesAsync();
        auto next    = client.GetAsync("/private/cookies");
        request.get();
        clear.get();
        Expect(next.get().body_.empty(), "a cookie from before the clear survived");
        Expect(!std::filesystem::exists(options.cookie_file_), "clear left cookie file behind");

        static_cast<void>(client.Post("/login", ""));
        auto held = client.GetAsync("/slow");
        auto expired = client.ClearCookiesAsync(50ms);
        ExpectError([&] { Take(expired, "cookie clear waited for earlier requests"); },
                    ErrorKind::TIMEOUT);
        ExpectError([&] { client.ClearCookies(50ms); }, ErrorKind::TIMEOUT);
        static_cast<void>(Take(held, "request ahead of cookie clear stalled"));
        Expect(client.Get("/private/cookies").body_ == "session=one" &&
                   std::filesystem::is_regular_file(options.cookie_file_),
               "expired cookie clear changed the session");
        client.ClearCookies(2s);
        Expect(client.Get("/private/cookies").body_.empty(), "manual clear left cookies in memory");
    }
    Client reopened(options);
    Expect(reopened.Get("/private/cookies").body_.empty(), "manual clear left persisted cookies");
}

/**
 * @brief Verify a session can persist a later response after a jar write failure.
 * @param options Settings for the persistent loopback session.
 */
void TestCookieWriteRetry(const ClientOptions& options) {
    Client client(options);
    std::filesystem::create_directory(options.cookie_file_);
    ExpectError([&] { static_cast<void>(client.Get("/late-cookie")); }, ErrorKind::COOKIE_STORAGE);
    auto missing = client.GetAsync("/missing");
    try {
        static_cast<void>(Take(missing, "HTTP status was lost while saving cookies"));
        throw std::runtime_error("HTTP 404 unexpectedly succeeded while the cookie jar was blocked");
    } catch (const Error& error) {
        Expect(error.Kind() == ErrorKind::HTTP && error.Status() == 404 && error.GetResponse() &&
                   error.GetResponse()->body_ == "missing",
               "Cookie storage failure masked the HTTP response");
    }
    auto truncated = client.GetAsync("/fault-chunk");
    ExpectError([&] { Take(truncated, "Truncated response did not settle"); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(client.Get("/download-binary", {.max_response_body_bytes_ = 1})); },
                ErrorKind::RESPONSE_TOO_LARGE);
    ExpectError([&] { client.ClearCookies(); }, ErrorKind::COOKIE_STORAGE);
    std::filesystem::remove(options.cookie_file_);
    Expect(client.Get("/private/cookies").body_ == "session=late", "failed save lost the cookie");
    Expect(std::filesystem::is_regular_file(options.cookie_file_), "failed save was not retried");
    client.ClearCookies();
}

/**
 * @brief Exercise callback completion for every asynchronously queued WebSocket operation.
 * @param endpoint Plain loopback WebSocket fixture origin.
 */
void TestWebSocketOperationCallbacks(std::string_view endpoint) {
    WebSocketClient socket({.headers_ = {{"X-Test", "websocket"}},
                            .buffer_received_messages_ = true});
    TestSupport::CallbackResult<void>([&](auto callback) {
        return socket.ConnectWithCallback(std::string(endpoint) + "/ws", std::move(callback));
    });
    TestSupport::CallbackResult<void>([&](auto callback) {
        return socket.SendTextWithCallback("callback text", std::move(callback));
    });
    Expect(TestSupport::CallbackResult<WebSocketMessage>([&](auto callback) {
               return socket.ReceiveWithCallback(std::move(callback));
           }).data_ == "callback text", "WebSocket text callback changed the echoed payload");
    const std::string binary("a\0b", 3);
    TestSupport::CallbackResult<void>([&](auto callback) {
        return socket.SendBinaryWithCallback(binary, std::move(callback));
    });
    Expect(TestSupport::CallbackResult<WebSocketMessage>([&](auto callback) {
               return socket.ReceiveWithCallback(std::move(callback));
           }).data_ == binary, "WebSocket binary callback changed the echoed payload");
    TestSupport::CallbackResult<void>([&](auto callback) {
        return socket.PingWithCallback(std::move(callback), "callback");
    });
    Expect(TestSupport::CallbackResult<WebSocketMessage>([&](auto callback) {
               return socket.ReceiveWithCallback(std::move(callback));
           }).data_ == "during ping", "WebSocket lost data received while awaiting Pong");
    TestSupport::CallbackError<WebSocketMessage>([&](auto callback) {
        return socket.ReceiveWithCallback(std::move(callback), 30ms);
    }, ErrorKind::TIMEOUT);
    TestSupport::CallbackResult<void>([&](auto callback) {
        return socket.CloseWithCallback(std::move(callback));
    });
}

/**
 * @brief Verify that work waiting during an upgrade inherits the terminal handshake failure.
 * @param endpoint Plain WebSocket fixture origin.
 */
void TestWebSocketHandshakeFailure(std::string_view endpoint) {
    WebSocketClient socket({.headers_ = {{"X-Test", "websocket"}}, .handshake_timeout_ = 350ms,
                            .send_timeout_ = 3s, .receive_timeout_ = 3s});
    auto opening = socket.ConnectAsync(std::string(endpoint) + "/ws-handshake-timeout");
    auto sending = socket.SendTextAsync("queued during upgrade");
    auto reading = socket.ReceiveAsync();
    ExpectError([&] { Take(opening, "WebSocket upgrade did not settle"); }, ErrorKind::TIMEOUT);
    ExpectError([&] { Take(sending, "WebSocket send survived the failed upgrade"); }, ErrorKind::TIMEOUT);
    ExpectError([&] { Take(reading, "WebSocket read survived the failed upgrade"); }, ErrorKind::TIMEOUT);
    auto reconnected = socket.ConnectAsync(std::string(endpoint) + "/ws");
    Take(reconnected, "WebSocket reconnect stalled");
    Expect(socket.IsOpen(), "WebSocket did not recover after the failed upgrade");
    auto closing = socket.CloseAsync();
    Take(closing, "WebSocket did not close after reconnecting");
}

/**
 * @brief Verify exclusive jar ownership and recovery after a rejected oversized file.
 * @param options Settings for the persistent loopback session.
 */
void TestCookieFileOwnership(ClientOptions options) {
    {
        Client owner(options);
        auto alias = options;
        alias.cookie_file_ = options.cookie_file_.parent_path() / "." / options.cookie_file_.filename();
        try {
            Client competing(alias);
            throw std::runtime_error("another client acquired the same cookie jar");
        } catch (const Error& error) {
            Expect(error.Kind() == ErrorKind::COOKIE_STORAGE && error.SystemCode() &&
                       error.SystemCode().category() == std::system_category() &&
                       error.CurlCode() == 0,
                   "competing cookie jar lost the underlying lock error");
        }
    }
    {
        Client reopened(options);
        Expect(reopened.Get("/inspect").status_ == 200, "cookie jar owner could not be replaced");
    }

    options.cookie_file_ = options.cookie_file_.parent_path() / "oversized.cookies";
    {
        std::ofstream file(options.cookie_file_, std::ios::binary);
        Expect(static_cast<bool>(file), "cannot create oversized cookie fixture");
    }
    std::filesystem::resize_file(options.cookie_file_, 8 * 1024 * 1024 + 1);
    ExpectError([&] { Client oversized(options); }, ErrorKind::COOKIE_STORAGE);
    std::filesystem::remove(options.cookie_file_);
    Client clean(options);
    Expect(clean.Get("/inspect").status_ == 200, "failed cookie import did not release its lock");
}

/**
 * @brief Exercise synchronous WebSocket frames, deadlines and disconnection.
 * @param base Loopback HTTP origin used to derive the WS origin.
 */
void TestWebSocket(const std::string& base) {
    const std::string endpoint = "ws" + base.substr(4);
    WebSocketClient   socket(
        {.headers_           = {{"X-Test", "websocket"}},
         .handshake_timeout_ = 300ms,
         .send_timeout_      = 200ms,
         .receive_timeout_   = 2s,
         .ping_timeout_      = 100ms,
         .close_timeout_     = 100ms});
    const auto started = std::chrono::steady_clock::now();
    ExpectError([&] { socket.Connect(endpoint + "/ws-handshake-timeout"); }, ErrorKind::TIMEOUT);
    Expect(std::chrono::steady_clock::now() - started < 900ms, "handshake deadline was missed");
    socket.Connect(endpoint + "/ws");
    Expect(socket.IsOpen(), "WebSocket failed to connect");
    ExpectError([&] { static_cast<void>(socket.Receive(20ms)); }, ErrorKind::TIMEOUT);
    Expect(socket.IsOpen(), "receive timeout closed the socket");

    auto reader = std::async(std::launch::async, [&] { return socket.Receive(); });
    socket.SendText("duplex");
    const auto echoed = reader.get();
    Expect(
        echoed.type_ == WebSocketMessageType::TEXT && echoed.data_ == "duplex",
        "WebSocket duplex text did not echo");
    const std::string binary("a\0b", 3);
    socket.SendBinary(binary);
    const auto bytes = socket.Receive();
    Expect(
        bytes.type_ == WebSocketMessageType::BINARY && bytes.data_ == binary,
        "WebSocket binary data changed");
    const std::string large(200000, 'x');
    socket.SendBinary(large);
    Expect(socket.Receive().data_ == large, "multi-chunk WebSocket message was corrupted");
    socket.SendText("");
    Expect(socket.Receive().data_.empty(), "empty message did not round-trip");
    socket.SendText("fragment");
    Expect(socket.Receive().data_ == "fragmented", "fragmented message was not assembled");
    socket.SendText("slow-fragment");
    ExpectError([&] { static_cast<void>(socket.Receive(30ms)); }, ErrorKind::TIMEOUT);
    Expect(socket.Receive().data_ == "slow message", "receive timeout lost a partial message");
    socket.Ping("heartbeat");
    Expect(socket.Receive().data_ == "during ping", "ping dropped an application message");
    socket.Close(1000, "done");
    Expect(!socket.IsOpen(), "graceful close left the socket open");

    socket.Connect(endpoint + "/ws-silent");
    ExpectError([&] { socket.Ping("no pong"); }, ErrorKind::TIMEOUT);
    ExpectError([&] { socket.Close(); }, ErrorKind::TIMEOUT);
    Expect(!socket.IsOpen(), "close timeout left the socket open");
    socket.Connect(endpoint + "/ws");
    socket.SendText("peer-close");
    const auto close = socket.Receive();
    Expect(
        close.type_ == WebSocketMessageType::CLOSE && close.close_code_ == 1000 &&
            close.data_ == "peer" && !socket.IsOpen(),
        "peer close was not handled");

    socket.Connect(endpoint + "/ws-send-timeout");
    const std::string blocked(8 * 1024 * 1024, 'x');
    ExpectError([&] { socket.SendBinary(blocked); }, ErrorKind::TIMEOUT);
    Expect(!socket.IsOpen(), "partial send timeout left the socket open");

    socket.Connect(endpoint + "/ws-silent");
    auto waiting = std::async(std::launch::async, [&] {
        ExpectError([&] { static_cast<void>(socket.Receive()); }, ErrorKind::TRANSPORT);
    });
    Expect(waiting.wait_for(30ms) == std::future_status::timeout, "receive did not wait");
    socket.Disconnect();
    Expect(
        waiting.wait_for(500ms) == std::future_status::ready,
        "disconnect did not wake the waiting receiver");
    waiting.get();
}

/**
 * @brief Cancel a blocking upgrade after the peer receives it and reconnect the same client.
 * @param options Settings for the loopback HTTP fixture and TLS trust.
 * @param origin Loopback WS or WSS origin.
 */
void TestWebSocketCancelSyncUpgrade(const ClientOptions& options, std::string_view origin) {
    Client          monitor(options);
    WebSocketClient socket(
        {.headers_ = {{"X-Test", "websocket"}}, .handshake_timeout_ = 2500ms,
         .ca_file_ = options.ca_file_});
    auto opening = std::async(std::launch::async, [&] {
        socket.Connect(std::string(origin) + "/ws-sync-upgrade-stall");
    });
    Expect(
        monitor.Get("/sync-upgrade-started").status_ == 200,
        "the peer never received the blocking WebSocket upgrade");
    Expect(!socket.IsOpen(), "WebSocket was marked open before the upgrade completed");
    bool rejected = false;
    try {
        static_cast<void>(socket.ConnectAsync(std::string(origin) + "/ws"));
    } catch (const std::logic_error&) {
        rejected = true;
    }
    Expect(rejected, "a second WebSocket upgrade started while one was pending");
    const auto started = std::chrono::steady_clock::now();
    socket.Disconnect();
    Expect(
        std::chrono::steady_clock::now() - started < 800ms,
        "disconnect waited for a blocking WebSocket upgrade");
    socket.Connect(std::string(origin) + "/ws");
    Expect(
        opening.wait_for(800ms) == std::future_status::ready,
        "cancelled blocking WebSocket upgrade remained pending");
    ExpectError([&] { opening.get(); }, ErrorKind::CANCELLED);
    Expect(
        monitor.Get("/sync-upgrade-closed").status_ == 200,
        "the cancelled blocking WebSocket upgrade left its socket open");
    socket.SendText("after cancellation");
    Expect(socket.Receive().data_ == "after cancellation", "the new WebSocket was displaced");
    socket.Close();
}

/**
 * @brief Verify asynchronous callback order, cancellation and idle deadlines.
 * @param base Loopback HTTP origin used to derive the WS origin.
 */
void TestWebSocketEvents(std::string_view base) {
    const std::string              endpoint = "ws" + std::string(base.substr(4));
    std::promise<WebSocketMessage> closed;
    auto                           result = closed.get_future();
    const auto                     caller = std::this_thread::get_id();
    std::vector<std::string>       events;
    WebSocketClient                socket({.headers_ = {{"X-Test", "websocket"}}});
    auto                           connected = socket.ConnectAsync(
        endpoint + "/ws",
        {.on_open_ =
             [&] {
                 Expect(std::this_thread::get_id() != caller, "open callback ran on the caller");
                 events.emplace_back("open");
                 std::string text = "from callback";
                 static_cast<void>(socket.SendTextAsync(text));
                 text.clear();
             },
         .on_message_ =
             [&](const WebSocketMessage& message) {
                 events.push_back(message.data_);
                 if (message.data_ == "from callback") {
                     static_cast<void>(socket.PingAsync("event ping"));
                 } else if (message.data_ == "during ping") {
                     static_cast<void>(socket.CloseAsync(1000, "event close"));
                 }
             },
         .on_error_ =
             [&](const Error& error) { closed.set_exception(std::make_exception_ptr(error)); },
         .on_close_ =
             [&](const WebSocketMessage& message) {
                 events.emplace_back("close");
                 closed.set_value(message);
             }});
    connected.get();
    Expect(result.wait_for(2s) == std::future_status::ready, "WebSocket events did not complete");
    const auto close = result.get();
    Expect(close.close_code_ == 1000 && close.data_ == "event close", "close event lost peer data");
    Expect(
        events == std::vector<std::string>{"open", "from callback", "during ping", "close"},
        "WebSocket events arrived out of order");

    // Connect can be cancelled before an endpoint finishes its upgrade.
    auto cancelled = socket.ConnectAsync(endpoint + "/ws-handshake-timeout");
    auto pending   = socket.SendBinaryAsync("cancelled data");
    socket.Disconnect();
    Expect(
        cancelled.wait_for(500ms) == std::future_status::ready, "handshake cancellation stalled");
    ExpectError([&] { cancelled.get(); }, ErrorKind::TRANSPORT);
    ExpectError([&] { pending.get(); }, ErrorKind::TRANSPORT);

    std::promise<ErrorKind> idle;
    auto                    idleError = idle.get_future();
    WebSocketClient silent({.headers_ = {{"X-Test", "websocket"}}, .receive_timeout_ = 25ms});
    auto            waiting = silent.ConnectAsync(
        endpoint + "/ws-silent",
        {
            .on_error_ =
                [&](const Error& error) {
                    silent.Disconnect();
                    idle.set_value(error.Kind());
                },
        });
    waiting.get();
    Expect(
        idleError.wait_for(1s) == std::future_status::ready, "event receive timeout did not fire");
    Expect(idleError.get() == ErrorKind::TIMEOUT, "event receive timeout was misclassified");
}

/**
 * @brief Verify an incoming Close can also complete an already queued CloseAsync.
 * @param options Settings for the loopback HTTP fixture and TLS trust.
 * @param origin Loopback WS or WSS origin.
 */
void TestWebSocketCrossedClose(const ClientOptions& options, std::string_view origin) {
    Client          monitor(options);
    WebSocketClient socket(
        {.headers_       = {{"X-Test", "websocket"}},
         .ping_timeout_  = 5s,
         .close_timeout_ = 5s,
         .ca_file_       = options.ca_file_});
    auto closed     = std::make_shared<std::promise<WebSocketMessage>>();
    auto closeEvent = closed->get_future();
    auto connected  = socket.ConnectAsync(
        std::string(origin) + "/ws-crossed-close",
        {.on_close_ = [closed](const WebSocketMessage& message) { closed->set_value(message); }});
    Take(connected, "crossed-close WebSocket did not connect");

    auto first = socket.PingAsync("first");
    Expect(
        monitor.Get("/cross-close-ready").status_ == 200, "server did not receive the first ping");
    auto queued = socket.PingAsync("queued");
    auto local  = socket.CloseAsync(1000, "local close");
    Expect(monitor.Get("/cross-close-release").status_ == 200, "server did not send its close");

    Take(local, "the locally queued close did not complete the peer handshake");
    ExpectError([&] { Take(first, "active ping did not finish on close"); }, ErrorKind::TRANSPORT);
    ExpectError([&] { Take(queued, "queued ping did not finish on close"); }, ErrorKind::TRANSPORT);
    const auto peer = Take(closeEvent, "crossed-close callback was not delivered");
    Expect(peer.close_code_ == 1000 && peer.data_ == "peer close", "peer close details were lost");
    Expect(!socket.IsOpen(), "crossed-close WebSocket remained open");
    Expect(
        monitor.Get("/cross-close-echoed").status_ == 200,
        "the client did not echo the peer's close frame");
}

/**
 * @brief Verify that timing out while acknowledging a peer close still drops the transport.
 * @param options Settings for the loopback HTTP fixture and TLS trust.
 * @param origin Loopback WS or WSS origin.
 */
void TestWebSocketPingCloseBackpressure(const ClientOptions& options, std::string_view origin) {
    Client          monitor(options);
    WebSocketClient socket(
        {.headers_      = {{"X-Test", "websocket"}},
         .send_timeout_ = 5s,
         .ping_timeout_ = 1s,
         .ca_file_      = options.ca_file_});
    socket.Connect(std::string(origin) + "/ws-ping-close-under-backpressure");
    auto ping = std::async(std::launch::async, [&] { socket.Ping("closing"); });
    Expect(
        monitor.Get("/ping-close-ready", {.timeout_ = 1s}).status_ == 200,
        "the peer did not receive the ping before the stalled write");

    const std::string body(8 * 1024 * 1024, 'x');
    auto              writing = std::async(std::launch::async, [&] { socket.SendBinary(body); });
    ExpectError([&] { Take(ping, "ping did not finish after peer close"); }, ErrorKind::TIMEOUT);
    Expect(!socket.IsOpen(), "ping left the socket open after the peer close reply timed out");
    ExpectError(
        [&] { Take(writing, "peer close did not wake the blocked send"); }, ErrorKind::TRANSPORT);
}

/**
 * @brief Verify regular frame fragments keep an asynchronous receive session active.
 * @param endpoint Loopback WS or WSS origin.
 * @param caFile Optional trust bundle for the loopback WSS certificate.
 * @throws std::runtime_error If fragment assembly or receive activity tracking fails.
 */
void TestWebSocketFragmentActivity(
    std::string_view             endpoint,
    const std::filesystem::path& caFile = {}) {
    std::promise<std::string> message;
    auto                      result = message.get_future();
    std::atomic<unsigned int> errors = 0;
    WebSocketClient           socket(
        {.headers_ = {{"X-Test", "websocket"}}, .receive_timeout_ = 150ms, .ca_file_ = caFile});
    auto connected = socket.ConnectAsync(
        std::string(endpoint) + "/ws",
        {.on_message_ = [&](const WebSocketMessage& value) { message.set_value(value.data_); },
         .on_error_   = [&](const Error&) { errors.fetch_add(1); }});
    Take(connected, "fragment activity test could not connect");
    auto submitted = socket.SendTextAsync("steady-fragments");
    Take(submitted, "fragment activity test could not send");
    Expect(
        Take(result, "fragmented message did not arrive") == std::string(10, 'x'),
        "the received fragments did not form one complete message");
    auto closed = socket.CloseAsync();
    Take(closed, "fragment activity test could not close");
    Expect(errors.load() == 0, "received fragments triggered a false idle timeout");
}

/**
 * @brief Verify send queue admission and operation deadlines during duplex traffic.
 * @param base Loopback HTTP origin used to derive the WS origin.
 */
void TestWebSocketBackpressure(std::string_view base) {
    const std::string         endpoint = "ws" + std::string(base.substr(4));
    std::promise<std::string> notification;
    auto                      arrived = notification.get_future();
    WebSocketClient           duplex(
        {.headers_ = {{"X-Test", "websocket"}}, .send_timeout_ = 1s, .ping_timeout_ = 200ms});
    duplex
        .ConnectAsync(
            endpoint + "/ws-duplex-backpressure",
            {
                .on_message_ =
                    [&](const WebSocketMessage& message) { notification.set_value(message.data_); },
            })
        .get();
    auto writing = duplex.SendBinaryAsync(std::string(8 * 1024 * 1024, 'x'));
    auto queued  = duplex.PingAsync("queued behind write");
    Expect(
        arrived.wait_for(700ms) == std::future_status::ready &&
            arrived.get() == "notification during blocked send",
        "a blocked send starved inbound WebSocket events");
    Expect(
        writing.wait_for(0ms) == std::future_status::timeout,
        "the test server did not put backpressure on the write");
    Expect(queued.wait_for(350ms) == std::future_status::ready, "queued ping deadline was missed");
    ExpectError([&] { queued.get(); }, ErrorKind::TIMEOUT);
    ExpectError([&] { writing.get(); }, ErrorKind::TIMEOUT);

    WebSocketClient bounded(
        {.headers_                = {{"X-Test", "websocket"}},
         .send_timeout_           = 90ms,
         .max_pending_operations_ = 2,
         .max_pending_bytes_      = 4});
    auto connecting = bounded.ConnectAsync(endpoint + "/ws-handshake-timeout");
    auto bytes      = bounded.SendTextAsync("four");
    auto overBytes  = bounded.SendTextAsync("x");
    ExpectError([&] { overBytes.get(); }, ErrorKind::BACKPRESSURE);
    auto empty     = bounded.SendTextAsync("");
    auto overCount = bounded.SendTextAsync("");
    ExpectError([&] { overCount.get(); }, ErrorKind::BACKPRESSURE);
    const auto queueDeadline = std::chrono::steady_clock::now() + 400ms;
    Expect(
        bytes.wait_until(queueDeadline) == std::future_status::ready,
        "handshake delayed the queued payload deadline");
    Expect(
        empty.wait_until(queueDeadline) == std::future_status::ready,
        "handshake delayed the queued empty frame deadline");
    Expect(
        connecting.wait_for(0ms) == std::future_status::timeout,
        "handshake completed before both queued operations expired");
    ExpectError([&] { bytes.get(); }, ErrorKind::TIMEOUT);
    ExpectError([&] { empty.get(); }, ErrorKind::TIMEOUT);
    bounded.Disconnect();
    ExpectError([&] { connecting.get(); }, ErrorKind::TRANSPORT);

    std::promise<void> pingMessage;
    auto               beforePong = pingMessage.get_future();
    WebSocketClient    pinging({.headers_ = {{"X-Test", "websocket"}}, .ping_timeout_ = 2s});
    pinging
        .ConnectAsync(
            endpoint + "/ws-ping-late",
            {
                .on_message_ =
                    [&](const WebSocketMessage& message) {
                        if (message.data_ == "during ping") {
                            pingMessage.set_value();
                        }
                    },
            })
        .get();
    auto ping = pinging.PingAsync("delayed pong");
    Expect(
        beforePong.wait_for(1s) == std::future_status::ready &&
            ping.wait_for(0ms) == std::future_status::timeout,
        "waiting for pong delayed delivery of an independent message");
    auto text = pinging.SendTextAsync("send while waiting for pong");
    Expect(
        text.wait_for(250ms) == std::future_status::ready &&
            ping.wait_for(0ms) == std::future_status::timeout,
        "waiting for pong delayed another send");
    text.get();
    ping.get();
    pinging.CloseAsync().get();
}

void TestWebSocketFutureReceive(std::string_view endpoint) {
    WebSocketClient socket({.headers_ = {{"X-Test", "websocket"}},
                            .max_pending_operations_ = 2,
                            .buffer_received_messages_ = true});
    socket.ConnectAsync(std::string(endpoint) + "/ws").get();
    auto shortRead = socket.ReceiveAsync(40ms);
    auto first = socket.ReceiveAsync(2s);
    auto overflow = socket.ReceiveAsync(2s);
    ExpectError([&] { static_cast<void>(Take(overflow, "receive backlog did not fail")); },
                ErrorKind::BACKPRESSURE);
    ExpectError([&] { static_cast<void>(Take(shortRead, "receive deadline was missed")); },
                ErrorKind::TIMEOUT);
    auto second = socket.ReceiveAsync(2s);
    socket.SendTextAsync("fragment").get();
    socket.SendBinaryAsync("second").get();
    Expect(Take(first, "first receive stalled").data_ == "fragmented" &&
               Take(second, "second receive stalled").data_ == "second",
           "future receives did not preserve message order");

    socket.SendTextAsync("buffered").get();
    socket.PingAsync("flush").get();
    Expect(socket.Receive(2s).data_ == "buffered", "synchronous receive missed a buffered message");
    auto fromPing = socket.ReceiveAsync();
    Expect(Take(fromPing, "buffered receive stalled").data_ == "during ping",
           "future receive missed a buffered message");
    auto pending = socket.ReceiveAsync(2s);
    socket.Disconnect();
    ExpectError([&] { static_cast<void>(Take(pending, "disconnect left a pending receive")); },
                ErrorKind::TRANSPORT);
}

/**
 * @brief Verify DNS over HTTPS record decoding, response codes and asynchronous failures.
 * @param origin Loopback HTTPS origin.
 * @param caFile Trusted CA bundle generated for the fixture.
 */
void TestDns(const std::string& origin, const std::filesystem::path& caFile) {
    const ClientOptions                        options{.ca_file_ = caFile};
    const DnsClient                            dns(origin + "/dns-query", options);
    const std::pair<DnsType, std::string_view> records[] = {
        {    DnsType::A,            "192.0.2.7"},
        { DnsType::AAAA, "2001:db8:0:0:0:0:0:7"},
        {   DnsType::NS,           "alias.test"},
        {DnsType::CNAME,           "alias.test"},
        {  DnsType::PTR,           "alias.test"},
        {   DnsType::MX,        "10 alias.test"},
        {  DnsType::TXT,               "foobar"},
        {  DnsType::SRV,   "1 5 443 alias.test"},
    };
    for (const auto& [type, data] : records) {
        const auto result = dns.Resolve("example.test.", type);
        Expect(result.response_code_ == 0 && result.answers_.size() == 1, "DNS answer was lost");
        const auto& answer = result.answers_.front();
        Expect(
            answer.type_ == type && answer.name_ == "example.test" && answer.data_ == data &&
                answer.ttl_ == 90,
            "DNS record or cache-adjusted TTL was decoded incorrectly");
    }

    auto pending = DnsClient(origin + "/dns-query", options).ResolveAsync("Example.Test");
    Expect(
        Take(pending, "DNS background lookup stalled").answers_.front().data_ == "192.0.2.7",
        "DNS background lookup failed after its client was destroyed");
    const DnsClient missing(origin + "/dns-missing", options);
    const auto      nxdomain = missing.Resolve("example.test");
    Expect(nxdomain.response_code_ == 3 && nxdomain.answers_.empty(), "DNS NXDOMAIN was lost");

    for (const auto suffix : {"/dns-invalid", "/dns-mismatched", "/dns-media", "/dns-truncated"}) {
        const DnsClient invalid(origin + suffix, options);
        ExpectError(
            [&] { static_cast<void>(invalid.Resolve("example.test")); }, ErrorKind::TRANSPORT);
    }
    const DnsClient stalled(origin + "/dns-stalled", options);
    auto            timeout = stalled.ResolveAsync("example.test", DnsType::A, {.timeout_ = 100ms});
    ExpectError(
        [&] { static_cast<void>(Take(timeout, "DNS deadline stalled")); }, ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             cancelled = stalled.ResolveAsync(
        "example.test", DnsType::A, {.timeout_ = 2s, .stop_token_ = stop.get_token()});
    Expect(
        cancelled.wait_for(40ms) == std::future_status::timeout,
        "delayed DNS request completed early");
    stop.request_stop();
    ExpectError(
        [&] { static_cast<void>(Take(cancelled, "DNS cancellation stalled")); },
        ErrorKind::CANCELLED);
    Expect(dns.Resolve("example.test").answers_.size() == 1, "DNS query failed after cancellation");
    Expect(TestSupport::CallbackResult<DnsResponse>([&](auto callback) {
               return dns.ResolveWithCallback("example.test", std::move(callback));
           }).answers_.size() == 1, "DoH callback lost its answer");
}

/**
 * @brief Check HTTPS and WSS trust, redirect policy, callback delivery and faults.
 * @param plainOrigin Origin of the plaintext loopback fixture.
 * @param port TLS fixture port.
 * @param caFile Trusted CA bundle generated for the fixture.
 */
void TestTls(
    std::string_view             plainOrigin,
    std::string_view             port,
    const std::filesystem::path& caFile) {
    const std::string tlsOrigin  = "https://localhost:" + std::string(port);
    const std::string https      = tlsOrigin + "/api/inspect";
    const std::string wrongHttps = "https://127.0.0.1:" + std::string(port) + "/api/inspect";
    Client            builtinTrust;
    ExpectError([&] { static_cast<void>(builtinTrust.Get(https)); }, ErrorKind::TRANSPORT);

    Client privateTrust({.ca_file_ = caFile});
    Expect(privateTrust.Get(https).status_ == 200, "trusted HTTPS request failed");
    TestDns(tlsOrigin, caFile);
    ExpectError([&] { static_cast<void>(privateTrust.Get(wrongHttps)); }, ErrorKind::TRANSPORT);
    Expect(
        privateTrust
                .Get(tlsOrigin + "/api/redirect-to", {.headers_ = {{"X-Redirect-Target", https}}})
                .status_ == 200,
        "HTTPS redirect within TLS failed");
    ExpectError(
        [&] {
            static_cast<void>(privateTrust.Get(
                tlsOrigin + "/api/redirect-to",
                {.headers_ = {{"X-Redirect-Target", std::string(plainOrigin) + "/api/inspect"}}}));
        },
        ErrorKind::TRANSPORT);

    const std::string wssOrigin = "wss://localhost:" + std::string(port);
    const std::string wss       = wssOrigin + "/ws";
    const std::string wrongWss  = "wss://127.0.0.1:" + std::string(port) + "/ws";
    WebSocketClient   builtinSocket({.headers_ = {{"X-Test", "websocket"}}});
    ExpectError([&] { builtinSocket.Connect(wss); }, ErrorKind::TRANSPORT);

    WebSocketClient privateSocket({.headers_ = {{"X-Test", "websocket"}}, .ca_file_ = caFile});
    ExpectError([&] { privateSocket.Connect(wrongWss); }, ErrorKind::TRANSPORT);
    privateSocket.Connect(wss);
    privateSocket.SendText("secure");
    Expect(privateSocket.Receive().data_ == "secure", "trusted WSS message did not echo");
    privateSocket.Close();

    std::promise<std::string> secureMessage;
    auto                      result = secureMessage.get_future();
    const auto asyncSocket = [&] {
        const auto original = std::filesystem::current_path();
        const XOS::Common::ScopeExit restore([&]() noexcept {
            std::error_code error;
            std::filesystem::current_path(original, error);
        });
        std::filesystem::current_path(caFile.parent_path());
        return std::make_unique<WebSocketClient>(WebSocketOptions{
            .headers_ = {{"X-Test", "websocket"}}, .ca_file_ = caFile.filename()});
    }();
    auto connected = asyncSocket->ConnectAsync(
        wss,
        {
            .on_message_ =
                [&](const WebSocketMessage& message) { secureMessage.set_value(message.data_); },
        });
    connected.get();
    asyncSocket->SendBinaryAsync("secure async").get();
    Expect(
        result.wait_for(1s) == std::future_status::ready && result.get() == "secure async",
        "event-driven WSS message did not echo");
    asyncSocket->CloseAsync().get();
    const ClientOptions tlsOptions{.base_url_ = tlsOrigin + "/api", .ca_file_ = caFile};
    TestHttpDownloads(tlsOptions);
    TestWebSocketCancelSyncUpgrade(tlsOptions, wssOrigin);
    TestHttpFaults(tlsOptions);
    TestRedirectMethods(tlsOptions);
    TestRedirectBodies(tlsOptions);
    TestHttpCancellation(tlsOptions);
    TestHttpLimits(tlsOptions);
    TestHttpReceiveBudget(tlsOptions);
    TestWebSocketCrossedClose(tlsOptions, wssOrigin);
    TestWebSocketPingCloseBackpressure(tlsOptions, wssOrigin);
    TestHttpCallbackOwner(tlsOptions);
    TestHttpCallbackPressure(tlsOptions, wssOrigin);
    TestWebSocketCallbackPressure(tlsOptions, wssOrigin);
    TestWebSocketReceiveBudget(wssOrigin, caFile);
    TestWebSocketMessageTimeout(wssOrigin, caFile);
    TestWebSocketInvalidFrames(wssOrigin, caFile);
    TestWebSocketConcurrentSends(wssOrigin, caFile);
    TestWebSocketConcurrentDisconnect(wssOrigin, caFile);
    TestWebSocketSplitPing(wssOrigin, caFile);
    TestWebSocketFault(wssOrigin, "/ws-fault-reset", caFile);
    TestWebSocketWriteFault(wssOrigin, caFile);
    TestWebSocketFragmentActivity(wssOrigin, caFile);
    std::cout << "Net HTTPS and WSS certificate tests passed\n";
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
    if (argc != 3 && argc != 5) {
        return 2;
    }
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--shutdown") {
            Net::TestHttpShutdown(argv[2]);
            return 0;
        }
        Net::TestUrl();
        const Net::ClientOptions options{
            .base_url_ = std::string(argv[1]) + "/api", .headers_ = {{"X-Default", "client"}}};
        Net::TestRequests(options);
        Net::TestHttpDownloads(options, true);
        Net::TestRedirectMethods(options);
        Net::TestRedirectBodies(options);
        Net::TestRedirectPolicy(options, argv[1]);
        Net::TestHttpLimits(options);
        Net::TestHttpRequestBudget(options);
        Net::TestHttpAdmission(options);
        Net::TestHttpReceiveBudget(options);
        auto persistent         = options;
        persistent.cookie_file_ = argv[2];
        Net::TestCookies(persistent);
        Net::TestCookieWriteRetry(persistent);
        Net::TestCookieFileOwnership(persistent);
        Net::TestWebSocket(argv[1]);
        Net::TestWebSocketEvents(argv[1]);
        Net::TestWebSocketBackpressure(argv[1]);
        Net::TestHttpFaults(options);
        Net::TestHttpCancellation(options);
        Net::TestHttpCallbacks(options);
        const auto ws = "ws" + std::string(std::string_view(argv[1]).substr(4));
        Net::TestWebSocketConcurrentSends(ws);
        Net::TestWebSocketConcurrentDisconnect(ws);
        Net::TestWebSocketOperationCallbacks(ws);
        Net::TestWebSocketHandshakeFailure(ws);
        Net::TestWebSocketFutureReceive(ws);
        Net::TestWebSocketCancelSyncUpgrade(options, ws);
        Net::TestWebSocketCrossedClose(options, ws);
        Net::TestWebSocketPingCloseBackpressure(options, ws);
        Net::TestHttpCallbackOwner(options);
        Net::TestHttpCallbackPressure(options, ws);
        Net::TestWebSocketCallbackPressure(options, ws);
        Net::TestWebSocketCallbackOwnership(options, ws);
        Net::TestWebSocketReceiveBudget(ws);
        Net::TestWebSocketMessageTimeout(ws);
        Net::TestWebSocketInvalidFrames(ws);
        Net::TestWebSocketSplitPing(ws);
        Net::TestWebSocketSendBudget(ws);
        Net::TestWebSocketFault(ws, "/ws-fault-reset");
        Net::TestWebSocketFault(ws, "/ws-fault-eof");
        Net::TestWebSocketWriteFault(ws);
        Net::TestWebSocketFragmentActivity(ws);
        std::cout << "Net HTTP, cookies, URL and WebSocket tests passed\n";
        if (argc == 5) {
            Net::TestTls(argv[1], argv[3], argv[4]);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
