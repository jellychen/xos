/**
 * @file relay.h
 * @brief Introduces deterministic latency, stream segmentation and UDP loss in loopback tests.
 */

#ifndef XOS_BENCHMARK_COMET_RELAY_H
#define XOS_BENCHMARK_COMET_RELAY_H

#include "comet/backend/stream-transport.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

namespace XOS::Comet::Test {

/**
 * @brief Runs one asynchronous proxy between a client and its test server.
 */
class Relay final : private Detail::TransportObserver {
public:

    /**
     * @brief Open and start a loopback impairment proxy.
     * @param protocol Transport to forward.
     * @param targetPort Server port.
     * @param impairUdp Apply background datagram loss and delays.
     */
    Relay(TransportProtocol protocol, std::uint16_t targetPort, bool impairUdp = true)
        : impair_udp_(impairUdp) {
        Detail::ParseAddress("127.0.0.1", targetPort, server_);
        sockaddr_storage local{};
        Detail::ParseAddress("127.0.0.1", 0, local);
        auto* address = reinterpret_cast<const sockaddr*>(&local);
        if (protocol == TransportProtocol::TCP) {
            tcp_ = Detail::MakeTcp(loop_, *this, 4, 1024 * 1024);
            if (tcp_->Listen(address, port_) != 0 ||
                tcp_->Connect(kUpstream, reinterpret_cast<const sockaddr*>(&server_)) != 0) {
                port_ = 0;
            }
        } else if (uv_udp_init(loop_.Native(), &udp_) == 0) {
            udp_open_ = true;
            udp_.data = this;
            if (uv_udp_bind(&udp_, address, 0) == 0 && ReceiveUdp() == 0) {
                int length = sizeof(local);
                if (uv_udp_getsockname(&udp_, reinterpret_cast<sockaddr*>(&local), &length) == 0) {
                    port_ = Detail::Port(reinterpret_cast<const sockaddr*>(&local));
                }
            }
        }
        thread_ = std::thread([this] {
            static_cast<void>(loop_.Run([this] {
                if (stopping_.load(std::memory_order_acquire)) {
                    loop_.Halt();
                } else if (duplicate_initial_.exchange(false) && !first_datagram_.empty()) {
                    Forward(server_, first_datagram_);
                }
            }));
            if (tcp_) {
                tcp_->Stop();
            }
            if (udp_open_) {
                uv_udp_recv_stop(&udp_);
                uv_close(reinterpret_cast<uv_handle_t*>(&udp_), nullptr);
            }
            loop_.Drain();
        });
    }

    /**
     * @brief Stop and release proxy sockets.
     */
    ~Relay() {
        stopping_.store(true, std::memory_order_release);
        loop_.Wake();
        thread_.join();
    }

    /**
     * @brief Obtain the relay endpoint.
     * @return Actual port, or zero if bind failed.
     */
    std::uint16_t Port() const noexcept {
        return port_;
    }

    /**
     * @brief Toggle a total network outage for datagrams.
     * @param blocked True to drop all datagrams.
     */
    void Block(bool blocked) noexcept {
        blocked_.store(blocked, std::memory_order_relaxed);
    }

    /**
     * @brief Block outgoing client datagrams while preserving server-to-client traffic.
     * @param blocked Whether to drop client datagrams.
     */
    void BlockClient(bool blocked) noexcept {
        client_blocked_.store(blocked, std::memory_order_relaxed);
    }

    /**
     * @brief Forward a delayed duplicate of the first client datagram.
     */
    void RepeatFirstDatagram() noexcept {
        duplicate_initial_.store(true, std::memory_order_release);
        loop_.Wake();
    }

private:

    /**
     * @brief Outgoing TCP peer generation reserved by the fixture.
     */
    static constexpr std::uint64_t kUpstream = 1;

    /**
     * @brief Allocate an accepted socket identity.
     * @return Fresh native generation.
     */
    std::uint64_t NextId() noexcept override {
        return ++last_id_;
    }

    /**
     * @brief Remember which socket accepted the client.
     * @param id Generation.
     * @param localPort Local socket port.
     * @param peerPort Peer port.
     */
    void Connected(std::uint64_t id, std::uint16_t, std::uint16_t) override {
        if (id != kUpstream) {
            downstream_ = id;
        }
    }

