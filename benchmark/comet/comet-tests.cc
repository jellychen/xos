/**
 * @file comet-tests.cc
 * @brief Exercises public TCP and KCP endpoints over real loopback sockets.
 */

#include "comet/protocol/wire.h"
#include "comet/protocol/parser.h"
#include "comet/comet.h"
#include "comet/backend/uv/uv-error.h"
#include "broadcast-copy-probe.h"
#include "relay.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using namespace XOS::Comet;

/**
 * @brief Stored event fields that must outlive the endpoint callback.
 */
struct ObservedEvent {
    /**
     * @brief Metadata and a copy of received payload and session bytes.
     */
    Event       meta_;
    std::string payload_;
    std::string session_;
};

/**
 * @brief Store cross-thread events and wait for deterministic predicates.
 */
class Events final {
public:

    /**
     * @brief Build the receiving callback.
     * @return Observer borrowing this recorder.
     */
    EventHandler Handler() {
        return [this](const Event& event) {
            const std::lock_guard lock(mutex_);
            auto                  metadata = event;
            metadata.data_                 = {};
            metadata.session_id_           = {};
            metadata.peer_host_            = {};
            events_.push_back({metadata, std::string(event.data_), std::string(event.session_id_)});
            changed_.notify_all();
        };
    }

    /**
     * @brief Wait for the requested event occurrence.
     * @param kind Expected event.
     * @param count One-based occurrence.
     * @param line Calling line for failure reporting.
     * @return Copy of the observed event.
     */
    ObservedEvent Wait(Event::Kind kind, std::size_t count = 1, unsigned line = __builtin_LINE()) {
        std::unique_lock     lock(mutex_);
        const ObservedEvent* observed = nullptr;
        const bool           found    = changed_.wait_for(lock, 5s, [&] {
            std::size_t matches = 0;
            for (const auto& event : events_) {
                if (event.meta_.kind_ == kind && ++matches == count) {
                    observed = &event;
                    return true;
                }
            }
            return false;
        });
        if (!found) {
            std::fprintf(
                stderr, "event %d occurrence %zu missing at line %u; saw:", int(kind), count, line);
            for (const auto& event : events_) {
                std::fprintf(
                    stderr,
                    " %d(%s)",
                    int(event.meta_.kind_),
                    event.meta_.error_.message().c_str());
            }
            std::fputc('\n', stderr);
            std::abort();
        }
        return *observed;
    }

    /**
     * @brief Wait for all listeners or return the first recorded startup failure.
     * @param count Required number of listening callbacks.
     * @return First listener failure, timeout, or success.
     */
    std::error_code WaitListeners(std::size_t count) {
        std::unique_lock lock(mutex_);
        std::error_code  error;
        const bool       found = changed_.wait_for(lock, 5s, [&] {
            std::size_t listening = 0;
            for (const auto& event : events_) {
                if (event.meta_.kind_ == Event::Kind::FAILURE) {
                    error = event.meta_.error_;
                    return true;
                }
                if (event.meta_.kind_ == Event::Kind::LISTENING) {
                    ++listening;
                }
            }
            return listening >= count;
        });
        return found ? error : std::make_error_code(std::errc::timed_out);
    }

    /**
     * @brief Discard history after the associated server has joined.
     */
    void Clear() {
        const std::lock_guard lock(mutex_);
        events_.clear();
    }

private:

    /**
     * @brief Recorder synchronization and copied event history.
     */
    std::mutex                 mutex_;
    std::condition_variable    changed_;
    std::vector<ObservedEvent> events_;
};

/**
 * @brief Assert a test condition in release and debug modes.
 * @param condition Expected outcome.
 * @param line Calling line in this file.
 */
void Require(bool condition, unsigned line = __builtin_LINE()) {
    if (!condition) {
        std::fprintf(stderr, "check failed at %s:%u\n", __FILE__, line);
        std::abort();
    }
}

/**
 * @brief Configure a quick listener.
 * @param transport Selected transport.
 * @return Settings.
 */
ServerOptions Listener(TransportProtocol transport) {
    ServerOptions settings;
    settings.transport_     = transport;
    settings.ping_interval_ = 40ms;
    settings.pong_timeout_  = 600ms;
    settings.auth_timeout_  = 250ms;
    return settings;
}

/**
 * @brief Configure a quick client.
 * @param transport Selected transport.
 * @param port Listener.
 * @param sessionId Test identity.
 * @return Settings.
 */
ClientOptions Dialer(TransportProtocol transport, std::uint16_t port, std::string_view sessionId) {
    ClientOptions settings;
    settings.transport_          = transport;
    settings.endpoint_.port_     = port;
    settings.session_id_         = sessionId;
    settings.verification_       = "test-key";
    settings.heartbeat_timeout_  = 1500ms;
    settings.reconnect_attempts_ = 0;
    return settings;
}

/**
 * @brief Verify authentication, directed and broadcast pushes, native events and concurrency.
 * @param transport Selected transport.
 */
