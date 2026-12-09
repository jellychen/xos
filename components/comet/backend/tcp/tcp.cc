/**
 * @file tcp.cc
 * @brief Implements TCP streams with libuv's platform-native asynchronous socket backend.
 */

#include "../stream-transport.h"
#include "tcp-write.h"
#include "../send-budget.h"

#include <unordered_map>

namespace XOS::Comet::Detail {
namespace {

class TcpTransport;

constexpr std::uint64_t kDrainTimeoutMs = 1000;

/**
 * @brief Stable per-socket state retained until all native callbacks complete.
 */
struct TcpPeer {
    /**
     * @brief Accepted or outgoing TCP handle.
     */
    uv_tcp_t socket_{};
    /**
     * @brief Worker owner and connection generation.
     */
    TcpTransport* owner_ = nullptr;
    std::uint64_t id_    = 0;
    /**
     * @brief Outstanding write memory and graceful-close state.
     */
    std::size_t   queued_      = 0;
    Loop::TimerId drain_timer_ = Loop::no_timer_;
    bool          draining_    = false;
};

/**
 * @brief Owns the listener and active TCP socket generations.
 */
class TcpTransport final : public Transport {
public:

    /**
     * @brief Store worker dependencies and peer limits.
     * @param loop Native I/O loop.
     * @param observer Callback receiver.
     * @param maxPeers Maximum sockets.
     * @param maxQueued Maximum bytes retained per peer.
     * @param maxPending Combined pending send ceiling.
     */
    TcpTransport(
        Loop&              loop,
        TransportObserver& observer,
        std::size_t        maxPeers,
        std::size_t        maxQueued,
        std::size_t        maxPending)
        : loop_(loop),
          observer_(observer),
          max_peers_(maxPeers),
          max_queued_(maxQueued),
          budget_(maxPending) {
    }

    /**
     * @brief Bind and listen.
     * @param address Local endpoint.
     * @param port Bound port.
     * @return Libuv status.
     */
    int Listen(const sockaddr* address, std::uint16_t& port) override {
        int status = uv_tcp_init(loop_.Native(), &listener_);
        if (status != 0) {
            return status;
        }
        listening_     = true;
        listener_.data = this;
        status         = uv_tcp_bind(&listener_, address, 0);
        if (status == 0) {
            status = uv_listen(
                reinterpret_cast<uv_stream_t*>(&listener_),
                4096,
                [](uv_stream_t* listener, int result) {
                    auto& owner = *static_cast<TcpTransport*>(listener->data);
                    owner.loop_.Guard([&] { owner.Accept(listener, result); });
                });
        }
        if (status == 0) {
            sockaddr_storage local{};
            int              length = sizeof(local);
            status = uv_tcp_getsockname(&listener_, reinterpret_cast<sockaddr*>(&local), &length);
            port   = Port(reinterpret_cast<const sockaddr*>(&local));
        }
        return status;
    }