    /**
     * @brief Deliver an ordered TCP prefix and suffix on separate deadline turns.
     * @param id Input generation.
     * @param bytes Borrowed stream fragment.
     */
    void Receive(std::uint64_t id, std::string_view bytes) override {
        auto&      next        = id == kUpstream ? to_client_due_ : to_server_due_;
        const auto destination = id == kUpstream ? downstream_ : kUpstream;
        const auto now         = loop_.Now();
        next                   = std::max(now + 30, next);
        const auto split       = std::min<std::size_t>(bytes.size(), 3);
        for (const auto part : {bytes.substr(0, split), bytes.substr(split)}) {
            if (!part.empty()) {
                auto frame = std::make_shared<const std::string>(part);
                static_cast<void>(loop_.After(next - now, [this, destination, frame] {
                    static_cast<void>(tcp_->Send(destination, frame));
                }));
                next += 5;
            }
        }
    }

    /**
     * @brief Close a failed native stream.
     * @param id Generation.
     * @param status Failure.
     */
    void Failed(std::uint64_t id, int) override {
        tcp_->Close(id);
        if (id == downstream_) {
            tcp_->Close(kUpstream);
        } else if (id == kUpstream) {
            tcp_->Close(downstream_);
        }
    }

    /**
     * @brief Install the UDP impairment handler.
     * @return Native status.
     */
    int ReceiveUdp() {
        return uv_udp_recv_start(
            &udp_,
            Detail::Loop::Allocate,
            [](uv_udp_t*       socket,
               ssize_t         count,
               const uv_buf_t* input,
               const sockaddr* source,
               unsigned        flags) {
                auto& relay = *static_cast<Relay*>(socket->data);
                if (count > 0 && source && !(flags & UV_UDP_PARTIAL)) {
                    relay.loop_.Guard([&] {
                        relay.Datagram(source, {input->base, static_cast<std::size_t>(count)});
                    });
                }
                Detail::Loop::Release(reinterpret_cast<uv_handle_t*>(socket), *input);
            });
    }

    /**
     * @brief Lose one in seven datagrams and reorder others by varying latency.
     * @param source Sender's address.
     * @param bytes Borrowed raw datagram.
     */
    void Datagram(const sockaddr* source, std::string_view bytes) {
        const bool upstream =
            Detail::Port(source) == Detail::Port(reinterpret_cast<const sockaddr*>(&server_));
        if (!upstream) {
            std::memcpy(&client_, source, sizeof(sockaddr_in));
            if (first_datagram_.empty()) {
                first_datagram_.assign(bytes);
            }
        }
        auto& packets = upstream ? to_client_ : to_server_;
        ++packets;
        if (blocked_.load(std::memory_order_relaxed) ||
            (!upstream && client_blocked_.load(std::memory_order_relaxed))) {
            return;
        }
        const auto address = upstream ? client_ : server_;
        if (!impair_udp_) {
            Forward(address, bytes);
        } else if (packets % 7 != 0) {
            const auto latency = packets % 3 == 0 ? 65 : 8;
            static_cast<void>(
                loop_.After(latency, [this, upstream, address, packet = std::string(bytes)] {
                    if (!blocked_.load(std::memory_order_relaxed) &&
                        (upstream || !client_blocked_.load(std::memory_order_relaxed))) {
                        Forward(address, packet);
                    }
                }));
        }
    }

    /**
     * @brief Forward datagram bytes through the test relay.
     * @param address Receiving address.
     * @param packet UDP payload.
     */
    void Forward(const sockaddr_storage& address, std::string_view packet) {
        auto buffer =
            uv_buf_init(const_cast<char*>(packet.data()), static_cast<unsigned int>(packet.size()));
        uv_udp_try_send(&udp_, &buffer, 1, reinterpret_cast<const sockaddr*>(&address));
    }

    /**
     * @brief Native loop, owned handles and worker lifetime.
     */
    Detail::Loop                       loop_;
    std::unique_ptr<Detail::Transport> tcp_;
    uv_udp_t                           udp_{};
    bool                               udp_open_ = false;
    std::thread                        thread_;
    /**
     * @brief Endpoints, active native socket ID, and per-direction impairment state.
     */
    sockaddr_storage  server_{};
    sockaddr_storage  client_{};
    std::uint16_t     port_          = 0;
    std::uint64_t     last_id_       = kUpstream;
    std::uint64_t     downstream_    = 0;
    std::uint64_t     to_client_due_ = 0;
    std::uint64_t     to_server_due_ = 0;
    std::uint64_t     to_client_     = 0;
    std::uint64_t     to_server_     = 0;
    std::string       first_datagram_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> duplicate_initial_{false};
    std::atomic<bool> blocked_{false};
    std::atomic<bool> client_blocked_{false};
    const bool        impair_udp_;
};

}  // namespace XOS::Comet::Test

#endif