void PushAndHeartbeat(TransportProtocol transport) {
    Events serverEvents, firstEvents, secondEvents;
    Server server(Listener(transport), serverEvents.Handler());
    Require(!server.SetPassphrase("test-key"));
    Require(server.GetState() == State::IDLE);
    Require(!server.Start());
    const auto port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    Require(server.GetState() == State::LISTENING);
    Require(port != 0);
    Client first(Dialer(transport, port, "alpha"), firstEvents.Handler());
    Client second(Dialer(transport, port, "beta"), secondEvents.Handler());
    Require(!first.Start() && !second.Start());
    Require(firstEvents.Wait(Event::Kind::AUTHENTICATED).meta_.local_port_ != 0);
    Require(first.GetState() == State::ONLINE);
    secondEvents.Wait(Event::Kind::AUTHENTICATED);
    serverEvents.Wait(Event::Kind::AUTHENTICATED, 2);
    Require(server.GetOnlineCount() == 2);

    const std::string payload(420000, 'x');
    Require(!server.PushText("alpha", payload, Compression::LZ4));
    Require(firstEvents.Wait(Event::Kind::TEXT).payload_ == payload);
    std::string uncompressed(220000, '\0');
    for (std::size_t index = 0; index < uncompressed.size(); ++index) {
        uncompressed[index] = static_cast<char>((index * 13u) % 251u);
    }
    Require(!server.PushBinary("alpha", std::as_bytes(std::span(uncompressed))));
    Require(firstEvents.Wait(Event::Kind::BINARY).payload_ == uncompressed);

    const std::array<std::byte, 4> binary{
        std::byte{0}, std::byte{255}, std::byte{42}, std::byte{0}};
    Require(!server.BroadcastBinary(binary));
    Require(firstEvents.Wait(Event::Kind::BINARY, 2).payload_ == std::string("\0\xff*\0", 4));
    Require(secondEvents.Wait(Event::Kind::BINARY).payload_ == std::string("\0\xff*\0", 4));

    std::array<std::thread, 4> producers;
    for (auto& producer : producers) {
        producer = std::thread([&] {
            for (int index = 0; index < 25; ++index) {
                Require(server.GetOnlineCount() == 2);
                Require(!server.BroadcastText("parallel"));
            }
        });
    }
    for (auto& producer : producers) {
        producer.join();
    }
    Require(firstEvents.Wait(Event::Kind::TEXT, 101).payload_ == "parallel");
    Require(secondEvents.Wait(Event::Kind::TEXT, 100).payload_ == "parallel");
    Require(!first.SendHello());
    Require(!firstEvents.Wait(Event::Kind::HELLO).meta_.error_);
    firstEvents.Wait(Event::Kind::PING);
    serverEvents.Wait(Event::Kind::PONG);
    Require(!server.PushText("missing", "data", Compression::NONE, [](const PushResult& result) {
        Require(result.queued_ == 0 && result.error_ == std::errc::not_connected);
    }));
    first.Stop();
    second.Stop();
    firstEvents.Wait(Event::Kind::STOPPED);
    secondEvents.Wait(Event::Kind::STOPPED);
    server.Stop();
    serverEvents.Wait(Event::Kind::STOPPED);
    Require(server.GetOnlineCount() == 0 && server.GetState() == State::STOPPED);
}

/**
 * @brief Check expiration, token capacity and explicit rejection.
 * @param transport Protocol.
 */
void RejectExpired(TransportProtocol transport) {
    Events events, clientEvents;
    auto   options           = Listener(transport);
    options.max_passphrases_ = 1;
    Server server(options, events.Handler());
    Require(!server.SetPassphrase("test-key", 70ms));
    Require(server.SetPassphrase("another") == std::errc::no_buffer_space);
    std::this_thread::sleep_for(100ms);
    Require(!server.SetPassphrase("another"));
    Require(!server.Start());
    const auto port = events.Wait(Event::Kind::LISTENING).meta_.local_port_;
    Client     client(Dialer(transport, port, "expired"), clientEvents.Handler());
    Require(!client.Start());
    const auto auth = clientEvents.Wait(Event::Kind::AUTH_FAILED);
    Require(auth.meta_.error_ == MakeError(Error::AUTH_REJECTED));
    events.Wait(Event::Kind::AUTH_FAILED);
    clientEvents.Wait(Event::Kind::RETRIES_EXHAUSTED);
    Require(server.GetOnlineCount() == 0);
}

/**
 * @brief Force the client heartbeat deadline and verify close-before-retry.
 * @param transport Protocol.
 */