    /**
     * @brief Open an outgoing socket.
     * @param id Fresh ID.
     * @param address Peer.
     * @return Submission status.
     */
    int Connect(std::uint64_t id, const sockaddr* address) override {
        const auto [peer, status] = Create(id);
        if (status != 0) {
            return status;
        }
        auto request     = std::make_unique<uv_connect_t>();
        request->data    = peer;
        const int result = uv_tcp_connect(
            request.get(), &peer->socket_, address, [](uv_connect_t* native, int status) {
                std::unique_ptr<uv_connect_t> request(native);
                auto&                         peer  = *static_cast<TcpPeer*>(request->data);
                auto&                         owner = *peer.owner_;
                if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&peer.socket_))) {
                    owner.loop_.Guard([&] { owner.Ready(peer, status); });
                }
            });
        if (result == 0) {
            request.release();
        }
        return result;
    }

    /**
     * @brief Queue a frame.
     * @param id Live ID.
     * @param frame Shared bytes.
     * @param control Whether the control reserve is available.
     * @return Submission status, including queue saturation.
     */
    int Send(std::uint64_t id, const Frame& frame, bool control) override {
        const auto found = peers_.find(id);
        if (found == peers_.end() || found->second->draining_) {
            return UV_ENOTCONN;
        }
        auto& peer   = *found->second;
        auto* stream = reinterpret_cast<uv_stream_t*>(&peer.socket_);
        auto  buffer =
            uv_buf_init(const_cast<char*>(frame->data()), static_cast<unsigned int>(frame->size()));
        const std::size_t charge = frame->capacity() + sizeof(TcpWrite);
        if (charge > max_queued_ - peer.queued_ || !budget_.CanCharge(charge, control)) {
            return UV_ENOBUFS;
        }
        if (peer.queued_ == 0) {
            const int written = uv_try_write(stream, &buffer, 1);
            if (written == static_cast<int>(frame->size())) {
                return 0;
            }
            if (written > 0) {
                buffer.base += written;
                buffer.len -= written;
            } else if (written < 0 && written != UV_EAGAIN && written != UV_ENOSYS) {
                return written;
            }
        }
        std::unique_ptr<TcpWrite> write(new (std::nothrow) TcpWrite);
        if (!write) {
            // If a prefix reached TCP, the caller must close rather than append another frame.
            return buffer.len == frame->size() ? UV_ENOMEM : UV_EPIPE;
        }
        write->frame_        = frame;
        write->charge_       = charge;
        write->request_.data = write.get();
        const int status =
            uv_write(&write->request_, stream, &buffer, 1, [](uv_write_t* request, int result) {
                std::unique_ptr<TcpWrite> write(static_cast<TcpWrite*>(request->data));
                auto&                     peer = *static_cast<TcpPeer*>(request->handle->data);
                peer.queued_ -= write->charge_;
                peer.owner_->budget_.Remove(write->charge_);
                if (result < 0 && !peer.draining_ &&
                    !uv_is_closing(reinterpret_cast<uv_handle_t*>(&peer.socket_))) {
                    auto& owner = *peer.owner_;
                    owner.loop_.Guard([&] { owner.observer_.Failed(peer.id_, result); });
                }
            });
        if (status == 0) {
            peer.queued_ += charge;
            budget_.Add(charge);
            write.release();
        } else if (buffer.len != frame->size()) {
            // A partial frame must never be followed by another frame on this stream.
            return UV_EPIPE;
        }
        return status;
    }

    /**
     * @brief Remove the socket.
     * @param id Generation.
     * @param flush Drain a final response.
     */
    void Close(std::uint64_t id, bool flush = false) noexcept override {
        const auto found = peers_.find(id);
        if (found == peers_.end()) {
            return;
        }
        auto* peer   = found->second;
        auto* stream = reinterpret_cast<uv_stream_t*>(&peer->socket_);
        uv_read_stop(stream);
        if (flush && !peer->draining_) {
            peer->draining_ = true;
            if (Drain(*peer, stream)) {
                return;
            }
        }
        loop_.Cancel(peer->drain_timer_);
        peers_.erase(found);
        uv_close(reinterpret_cast<uv_handle_t*>(&peer->socket_), [](uv_handle_t* handle) {
            delete static_cast<TcpPeer*>(handle->data);
        });
        if (peers_.empty()) {
            observer_.TransportDrained();
        }
    }

    /**
     * @brief Pre-size connection indexes before accepting.
     * @param count Expected peers.
     */
    void Reserve(std::size_t count) override {
        peers_.reserve(count);
    }

    /**
     * @brief Close the listening socket.
     */
    void StopAccepting() noexcept override {
        if (listening_) {
            uv_close(reinterpret_cast<uv_handle_t*>(&listener_), nullptr);
            listening_ = false;
        }
    }

    /**
     * @brief Query stream ownership.
     * @return True when no sockets await shutdown.
     */
    bool Empty() const noexcept override {
        return peers_.empty();
    }

    /**
     * @brief Stop accepting and close every live socket.
     */
    void Stop() noexcept override {
        StopAccepting();
        while (!peers_.empty()) {
            Close(peers_.begin()->first);
        }
    }

