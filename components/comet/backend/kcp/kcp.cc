/**
 * @file kcp.cc
 * @brief Runs KCP byte streams over asynchronous native UDP with per-peer deadlines.
 */

#include "peer.h"
#include "retired.h"
#include "../send-budget.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace XOS::Comet::Detail {
namespace {

/**
 * @brief Standard KCP header size, path MTU and conservative application send chunk.
 */
constexpr int         kOverhead  = 24;
constexpr int         kMtu       = 1200;
constexpr int         kMss       = kMtu - kOverhead;
constexpr std::size_t kSendChunk = 32 * kMss;
/**
 * @brief KCP uses these command bytes for stream data and acknowledgments.
 */
constexpr std::size_t   kSendCharge = kMss + sizeof(IKCPSEG) + 32;
constexpr unsigned char kPush       = 81;
constexpr unsigned char kAsk        = 83;
constexpr unsigned char kTell       = 84;

class KcpTransport;

/**
 * @brief Native UDP socket with a listener ID of zero or one outgoing stream ID.
 */
struct UdpSocket {
    /**
     * @brief Native handle, owning transport and outgoing generation.
     */
    uv_udp_t      handle_{};
    KcpTransport* owner_ = nullptr;
    std::uint64_t id_    = 0;
};

/**
 * @brief Read a KCP little-endian integer.
 * @param bytes Source.
 * @return Decoded value.
 */
std::uint32_t Little(const char* bytes) noexcept {
    return std::uint32_t(static_cast<unsigned char>(bytes[0])) |
           (std::uint32_t(static_cast<unsigned char>(bytes[1])) << 8) |
           (std::uint32_t(static_cast<unsigned char>(bytes[2])) << 16) |
           (std::uint32_t(static_cast<unsigned char>(bytes[3])) << 24);
}

/**
 * @brief Canonicalize a UDP remote and conversation for hash lookup.
 * @param address IPv4 or IPv6 endpoint.
 * @param conversation KCP conversation number.
 * @return Hash key including scope and port.
 */
DatagramKey Key(const sockaddr* address, std::uint32_t conversation) noexcept {
    DatagramKey key{};
    key[0] = address->sa_family == AF_INET6 ? 6 : 4;
    PutNumber(key.data() + 1, conversation);
    if (address->sa_family == AF_INET6) {
        const auto& ipv6 = *reinterpret_cast<const sockaddr_in6*>(address);
        std::memcpy(key.data() + 5, &ipv6.sin6_addr, 16);
        std::memcpy(key.data() + 21, &ipv6.sin6_port, 2);
        PutNumber(key.data() + 23, ipv6.sin6_scope_id);
    } else {
        const auto& ipv4 = *reinterpret_cast<const sockaddr_in*>(address);
        std::memcpy(key.data() + 5, &ipv4.sin_addr, 4);
        std::memcpy(key.data() + 21, &ipv4.sin_port, 2);
    }
    return key;
}

/**
 * @brief Validate stream-mode segments before passing them to KCP.
 * @param bytes Borrowed UDP datagram.
 * @param initial Receives true when a new peer may authenticate from this datagram.
 * @return True for a concatenation of complete, supported KCP segments.
 */
bool Inspect(std::string_view bytes, bool& initial) noexcept {
    if (bytes.size() < kOverhead || bytes.size() > kMtu) {
        return false;
    }
    const auto conversation = Little(bytes.data());
    while (bytes.size() >= kOverhead) {
        const auto command = static_cast<unsigned char>(bytes[4]);
        const auto length  = Little(bytes.data() + 20);
        if (Little(bytes.data()) != conversation || bytes[5] != 0 || command < kPush ||
            command > kTell || length > bytes.size() - kOverhead ||
            (command != kPush && length != 0) || (command == kPush && length == 0)) {
            return false;
        }
        if (command == kPush && Little(bytes.data() + 12) == 0 && length >= kHeaderSize) {
            initial = bytes[kOverhead + kNumberSize] == static_cast<char>(Command::AUTH);
        }
        bytes.remove_prefix(kOverhead + length);
    }
    return bytes.empty();
}

/**
 * @brief Binds native UDP sockets and advances only active KCP conversations.
 */
class KcpTransport final : public Transport {
public:

    /**
     * @brief Bind transport state to its worker.
     * @param loop Native loop.
     * @param observer Connection callback receiver.
     * @param maxPeers Maximum live conversations.
     * @param maxQueued Maximum queued bytes per conversation.
     * @param maxPending Combined pending send ceiling.
     */
    KcpTransport(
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
     * @brief Bind a shared UDP listener.
     * @param address Local endpoint.
     * @param port Bound port.
     * @return Native status.
     */
    int Listen(const sockaddr* address, std::uint16_t& port) override {
        int status = 0;
        listener_  = Open(0, status);
        if (!listener_) {
            return status;
        }
        status = uv_udp_bind(&listener_->handle_, address, 0);
        if (status == 0) {
            // Shared sockets receive traffic for every conversation. The kernel caps these hints.
            int receiveBuffer = 4 * 1024 * 1024;
            int sendBuffer    = 4 * 1024 * 1024;
            uv_recv_buffer_size(
                reinterpret_cast<uv_handle_t*>(&listener_->handle_), &receiveBuffer);
            uv_send_buffer_size(reinterpret_cast<uv_handle_t*>(&listener_->handle_), &sendBuffer);
            status = Read(*listener_);
        }
        if (status == 0) {
            sockaddr_storage local{};
            int              length = sizeof(local);
            status                  = uv_udp_getsockname(
                &listener_->handle_, reinterpret_cast<sockaddr*>(&local), &length);
            port        = Port(reinterpret_cast<const sockaddr*>(&local));
            local_port_ = port;
        }
        return status;
    }

    /**
     * @brief Create a fresh UDP socket and KCP conversation.
     * @param id Generation.
     * @param address Remote endpoint.
     * @return Native status.
     */
    int Connect(std::uint64_t id, const sockaddr* address) override {
        if (peers_.size() >= max_peers_) {
            return UV_ENOBUFS;
        }
        auto& peer   = Create(id, address, nullptr);
        int   status = 0;
        auto* socket = Open(id, status);
        if (!socket) {
            Close(id);
            return status;
        }
        peer.socket_ = &socket->handle_;
        status       = uv_udp_connect(peer.socket_, address);
        if (status == 0) {
            status = Read(*socket);
        }
        sockaddr_storage local{};
        if (status == 0) {
            int length = sizeof(local);
            status = uv_udp_getsockname(peer.socket_, reinterpret_cast<sockaddr*>(&local), &length);
        }
        if (status == 0) {
            observer_.Connected(id, Port(reinterpret_cast<const sockaddr*>(&local)), Port(address));
        } else {
            Close(id);
        }
        return status;
    }

    /**
     * @brief Queue reliable ordered bytes.
     * @param id Conversation.
     * @param frame Shared bytes.
     * @param control Whether the control reserve is available.
     * @return Transport submission status.
     */
    int Send(std::uint64_t id, const Frame& frame, bool control) override {
        const auto found = peers_.find(id);
        if (found == peers_.end() || found->second->closing_at_ != 0) {
            return UV_ENOTCONN;
        }
        auto&      peer     = *found->second;
        const auto segments = (frame->size() + kMss - 1) / kMss;
        const auto waiting  = static_cast<std::size_t>(ikcp_waitsnd(peer.kcp_.get()));
        if (waiting + segments > std::max<std::size_t>(1, max_queued_ / kSendCharge) ||
            !budget_.CanCharge(segments * kSendCharge, control)) {
            return UV_ENOBUFS;
        }
        // Obtain a retransmission alarm before any bytes of this frame can be sent.
        try {
            Schedule(peer, true);
        } catch (const std::bad_alloc&) {
            return UV_ENOMEM;
        }
        std::string_view remaining = *frame;
        while (!remaining.empty()) {
            const auto size = std::min(kSendChunk, remaining.size());
            if (ikcp_send(peer.kcp_.get(), remaining.data(), static_cast<int>(size)) < 0) {
                RefreshBudget(peer);
                return UV_EPIPE;
            }
            remaining.remove_prefix(size);
        }
        RefreshBudget(peer);
        ikcp_update(peer.kcp_.get(), static_cast<IUINT32>(loop_.Now()));
        ikcp_flush(peer.kcp_.get());
        return 0;
    }

    /**
     * @brief Remove one stream or finish sending its rejection.
     * @param id Generation.
     * @param flush True to let KCP retransmit the final response for a bounded interval.
     */
    void Close(std::uint64_t id, bool flush = false) noexcept override {
        const auto found = peers_.find(id);
        if (found == peers_.end()) {
            return;
        }
        auto& peer = *found->second;
        if (flush && peer.closing_at_ == 0) {
            // Acknowledge the final peer command before discarding a quiet conversation.
            ikcp_update(peer.kcp_.get(), static_cast<IUINT32>(loop_.Now()));
            ikcp_flush(peer.kcp_.get());
            if (ikcp_waitsnd(peer.kcp_.get()) != 0 && peer.timer_ != Loop::no_timer_) {
                peer.closing_at_ = loop_.Now() + 1000;
                return;
            }
        }
        loop_.Cancel(peer.timer_);
        if (peer.incoming_) {
            if (accepting_) {
                retired_.Remember(peer.key_, loop_.Now());
            }
            remotes_.erase(peer.key_);
        } else if (peer.socket_) {
            CloseSocket(static_cast<UdpSocket*>(peer.socket_->data));
        }
        budget_.Remove(peer.send_charge_);
        peers_.erase(found);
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
        remotes_.reserve(count);
    }

    /**
     * @brief Stop accepting new conversations while existing acknowledgments still arrive.
     */
    void StopAccepting() noexcept override {
        accepting_ = false;
    }

    /**
     * @brief Query remaining conversations.
     * @return True when none await shutdown.
     */
    bool Empty() const noexcept override {
        return peers_.empty();
    }

    /**
     * @brief Release peers, retransmission timers and the UDP listener.
     */
    void Stop() noexcept override {
        while (!peers_.empty()) {
            Close(peers_.begin()->first);
        }
        if (listener_) {
            CloseSocket(listener_);
            listener_ = nullptr;
        }
    }

private:

    /**
     * @brief Open a UDP handle.
     * @param id Owning generation or zero.
     * @param status Result.
     * @return Owned socket freed by its native close callback.
     */
    UdpSocket* Open(std::uint64_t id, int& status) {
        auto socket    = std::make_unique<UdpSocket>();
        socket->owner_ = this;
        socket->id_    = id;
        status         = uv_udp_init(loop_.Native(), &socket->handle_);
        if (status != 0) {
            return nullptr;
        }
        socket->handle_.data = socket.get();
        return socket.release();
    }

    /**
     * @brief Close and release a UDP handle.
     * @param socket Owned socket.
     */
    static void CloseSocket(UdpSocket* socket) noexcept {
        uv_udp_recv_stop(&socket->handle_);
        uv_close(reinterpret_cast<uv_handle_t*>(&socket->handle_), [](uv_handle_t* handle) {
            delete static_cast<UdpSocket*>(handle->data);
        });
    }

    /**
     * @brief Start native datagram reception.
     * @param socket Initialized socket.
     * @return Submission status.
     */
    int Read(UdpSocket& socket) {
        return uv_udp_recv_start(
            &socket.handle_,
            Loop::Allocate,
            [](uv_udp_t*       handle,
               ssize_t         count,
               const uv_buf_t* bytes,
               const sockaddr* address,
               unsigned        flags) {
                auto& socket = *static_cast<UdpSocket*>(handle->data);
                auto& owner  = *socket.owner_;
                owner.loop_.Guard([&] {
                    if (count < 0) {
                        owner.observer_.Failed(socket.id_, static_cast<int>(count));
                    } else if (count > 0 && address && (flags & UV_UDP_PARTIAL) == 0) {
                        owner.Input(
                            socket, address, {bytes->base, static_cast<std::size_t>(count)});
                    }
                });
                Loop::Release(reinterpret_cast<uv_handle_t*>(handle), *bytes);
            });
    }

    /**
     * @brief Create a stream conversation.
     * @param id Generation.
     * @param address Remote.
     * @param socket Server socket or null for an outgoing conversation.
     * @param conversation Incoming conversation number.
     * @return New peer.
     */
    KcpPeer& Create(
        std::uint64_t   id,
        const sockaddr* address,
        UdpSocket*      socket,
        std::uint32_t   conversation = 0) {
        if (socket == nullptr) {
            // Distinguish concurrent clients and reuses of an ephemeral UDP port.
            if (uv_random(nullptr, nullptr, &conversation, sizeof(conversation), 0, nullptr) != 0) {
                conversation = static_cast<std::uint32_t>(uv_hrtime() ^ id);
            }
        }
        auto peer       = std::make_unique<KcpPeer>();
        peer->id_       = id;
        peer->incoming_ = socket != nullptr;
        peer->socket_   = socket ? &socket->handle_ : nullptr;
        std::memcpy(
            &peer->address_,
            address,
            address->sa_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in));
        peer->key_ = Key(address, conversation);
        peer->kcp_.reset(ikcp_create(conversation, peer.get()));
        if (!peer->kcp_) {
            throw std::bad_alloc();
        }
        if (ikcp_setmtu(peer->kcp_.get(), kMtu) != 0) {
            throw std::bad_alloc();
        }
        peer->kcp_->stream = 1;
        // Keep KCP's congestion window enabled on shared networks.
        ikcp_nodelay(peer->kcp_.get(), 1, 10, 2, 0);
        ikcp_setoutput(peer->kcp_.get(), [](const char* bytes, int size, ikcpcb*, void* user) {
            const auto& peer = *static_cast<KcpPeer*>(user);
            auto buffer = uv_buf_init(const_cast<char*>(bytes), static_cast<unsigned int>(size));
            const auto* address =
                peer.incoming_ ? reinterpret_cast<const sockaddr*>(&peer.address_) : nullptr;
            // UDP backpressure can drop a datagram. KCP retains the bytes for retransmission.
            return uv_udp_try_send(peer.socket_, &buffer, 1, address);
        });
        ikcp_update(peer->kcp_.get(), static_cast<IUINT32>(loop_.Now()));
        auto& result = *peers_.emplace(id, std::move(peer)).first->second;
        if (socket) {
            remotes_.emplace(result.key_, id);
        }
        return result;
    }