void Reconnect(TransportProtocol transport) {
    Events serverEvents, clientEvents;
    auto   serverOptions         = Listener(transport);
    serverOptions.ping_interval_ = 5s;
    Server server(serverOptions, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key"));
    Require(!server.Start());
    const auto port             = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options          = Dialer(transport, port, "retry");
    options.heartbeat_timeout_  = 120ms;
    options.reconnect_attempts_ = 2;
    options.reconnect_delay_    = 20ms;
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    const auto first  = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_;
    const auto closed = clientEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(closed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
    Require(closed.connection_id_ == first.connection_id_);
    Require(clientEvents.Wait(Event::Kind::RETRY_SCHEDULED).meta_.retry_ == 1);
    Require(
        clientEvents.Wait(Event::Kind::AUTHENTICATED, 2).meta_.connection_id_ !=
        first.connection_id_);
}

/**
 * @brief Ensure a smaller peer rejects wire and expanded payloads.
 * @param transport Protocol.
 * @param compression Which size limit is enforced.
 */
void PacketLimit(TransportProtocol transport, Compression compression) {
    Events serverEvents, clientEvents;
    Server server(Listener(transport), serverEvents.Handler());
    Require(!server.SetPassphrase("test-key"));
    Require(!server.Start());
    const auto port           = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options        = Dialer(transport, port, "packet-limit");
    options.max_packet_bytes_ = 128;
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::AUTHENTICATED);
    Require(!server.PushText("packet-limit", std::string(4096, 'a'), compression));
    Require(clientEvents.Wait(Event::Kind::DISCONNECTED).meta_.error_ == std::errc::message_size);
    Require(
        server.PushText("packet-limit", std::string(1024 * 1024 + 1, 'a')) ==
        std::errc::message_size);
}

/**
 * @brief Verify verified candidates cannot receive push until selected.
 * @param transport Protocol.
 */
void Candidates(TransportProtocol transport) {
    Events nearEvents, farEvents, clientEvents;
    Server nearServer(Listener(transport), nearEvents.Handler());
    Server farServer(Listener(transport), farEvents.Handler());
    Require(!nearServer.SetPassphrase("test-key") && !farServer.SetPassphrase("test-key"));
    Require(!nearServer.Start() && !farServer.Start());
    const auto nearPort = nearEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    const auto farPort  = farEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options  = Dialer(transport, nearPort, "candidate");
    options.candidates_ = {
        {"127.0.0.1", nearPort},
        {"127.0.0.1",  farPort}
    };
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    const auto first  = clientEvents.Wait(Event::Kind::HELLO).meta_;
    const auto second = clientEvents.Wait(Event::Kind::HELLO, 2).meta_;
    const auto winner = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_;
    Require(first.candidate_ && second.candidate_);
    if (first.round_trip_ != second.round_trip_) {
        Require(
            winner.peer_port_ ==
            (first.round_trip_ < second.round_trip_ ? first : second).peer_port_);
    }
    Require(nearServer.GetOnlineCount() + farServer.GetOnlineCount() == 1);
}

/**
 * @brief Lose the fastest candidate after measurement and activate the remaining connection.
 * @param transport Protocol.
 */
void CandidateActivationFallback(TransportProtocol transport) {
    Events firstEvents, secondEvents, clientEvents;
    auto   listener            = Listener(transport);
    listener.shutdown_timeout_ = 0ms;
    Server first(listener, firstEvents.Handler());
    Server second(listener, secondEvents.Handler());
    Require(!first.SetPassphrase("test-key") && !second.SetPassphrase("test-key"));
    Require(!first.Start() && !second.Start());
    const auto firstPort  = firstEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    const auto secondPort = secondEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options    = Dialer(transport, firstPort, "candidate-fallback");
    options.auth_timeout_ = 750ms;
    options.candidates_   = {
        {"127.0.0.1",  firstPort},
        {"127.0.0.1", secondPort}
    };

    std::array<std::chrono::microseconds, 2> samples{};
    std::size_t                              measured = 0;
    std::uint16_t                            backup   = 0;
    Client client(options, [&, observe = clientEvents.Handler()](const Event& event) {
        if (event.kind_ == Event::Kind::HELLO && event.candidate_) {
            samples[event.peer_port_ == firstPort ? 0 : 1] = event.round_trip_;
            if (++measured == samples.size()) {
                if (samples[0] <= samples[1]) {
                    backup = secondPort;
                    first.Stop();
                    firstEvents.Wait(Event::Kind::STOPPED);
                } else {
                    backup = firstPort;
                    second.Stop();
                    secondEvents.Wait(Event::Kind::STOPPED);
                }
            }
        }
        if (event.kind_ == Event::Kind::AUTHENTICATED) {
            Require(measured == 2 && event.peer_port_ == backup);
        }
        observe(event);
    });
    Require(!client.Start());
    const auto live  = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_;
    auto&      owner = live.peer_port_ == firstPort ? first : second;
    Require(!owner.PushText(options.session_id_, "backup online"));
    Require(clientEvents.Wait(Event::Kind::TEXT).payload_ == "backup online");
    Require(first.GetOnlineCount() + second.GetOnlineCount() == 1);
}

/**
 * @brief Close an expired standby while a different candidate is still authenticating.
 * @param transport Protocol.
 */
void CandidateExpiry(TransportProtocol transport) {
    Events expiringEvents, clientEvents, backupEvents;
    auto   expiringOptions             = Listener(transport);
    expiringOptions.candidate_timeout_ = 250ms;
    Server expiring(expiringOptions, expiringEvents.Handler());
    auto   backupOptions        = Listener(transport);
    backupOptions.auth_timeout_ = 2s;
    Server backup(backupOptions, backupEvents.Handler(), [&](std::string_view, std::string_view) {
        const auto closed = clientEvents.Wait(Event::Kind::DISCONNECTED).meta_;
        Require(closed.candidate_ && closed.error_ == MakeError(Error::PEER_CLOSED));
        return true;
    });
    Require(!expiring.SetPassphrase("test-key") && !backup.SetPassphrase("test-key"));
    Require(!expiring.Start() && !backup.Start());
    const auto expiringPort = expiringEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    const auto backupPort   = backupEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options      = Dialer(transport, expiringPort, "candidate-expiry");
    options.candidates_     = {
        {"127.0.0.1", expiringPort},
        {"127.0.0.1",   backupPort}
    };
    options.auth_timeout_ = 2s;
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    Require(clientEvents.Wait(Event::Kind::HELLO).meta_.peer_port_ == expiringPort);
    const auto expired = expiringEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(expired.candidate_ && expired.error_ == MakeError(Error::AUTH_TIMEOUT));
    Require(clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_.peer_port_ == backupPort);
    Require(expiring.GetOnlineCount() == 0 && backup.GetOnlineCount() == 1);
}

/**
 * @brief Verify server auth timeout before any client frame or pong timeout after authentication.
 * @param transport Transport used.
 * @param withholdAuth Whether to block the first authentication send.
 */
void ServerDeadline(TransportProtocol transport, bool withholdAuth) {
    Events serverEvents, clientEvents;
    auto   options         = Listener(transport);
    options.auth_timeout_  = 75ms;
    options.ping_interval_ = 30ms;
    options.pong_timeout_  = 75ms;
    Server server(options, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key"));
    Require(!server.Start());
    const auto port    = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    const auto blocked = withholdAuth ? Event::Kind::CONNECTED : Event::Kind::AUTHENTICATED;
    Client     client(
            Dialer(transport, port, "withhold"),
            [&, observe = clientEvents.Handler()](const Event& event) {
            observe(event);
            if (event.kind_ == blocked) {
                serverEvents.Wait(Event::Kind::DISCONNECTED);
            }
            });
    Require(!client.Start());
    const auto closed = serverEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(
        closed.error_ == MakeError(withholdAuth ? Error::AUTH_TIMEOUT : Error::HEARTBEAT_TIMEOUT));
    Require(server.GetOnlineCount() == 0);
}

/**
 * @brief Verify concurrent listener shards, route calculation and aggregate broadcast.
 * @param transport Selected transport.
 */
void Shards(TransportProtocol transport) {
    Events serverEvents, firstEvents, secondEvents;
    auto   options             = Listener(transport);
    options.endpoint_.shards_  = 2;
    options.max_push_requests_ = 2;
    std::unique_ptr<Server> running;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        options.endpoint_.port_ = static_cast<std::uint16_t>(20000 + uv_hrtime() % 10000);
        running                 = std::make_unique<Server>(options, serverEvents.Handler());
        Require(!running->SetPassphrase("test-key") && !running->Start());
        const auto error = serverEvents.WaitListeners(2);
        if (!error) {
            break;
        }
        Require(error == std::errc::address_in_use);
        running.reset();
        serverEvents.Clear();
    }
    Require(static_cast<bool>(running));
    auto&      server = *running;
    const auto port   = options.endpoint_.port_;
    Require(server.GetState() == State::LISTENING);
    auto firstOptions               = Dialer(transport, port, "a");
    auto secondOptions              = Dialer(transport, port, "b");
    firstOptions.endpoint_.shards_  = 2;
    secondOptions.endpoint_.shards_ = 2;
    firstOptions.endpoint_.host_    = "localhost";
    firstOptions.auth_timeout_      = 350ms;
    Client first(firstOptions, firstEvents.Handler());
    Client second(secondOptions, secondEvents.Handler());
    Require(!first.Start() && !second.Start());
    const auto firstPort  = firstEvents.Wait(Event::Kind::AUTHENTICATED).meta_.peer_port_;
    const auto secondPort = secondEvents.Wait(Event::Kind::AUTHENTICATED).meta_.peer_port_;
    Require(firstPort == port + GetSessionShard("a", 2));
    Require(secondPort == port + GetSessionShard("b", 2) && firstPort != secondPort);
    Require(server.GetOnlineCount() == 2);

    std::promise<PushResult> completed;
    auto                     result = completed.get_future();
    Require(!server.BroadcastText("shards", Compression::NONE, [&](const PushResult& status) {
        completed.set_value(status);
    }));
    Require(result.wait_for(5s) == std::future_status::ready);
    const auto status = result.get();
    Require(status.targeted_ == 2 && status.queued_ == 2 && !status.error_);
    Require(firstEvents.Wait(Event::Kind::TEXT).payload_ == "shards");
    Require(secondEvents.Wait(Event::Kind::TEXT).payload_ == "shards");
    Require(!server.PushText("b", "target"));
    Require(secondEvents.Wait(Event::Kind::TEXT, 2).payload_ == "target");

    // A caller pauses while copying its completion after reserving the only queue slot per shard.
    std::promise<void>    entered;
    auto                  copying = entered.get_future();
    std::promise<void>    resume;
    auto                  released = resume.get_future().share();
    std::atomic<unsigned> copies{0};
    std::atomic<unsigned> calls{0};
    const PushHandler     blocked(Test::BroadcastCopyProbe(entered, released, copies, calls));
    std::error_code       interrupted;
    std::thread           producer(
        [&] { interrupted = server.BroadcastText("reserved", Compression::LZ4, blocked); });
    Require(copying.wait_for(5s) == std::future_status::ready);
    const auto full = server.BroadcastText("cannot reserve", Compression::LZ4, blocked);
    server.Stop();
    resume.set_value();
    producer.join();
    Require(full == std::errc::no_buffer_space && interrupted == std::errc::operation_canceled);
    Require(copies.load() == 1 && calls.load() == 0);
    Require(
        firstEvents.Wait(Event::Kind::DISCONNECTED).meta_.error_ == MakeError(Error::PEER_CLOSED));
    Require(
        secondEvents.Wait(Event::Kind::DISCONNECTED).meta_.error_ == MakeError(Error::PEER_CLOSED));
    serverEvents.Wait(Event::Kind::STOPPED);
    Require(server.GetState() == State::STOPPED && server.GetOnlineCount() == 0);
}

/**
 * @brief Retain a failing listener's error while the successful listener drains.
 * @param transport Selected transport.
 */
void ShardBindFailure(TransportProtocol transport) {
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        Events blockerEvents, shardEvents, reboundEvents;
        auto   options = Listener(transport);
        // A port next to an ephemeral client socket can already belong to another connection.
        const auto base         = static_cast<std::uint16_t>(20000 + uv_hrtime() % 10000);
        options.endpoint_.port_ = base + 1;
        Server blocker(options, blockerEvents.Handler());
        Require(!blocker.Start());
        const auto startup = blockerEvents.WaitListeners(1);
        if (startup == std::errc::address_in_use) {
            continue;
        }
        Require(!startup);

        options.endpoint_.port_   = base;
        options.endpoint_.shards_ = 2;
        Server group(options, shardEvents.Handler());
        Require(!group.Start());
        const auto error   = shardEvents.Wait(Event::Kind::FAILURE).meta_;
        const auto stopped = shardEvents.Wait(Event::Kind::STOPPED).meta_;
        Require(error.error_ == std::errc::address_in_use);
        if (error.shard_ == 0) {
            continue;
        }
        Require(error.shard_ == 1);
        Require(stopped.error_ == error.error_ && group.GetState() == State::STOPPED);
        Require(group.GetOnlineCount() == 0);

        options.endpoint_.shards_ = 1;
        Server rebound(options, reboundEvents.Handler());
        Require(!rebound.Start());
        Require(!reboundEvents.WaitListeners(1));
        Require(reboundEvents.Wait(Event::Kind::LISTENING).meta_.local_port_ == base);
        return;
    }
    Require(false);
}