private:

    /**
     * @brief Finish pending writes and send a FIN within the peer drain deadline.
     * @param peer Closing socket.
     * @param stream Native stream for the socket.
     * @return True if the native shutdown was submitted.
     */
    bool Drain(TcpPeer& peer, uv_stream_t* stream) noexcept {
        std::unique_ptr<uv_shutdown_t> request(new (std::nothrow) uv_shutdown_t{});
        if (!request) {
            return false;
        }
        if (peer.queued_ != 0) {
            try {
                peer.drain_timer_ = loop_.After(kDrainTimeoutMs, [this, &peer] {
                    peer.drain_timer_ = Loop::no_timer_;
                    Close(peer.id_);
                });
            } catch (const std::bad_alloc&) {
                return false;
            }
        }
        request->data = &peer;
        if (uv_shutdown(request.get(), stream, [](uv_shutdown_t* native, int) {
                std::unique_ptr<uv_shutdown_t> request(native);
                auto&                          peer = *static_cast<TcpPeer*>(request->data);
                if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&peer.socket_))) {
                    peer.owner_->Close(peer.id_);
                }
            }) != 0) {
            return false;
        }
        request.release();
        return true;
    }

    /**
     * @brief Allocate a stable socket.
     * @param id Generation.
     * @return Peer and status.
     */
    std::pair<TcpPeer*, int> Create(std::uint64_t id) {
        auto peer              = std::make_unique<TcpPeer>();
        peer->owner_           = this;
        peer->id_              = id;
        auto [entry, inserted] = peers_.try_emplace(id, peer.get());
        if (!inserted) {
            return {nullptr, UV_EALREADY};
        }
        const int status = uv_tcp_init(loop_.Native(), &peer->socket_);
        if (status != 0) {
            peers_.erase(entry);
            return {nullptr, status};
        }
        peer->socket_.data = peer.get();
        return {peer.release(), 0};
    }

    /**
     * @brief Accept a native socket and activate it if there is capacity.
     * @param listener Native listener.
     * @param status Native accept readiness result.
     */
    void Accept(uv_stream_t* listener, int status) {
        if (status != 0) {
            observer_.Failed(0, status);
            return;
        }
        const bool full          = peers_.size() >= max_peers_;
        const auto id            = observer_.NextId();
        const auto [peer, error] = Create(id);
        if (error != 0) {
            observer_.Failed(0, error);
            return;
        }
        status = uv_accept(listener, reinterpret_cast<uv_stream_t*>(&peer->socket_));
        if (status != 0 || full) {
            Close(id);
            if (status != 0 && status != UV_EAGAIN) {
                observer_.Failed(0, status);
            }
            return;
        }
        Ready(*peer, 0);
    }

    /**
     * @brief Enable reads and publish a connected socket.
     * @param peer Stable socket.
     * @param status Connect completion status.
     */
    void Ready(TcpPeer& peer, int status) {
        if (status == 0) {
            uv_tcp_nodelay(&peer.socket_, 1);
            status = uv_read_start(
                reinterpret_cast<uv_stream_t*>(&peer.socket_),
                Loop::Allocate,
                [](uv_stream_t* stream, ssize_t count, const uv_buf_t* buffer) {
                    auto& peer  = *static_cast<TcpPeer*>(stream->data);
                    auto& owner = *peer.owner_;
                    if (!peer.draining_ && !uv_is_closing(reinterpret_cast<uv_handle_t*>(stream))) {
                        owner.loop_.Guard([&] {
                            if (count > 0) {
                                owner.observer_.Receive(
                                    peer.id_, {buffer->base, static_cast<std::size_t>(count)});
                            } else if (count < 0) {
                                owner.observer_.Failed(peer.id_, static_cast<int>(count));
                            }
                        });
                    }
                    Loop::Release(reinterpret_cast<uv_handle_t*>(stream), *buffer);
                });
        }
        if (status != 0) {
            const auto id = peer.id_;
            Close(id);
            observer_.Failed(id, status);
            return;
        }
        sockaddr_storage local{}, remote{};
        int              localLength  = sizeof(local);
        int              remoteLength = sizeof(remote);
        uv_tcp_getsockname(&peer.socket_, reinterpret_cast<sockaddr*>(&local), &localLength);
        uv_tcp_getpeername(&peer.socket_, reinterpret_cast<sockaddr*>(&remote), &remoteLength);
        observer_.Connected(
            peer.id_,
            Port(reinterpret_cast<const sockaddr*>(&local)),
            Port(reinterpret_cast<const sockaddr*>(&remote)));
    }

    /**
     * @brief Loop-owned adapter, borrowed observer, and active socket limits.
     */
    Loop&              loop_;
    TransportObserver& observer_;
    const std::size_t  max_peers_;
    const std::size_t  max_queued_;
    SendBudget         budget_;
    /**
     * @brief Listener lifetime and stable outgoing or accepted socket generations.
     */
    uv_tcp_t                                    listener_{};
    bool                                        listening_ = false;
    std::unordered_map<std::uint64_t, TcpPeer*> peers_;
};

}  // namespace

/**
 * @brief Create the TCP engine.
 * @param loop Native worker.
 * @param observer Event receiver.
 * @param maxPeers Connection limit.
 * @param maxQueued Per-peer budget.
 * @param maxPending Combined pending send ceiling.
 * @return Owned transport.
 */
std::unique_ptr<Transport> MakeTcp(
    Loop&              loop,
    TransportObserver& observer,
    std::size_t        maxPeers,
    std::size_t        maxQueued,
    std::size_t        maxPending) {
    return std::make_unique<TcpTransport>(loop, observer, maxPeers, maxQueued, maxPending);
}

}  // namespace XOS::Comet::Detail