    /**
     * @brief Route a valid datagram and deliver complete ordered KCP stream segments.
     * @param socket Ready UDP handle.
     * @param address Sender's endpoint.
     * @param bytes Borrowed datagram.
     */
    void Input(UdpSocket& socket, const sockaddr* address, std::string_view bytes) {
        bool initial = false;
        if (!Inspect(bytes, initial)) {
            return;
        }
        const auto conversation = Little(bytes.data());
        auto       id           = socket.id_;
        if (id == 0) {
            const auto key   = Key(address, conversation);
            const auto found = remotes_.find(key);
            if (found != remotes_.end()) {
                id = found->second;
            } else if (
                accepting_ && initial && peers_.size() < max_peers_ &&
                !retired_.Contains(key, loop_.Now())) {
                id = observer_.NextId();
                Create(id, address, &socket, conversation);
                observer_.Connected(id, local_port_, Port(address));
            } else {
                return;
            }
        }
        auto found = peers_.find(id);
        if (found == peers_.end() || found->second->kcp_->conv != conversation) {
            return;
        }
        auto* peer = found->second.get();
        if (peer->kcp_->ackcount > 64) {
            // Keep a burst of duplicate datagrams from growing the acknowledgment buffer.
            ikcp_flush(peer->kcp_.get());
        }
        const int status =
            ikcp_input(peer->kcp_.get(), bytes.data(), static_cast<long>(bytes.size()));
        RefreshBudget(*peer);
        if (status < 0) {
            if (status == -5) {
                if (peer->closing_at_ != 0) {
                    Close(id);
                } else {
                    observer_.Failed(id, UV_ENOMEM);
                }
            }
            return;
        }

        // An observer can close its connection while consuming a frame.
        std::array<char, kMtu> buffer{};
        while (peer->closing_at_ == 0) {
            const int count = ikcp_recv(peer->kcp_.get(), buffer.data(), kMtu);
            if (count <= 0) {
                break;
            }
            observer_.Receive(id, {buffer.data(), static_cast<std::size_t>(count)});
            found = peers_.find(id);
            if (found == peers_.end()) {
                return;
            }
            peer = found->second.get();
        }
        if (peer->closing_at_ != 0 && ikcp_waitsnd(peer->kcp_.get()) == 0) {
            Close(id);
            return;
        }
        Schedule(*peer);
    }