/**
 * @brief Verify the new session owner survives the retired client's retry policy.
 * @param transport Transport to exercise.
 */
void Replacement(TransportProtocol transport) {
    Events  serverEvents, oldEvents, newEvents;
    Server* owner = nullptr;
    Server  server(Listener(transport), [&, observe = serverEvents.Handler()](const Event& event) {
        if (event.kind_ == Event::Kind::DISCONNECTED &&
            event.error_ == MakeError(Error::SESSION_REPLACED)) {
            Require(owner->GetOnlineCount() == 1);
        }
        observe(event);
     });
    owner = &server;
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port             = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options          = Dialer(transport, port, "same");
    options.reconnect_attempts_ = 3;
    options.reconnect_delay_    = 5ms;
    Client oldClient(options, oldEvents.Handler());
    Client newClient(options, newEvents.Handler());
    Require(!oldClient.Start());
    oldEvents.Wait(Event::Kind::AUTHENTICATED);
    Require(!newClient.Start());
    newEvents.Wait(Event::Kind::AUTHENTICATED);
    const auto retired = oldEvents.Wait(Event::Kind::STOPPED).meta_;
    Require(retired.error_ == MakeError(Error::SESSION_REPLACED));
    serverEvents.Wait(Event::Kind::AUTHENTICATED, 2);
    Require(server.GetOnlineCount() == 1);
    Require(!server.PushText("same", "owner"));
    Require(newEvents.Wait(Event::Kind::TEXT).payload_ == "owner");
}

/**
 * @brief Exercise slow, fragmented TCP and lossy KCP, including temporary KCP loss of reachability.
 * @param protocol Selected network transport.
 */
void WeakNetwork(TransportProtocol protocol) {
    Events serverEvents, clientEvents;
    auto   listener         = Listener(protocol);
    listener.auth_timeout_  = 3s;
    listener.ping_interval_ = 100ms;
    listener.pong_timeout_  = 1500ms;
    Server server(listener, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto              port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    XOS::Comet::Test::Relay relay(protocol, port);
    Require(relay.Port() != 0);
    auto settings                = Dialer(protocol, relay.Port(), "weak");
    settings.heartbeat_timeout_  = 2300ms;
    settings.auth_timeout_       = 3s;
    settings.reconnect_attempts_ = 2;
    settings.reconnect_delay_    = 250ms;
    Client client(settings, clientEvents.Handler());
    Require(!client.Start());
    const auto  original = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_.connection_id_;
    std::string payload(27000, '\0');
    for (std::size_t index = 0; index < payload.size(); ++index) {
        payload[index] = static_cast<char>((index * 47) % 253);
    }
    Require(!server.PushBinary("weak", std::as_bytes(std::span(payload))));
    Require(clientEvents.Wait(Event::Kind::BINARY).payload_ == payload);
    Require(!client.SendHello());
    const auto echo = clientEvents.Wait(Event::Kind::HELLO).meta_;
    Require(!echo.error_ && echo.round_trip_ >= 10ms);
    serverEvents.Wait(Event::Kind::PONG);

    if (protocol == TransportProtocol::KCP) {
        auto generation = original;
        for (std::size_t cycle = 1; cycle <= 3; ++cycle) {
            relay.Block(true);
            const auto clientClosed = clientEvents.Wait(Event::Kind::DISCONNECTED, cycle).meta_;
            Require(
                clientClosed.connection_id_ == generation &&
                clientClosed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
            const auto serverClosed = serverEvents.Wait(Event::Kind::DISCONNECTED, cycle).meta_;
            Require(serverClosed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
            Require(server.GetOnlineCount() == 0);

            relay.Block(false);
            const auto fresh = clientEvents.Wait(Event::Kind::AUTHENTICATED, cycle + 1).meta_;
            Require(fresh.connection_id_ != generation && server.GetOnlineCount() == 1);
            generation             = fresh.connection_id_;
            const auto serverFresh = serverEvents.Wait(Event::Kind::AUTHENTICATED, cycle + 1).meta_;

            relay.RepeatFirstDatagram();
            Require(!client.SendHello());
            const auto sampled = serverEvents.Wait(Event::Kind::HELLO, cycle + 1).meta_;
            Require(sampled.connection_id_ == serverFresh.connection_id_);
            const auto echo = clientEvents.Wait(Event::Kind::HELLO, cycle + 1).meta_;
            Require(!echo.error_ && echo.connection_id_ == generation);
            const auto payload = "recovered " + std::to_string(cycle);
            Require(!server.PushText("weak", payload));
            Require(clientEvents.Wait(Event::Kind::TEXT, cycle).payload_ == payload);
        }
    }
}

/**
 * @brief Reconnect with zero delay when the previous KCP conversation has unacknowledged data.
 */
void ImmediateKcpReconnect() {
    constexpr auto protocol = TransportProtocol::KCP;
    Events         oldEvents, newEvents, clientEvents;
    auto           listener    = Listener(protocol);
    listener.ping_interval_    = 300ms;
    listener.shutdown_timeout_ = 200ms;
    Server old(listener, oldEvents.Handler());
    Require(!old.SetPassphrase("test-key") && !old.Start());
    listener.endpoint_.port_ = oldEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    XOS::Comet::Test::Relay relay(protocol, listener.endpoint_.port_, false);
    Require(relay.Port() != 0);
    Server replacement(listener, newEvents.Handler());
    Require(!replacement.SetPassphrase("test-key"));

    auto options                = Dialer(protocol, relay.Port(), "kcp-retry");
    options.reconnect_delay_    = 0ms;
    options.reconnect_attempts_ = 1;
    options.hello_timeout_      = 80ms;
    Client client(options, [&, observe = clientEvents.Handler()](const Event& event) {
        if (event.kind_ == Event::Kind::RETRY_SCHEDULED) {
            oldEvents.Wait(Event::Kind::STOPPED);
            Require(!replacement.Start());
            newEvents.Wait(Event::Kind::LISTENING);
            relay.BlockClient(false);
        }
        observe(event);
    });
    Require(!client.Start());
    const auto original = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_;
    oldEvents.Wait(Event::Kind::PONG);
    relay.BlockClient(true);
    Require(!client.SendHello());
    Require(clientEvents.Wait(Event::Kind::HELLO).meta_.error_ == std::errc::timed_out);
    old.Stop();
    Require(
        clientEvents.Wait(Event::Kind::DISCONNECTED).meta_.error_ == MakeError(Error::PEER_CLOSED));
    const auto fresh = clientEvents.Wait(Event::Kind::AUTHENTICATED, 2).meta_;
    Require(fresh.retry_ == 1 && fresh.connection_id_ != original.connection_id_);
    Require(!replacement.PushText(options.session_id_, "reconnected"));
    Require(clientEvents.Wait(Event::Kind::TEXT).payload_ == "reconnected");
    Require(client.GetState() == State::ONLINE);
}

/**
 * @brief Both heartbeats expire when KCP traffic is lost in only one direction.
 */
void KcpOneWayPartition() {
    constexpr auto protocol = TransportProtocol::KCP;
    Events         serverEvents, clientEvents;
    auto           options = Listener(protocol);
    options.ping_interval_ = 150ms;
    options.pong_timeout_  = 150ms;
    Server server(options, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto              port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    XOS::Comet::Test::Relay relay(protocol, port, false);
    Require(relay.Port() != 0);
    Client client(Dialer(protocol, relay.Port(), "one-way-heartbeat"), clientEvents.Handler());
    Require(!client.Start());
    const auto authenticated = clientEvents.Wait(Event::Kind::AUTHENTICATED).meta_;
    serverEvents.Wait(Event::Kind::PONG);
    relay.BlockClient(true);

    const auto serverClosed = serverEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(serverClosed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
    const auto clientClosed = clientEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(clientClosed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
    Require(clientClosed.connection_id_ == authenticated.connection_id_);
    clientEvents.Wait(Event::Kind::STOPPED);
    Require(client.GetState() == State::STOPPED && server.GetOnlineCount() == 0);
}

/**
 * @brief Ensure compressed writes do not pin their original-sized compression workspaces.
 */
void CompactCompression() {
    using namespace XOS::Comet::Detail;
    const std::string original(1024 * 1024, 'y');
    const auto        packed = Encode(Command::TEXT, original, Compression::LZ4);
    Require((*packed)[kNumberSize] == static_cast<char>(Command::TEXT_LZ4));
    Require(packed->capacity() < original.size() / 8);
    std::string unpacked;
    Require(!DecodeLz4(std::string_view(*packed).substr(kHeaderSize), original.size(), unpacked));
    Require(unpacked == original);
}

/**
 * @brief Resume parsing after the consumer ends a batch at a fragmented frame.
 */
void FragmentedFrames() {
    using namespace XOS::Comet::Detail;
    const auto body = Encode(Command::TEXT, "split");
    const auto end  = Encode(Command::CLOSE, {});
    Parser     parser;
    auto       readBody = [](Command command, std::string_view content) {
        Require(command == Command::TEXT && content == "split");
        return false;
    };
    const auto split = kHeaderSize + 1;
    Require(!parser.Feed(std::string_view(*body).substr(0, split), 16, readBody));
    Require(!parser.Feed(std::string_view(*body).substr(split), 16, readBody));
    std::size_t emptyFrames = 0;
    Require(!parser.Feed(*end, 16, [&](Command command, std::string_view content) {
        Require(command == Command::CLOSE && content.empty());
        ++emptyFrames;
        return true;
    }));
    Require(emptyFrames == 1);
}

/**
 * @brief Reject configurations and credentials that cannot fit any authentication frame.
 */
void CredentialPacketBudget() {
    using XOS::Comet::Detail::kNumberSize;
    auto options              = Listener(TransportProtocol::TCP);
    options.max_packet_bytes_ = kNumberSize + 1;
    bool rejected             = false;
    try {
        Server invalid(options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);

    options.max_packet_bytes_ = kNumberSize + 2;
    Server server(options);
    Require(server.SetPassphrase("ab") == std::errc::invalid_argument);
    Require(!server.SetPassphrase("a"));
}

/**
 * @brief Ensure a TCP peer that stops reading cannot retain the only listener slot.
 */
void StalledTcpDrain() {
    using namespace XOS::Comet::Detail;
    constexpr std::size_t payloadSize = 8 * 1024 * 1024;

    Events serverEvents, clientEvents;
    auto   options                = Listener(TransportProtocol::TCP);
    options.ping_interval_        = 30s;
    options.pong_timeout_         = 30s;
    options.max_connections_      = 1;
    options.max_packet_bytes_     = payloadSize;
    options.max_peer_queue_bytes_ = 3 * payloadSize;
    Server server(options, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;

    uv_loop_t   loop{};
    uv_tcp_t    stalled{};
    sockaddr_in address{};
    Require(uv_loop_init(&loop) == 0);
    Require(uv_tcp_init_ex(&loop, &stalled, AF_INET) == 0);
    int receiveBuffer = 4096;
    Require(uv_recv_buffer_size(reinterpret_cast<uv_handle_t*>(&stalled), &receiveBuffer) == 0);
    Require(uv_ip4_addr("127.0.0.1", port, &address) == 0);
    uv_connect_t connect{};
    Require(
        uv_tcp_connect(
            &connect,
            &stalled,
            reinterpret_cast<const sockaddr*>(&address),
            [](uv_connect_t*, int status) { Require(status == 0); }) == 0);
    uv_run(&loop, UV_RUN_DEFAULT);
    const auto send = [&](const Frame& frame) {
        auto data =
            uv_buf_init(const_cast<char*>(frame->data()), static_cast<unsigned int>(frame->size()));
        uv_write_t write{};
        Require(
            uv_write(
                &write,
                reinterpret_cast<uv_stream_t*>(&stalled),
                &data,
                1,
                [](uv_write_t*, int status) { Require(status == 0); }) == 0);
        uv_run(&loop, UV_RUN_DEFAULT);
    };
    send(EncodeAuth("stalled", "test-key", false));
    serverEvents.Wait(Event::Kind::AUTHENTICATED);
    std::promise<PushResult> completion;
    auto                     queued = completion.get_future();
    Require(!server.PushText(
        "stalled", std::string(payloadSize, 'x'), Compression::NONE, [&](const PushResult& result) {
            completion.set_value(result);
        }));
    Require(queued.wait_for(5s) == std::future_status::ready);
    Require(queued.get().queued_ == 1);
    send(Encode(Command::CLOSE, {}));
    serverEvents.Wait(Event::Kind::DISCONNECTED);

    auto dial                = Dialer(TransportProtocol::TCP, port, "fresh");
    dial.reconnect_attempts_ = 25;
    dial.reconnect_delay_    = 100ms;
    Client client(dial, clientEvents.Handler());
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::AUTHENTICATED);
    Require(!server.PushText("fresh", "slot released"));
    Require(clientEvents.Wait(Event::Kind::TEXT).payload_ == "slot released");

    uv_close(reinterpret_cast<uv_handle_t*>(&stalled), nullptr);
    uv_run(&loop, UV_RUN_DEFAULT);
    Require(uv_loop_close(&loop) == 0);
}

/**
 * @brief Verify overload rejects application traffic without breaking an online session.
 * @param transport Selected transport.
 */
void Backpressure(TransportProtocol transport) {
    Events serverEvents, clientEvents;
    auto   options                     = Listener(transport);
    options.max_transport_queue_bytes_ = 8192;
    Server server(options, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    Client     client(Dialer(transport, port, "bounded"), clientEvents.Handler());
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::AUTHENTICATED);

    std::promise<PushResult> completed;
    auto                     result = completed.get_future();
    Require(!server.PushText(
        "bounded", std::string(8192, 'x'), Compression::NONE, [&](const PushResult& status) {
            completed.set_value(status);
        }));
    Require(result.wait_for(5s) == std::future_status::ready);
    const auto status = result.get();
    Require(
        status.targeted_ == 1 && status.queued_ == 0 &&
        status.error_ == std::errc::no_buffer_space);

    serverEvents.Wait(Event::Kind::PONG);
    Require(!server.PushText("bounded", "small frame"));
    Require(clientEvents.Wait(Event::Kind::TEXT).payload_ == "small frame");
    Require(client.GetState() == State::ONLINE && server.GetOnlineCount() == 1);
}

/**
 * @brief Ensure a missing listener consumes exactly the configured attempt budget.
 */
void RetryLimit() {
    Events firstEvents, clientEvents;
    Server first(Listener(TransportProtocol::TCP), firstEvents.Handler());
    Require(!first.Start());
    const auto port = firstEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    first.Stop();
    firstEvents.Wait(Event::Kind::STOPPED);
    auto options                = Dialer(TransportProtocol::TCP, port, "offline");
    options.reconnect_attempts_ = 2;
    options.reconnect_delay_    = 10ms;
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    const auto one   = clientEvents.Wait(Event::Kind::CONNECTING).meta_;
    const auto two   = clientEvents.Wait(Event::Kind::CONNECTING, 2).meta_;
    const auto three = clientEvents.Wait(Event::Kind::CONNECTING, 3).meta_;
    Require(one.connection_id_ != two.connection_id_ && two.connection_id_ != three.connection_id_);
    const auto end = clientEvents.Wait(Event::Kind::RETRIES_EXHAUSTED).meta_;
    Require(end.retry_ == 2 && static_cast<bool>(end.error_));
}

/**
 * @brief Stop from the retry callback before a zero-delay alarm can start the next round.
 * @param protocol Transport to exercise.
 */
void StopCancelsRetry(TransportProtocol protocol) {
    Events listenerEvents, clientEvents;
    Server listener(Listener(protocol), listenerEvents.Handler());
    Require(!listener.Start());
    const auto port             = listenerEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options          = Dialer(protocol, port, "stop-before-retry");
    options.reconnect_attempts_ = 2;
    options.reconnect_delay_    = 0ms;
    Client* owner               = nullptr;
    Client  client(options, [&, observe = clientEvents.Handler()](const Event& event) {
        if (event.kind_ == Event::Kind::CONNECTING) {
            Require(event.retry_ == 0);
        }
        if (event.kind_ == Event::Kind::RETRY_SCHEDULED) {
            Require(owner->GetState() == State::RETRY_WAIT);
            owner->Stop();
            Require(owner->GetState() == State::STOPPING);
        }
        observe(event);
     });
    owner = &client;
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::RETRY_SCHEDULED);
    clientEvents.Wait(Event::Kind::STOPPED);
    Require(client.GetState() == State::STOPPED);
}

/**
 * @brief A delayed CONNECTING callback must not start a transport after the deadline.
 * @param protocol Transport to exercise.
 */
void ExpiredDial(TransportProtocol protocol) {
    Events serverEvents, clientEvents;
    Server server(Listener(protocol), serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port          = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    auto       options       = Dialer(protocol, port, "expired-dial");
    options.connect_timeout_ = 25ms;
    Client client(options, [observe = clientEvents.Handler()](const Event& event) {
        if (event.kind_ == Event::Kind::CONNECTING) {
            std::this_thread::sleep_for(100ms);
        }
        Require(event.kind_ != Event::Kind::CONNECTED);
        observe(event);
    });
    Require(!client.Start());
    const auto stopped = clientEvents.Wait(Event::Kind::STOPPED).meta_;
    Require(stopped.error_ == MakeError(Error::CONNECT_TIMEOUT));
    Require(client.GetState() == State::STOPPED && server.GetOnlineCount() == 0);
}

/**
 * @brief A late diagnostic reply leaves the authenticated stream usable.
 */
void LateHello() {
    constexpr auto protocol = TransportProtocol::TCP;
    Events         serverEvents, clientEvents;
    auto listener            = Listener(protocol);
    listener.auth_timeout_   = 2s;
    listener.pong_timeout_   = 2s;
    Server server(listener, serverEvents.Handler());
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    XOS::Comet::Test::Relay relay(protocol, port);
    Require(relay.Port() != 0);
    auto options           = Dialer(protocol, relay.Port(), "late-hello");
    options.hello_timeout_ = 10ms;
    Client client(options, clientEvents.Handler());
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::AUTHENTICATED);
    Require(!client.SendHello());
    Require(clientEvents.Wait(Event::Kind::HELLO).meta_.error_ == std::errc::timed_out);
    serverEvents.Wait(Event::Kind::HELLO);
    Require(!server.PushText(options.session_id_, "still online"));
    Require(clientEvents.Wait(Event::Kind::TEXT).payload_ == "still online");
    Require(client.GetState() == State::ONLINE);
}

/**
 * @brief Account for time spent waiting for the I/O worker before starting the shutdown drain.
 */
void StopBudgetIncludesCallback() {
    constexpr auto     protocol = TransportProtocol::KCP;
    Events             serverEvents, clientEvents;
    std::promise<void> entered, resume;
    auto               waiting  = entered.get_future();
    auto               released = resume.get_future();
    auto               listener = Listener(protocol);
    listener.ping_interval_     = 300ms;
    listener.shutdown_timeout_  = 40ms;
    Server server(listener, [&, observe = serverEvents.Handler()](const Event& event) {
        observe(event);
        if (event.kind_ == Event::Kind::PONG) {
            entered.set_value();
            released.wait();
        }
    });
    Require(!server.SetPassphrase("test-key") && !server.Start());
    const auto port = serverEvents.Wait(Event::Kind::LISTENING).meta_.local_port_;
    Client     client(Dialer(protocol, port, "stop-deadline"), clientEvents.Handler());
    Require(!client.Start());
    clientEvents.Wait(Event::Kind::AUTHENTICATED);
    Require(waiting.wait_for(5s) == std::future_status::ready);
    server.Stop();
    std::this_thread::sleep_for(100ms);
    resume.set_value();

    serverEvents.Wait(Event::Kind::STOPPED);
    const auto closed = clientEvents.Wait(Event::Kind::DISCONNECTED).meta_;
    Require(closed.error_ == MakeError(Error::HEARTBEAT_TIMEOUT));
    Require(server.GetState() == State::STOPPED && server.GetOnlineCount() == 0);
}

}  // namespace

/**
 * @brief Execute native integration checks for both public transports.
 * @return Test exit status.
 */
int main() {
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED);
    Require(Detail::UvError(UV_ENOSYS) == std::errc::operation_not_supported);
    Require(Detail::UvError(UV_ENOTSUP) == std::errc::operation_not_supported);
    CompactCompression();
    FragmentedFrames();
    CredentialPacketBudget();
    StalledTcpDrain();
    ImmediateKcpReconnect();
    KcpOneWayPartition();
    StopBudgetIncludesCallback();
    LateHello();
    for (const auto protocol : {TransportProtocol::TCP, TransportProtocol::KCP}) {
        PushAndHeartbeat(protocol);
        RejectExpired(protocol);
        Reconnect(protocol);
        PacketLimit(protocol, Compression::NONE);
        PacketLimit(protocol, Compression::LZ4);
        Candidates(protocol);
        CandidateActivationFallback(protocol);
        CandidateExpiry(protocol);
        ServerDeadline(protocol, false);
        Shards(protocol);
        ShardBindFailure(protocol);
        Replacement(protocol);
        WeakNetwork(protocol);
        Backpressure(protocol);
        StopCancelsRetry(protocol);
        ExpiredDial(protocol);
    }
    ServerDeadline(TransportProtocol::TCP, true);
    RetryLimit();
    return 0;
}