    /**
     * @brief Update send memory accounting after new segments or acknowledgments.
     * @param peer Live KCP conversation.
     */
    void RefreshBudget(KcpPeer& peer) noexcept {
        budget_.Remove(peer.send_charge_);
        peer.send_charge_ = static_cast<std::size_t>(ikcp_waitsnd(peer.kcp_.get())) * kSendCharge;
        budget_.Add(peer.send_charge_);
    }

    /**
     * @brief Arm the next active KCP maintenance interval.
     * @param peer Stable stream state.
     * @param submitting Whether a new send is about to enqueue bytes.
     */
    void Schedule(KcpPeer& peer, bool submitting = false) {
        if (peer.timer_ != Loop::no_timer_) {
            return;
        }
        const auto* kcp = peer.kcp_.get();
        if (!submitting && ikcp_waitsnd(kcp) == 0 && kcp->ackcount == 0 && kcp->probe == 0) {
            return;
        }
        const auto now   = static_cast<IUINT32>(loop_.Now());
        const auto next  = ikcp_check(kcp, now);
        const auto delay = static_cast<std::int32_t>(next - now);
        peer.timer_      = loop_.After(
            static_cast<std::uint64_t>(std::max(delay, 1)), [this, id = peer.id_] { Update(id); });
    }

    /**
     * @brief Retransmit or flush ACKs for one due stream.
     * @param id Active generation.
     */
    void Update(std::uint64_t id) {
        auto& peer     = *peers_.at(id);
        peer.timer_    = Loop::no_timer_;
        const auto now = loop_.Now();
        if (peer.closing_at_ != 0 && now >= peer.closing_at_) {
            Close(id);
            return;
        }
        ikcp_update(peer.kcp_.get(), static_cast<IUINT32>(now));
        if (peer.kcp_->state == static_cast<IUINT32>(-1)) {
            if (peer.closing_at_ != 0) {
                Close(id);
            } else {
                observer_.Failed(id, UV_ETIMEDOUT);
            }
            return;
        }
        Schedule(peer);
    }

    /**
     * @brief Worker, callbacks, resource ceilings, and one optional server socket.
     */
    Loop&              loop_;
    TransportObserver& observer_;
    const std::size_t  max_peers_;
    const std::size_t  max_queued_;
    SendBudget         budget_;
    UdpSocket*         listener_   = nullptr;
    std::uint16_t      local_port_ = 0;
    bool               accepting_  = true;
    /**
     * @brief Constant-time generation and datagram source indexes.
     */
    std::unordered_map<std::uint64_t, std::unique_ptr<KcpPeer>>  peers_;
    std::unordered_map<DatagramKey, std::uint64_t, DatagramHash> remotes_;
    RetiredConversations                                         retired_;
};

}  // namespace

/**
 * @brief Create the KCP engine.
 * @param loop Native worker.
 * @param observer Event receiver.
 * @param maxPeers Connection limit.
 * @param maxQueued Per-peer budget.
 * @param maxPending Combined pending send ceiling.
 * @return Owned transport.
 */
std::unique_ptr<Transport> MakeKcp(
    Loop&              loop,
    TransportObserver& observer,
    std::size_t        maxPeers,
    std::size_t        maxQueued,
    std::size_t        maxPending) {
    return std::make_unique<KcpTransport>(loop, observer, maxPeers, maxQueued, maxPending);
}

}  // namespace XOS::Comet::Detail
