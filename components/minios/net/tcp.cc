/**
 * @file tcp.cc
 * @brief TCP connection state, byte-stream flow control and one-shot retransmission.
 */

#include "net/tcp.h"

#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "net/tcp-segment.h"

namespace XOS::MiniOS::Detail {

namespace {

// One segment in flight per connection bounds transmit storage and congestion window.
constexpr unsigned kStreams         = 24;
constexpr size_t   kReceiveBytes    = 4096;
constexpr unsigned kSynRetries      = 4;
constexpr unsigned kDataRetries     = 6;
constexpr unsigned kTimeWaitSeconds = 60;

/**
 * @brief Connection and handshake phases. Each established stream tracks two independent halves.
 */
enum class TcpState {
    /**
     * @brief Control block is available.
     */
    FREE,
    /**
     * @brief Socket exists before an active or passive open.
     */
    OPEN,
    /**
     * @brief Passive endpoint that owns pending children.
     */
    LISTEN,
    /**
     * @brief Active SYN sent, awaiting a SYN acknowledgment.
     */
    SYN_SENT,
    /**
     * @brief Passive SYN-ACK sent, awaiting the final ACK.
     */
    SYN_RECEIVED,
    /**
     * @brief Connection with independent receive and transmit closure.
     */
    ESTABLISHED,
    /**
     * @brief Both halves closed; retain the tuple to acknowledge duplicate FIN.
     */
    TIME_WAIT,
    /**
     * @brief Terminal EOF or stored transport error.
     */
    ENDED,
};

}  // namespace

/**
 * @brief Fixed state and buffers for a listener or TCP connection.
 */
struct TcpStream {
    /**
     * @brief Current connection phase.
     */
    TcpState state_;
    /**
     * @brief Backlog owner until the passive child is accepted.
     */
    TcpStream* listener_;
    /**
     * @brief Bound or selected local endpoint.
     */
    Endpoint local_;
    /**
     * @brief Peer endpoint for a connection.
     */
    Endpoint remote_;
    /**
     * @brief Queue position assigned when the passive handshake completes.
     */
    uint64_t accept_order_;
    /**
     * @brief Flight retransmission, persist or TIME-WAIT deadline.
     */
    uint64_t deadline_;
    /**
     * @brief Limit for an unowned connection waiting for the peer.
     */
    uint64_t orphan_deadline_;
    /**
     * @brief SND.UNA, first unacknowledged sequence number.
     */
    uint32_t oldest_;
    /**
     * @brief SND.NXT, next transmit sequence number.
     */
    uint32_t next_;
    /**
     * @brief RCV.NXT, first expected remote sequence number.
     */
    uint32_t receive_next_;
    /**
     * @brief Sequence number of the newest send-window update.
     */
    uint32_t window_seq_;
    /**
     * @brief ACK number of the newest send-window update.
     */
    uint32_t window_ack_;
    /**
     * @brief Current unscaled remote receive window.
     */
    uint16_t peer_window_;
    /**
     * @brief Peer-advertised maximum segment size.
     */
    uint16_t peer_mss_;
    /**
     * @brief Ring offset of the oldest buffered byte.
     */
    uint16_t rx_head_;
    /**
     * @brief Buffered receive bytes.
     */
    uint16_t rx_count_;
    /**
     * @brief Remaining unacknowledged transmit bytes.
     */
    uint16_t tx_count_;
    /**
     * @brief Control flags of the one unacknowledged flight.
     */
    uint8_t flight_;
    /**
     * @brief Retransmissions for the current flight.
     */
    uint8_t retries_;
    /**
     * @brief Maximum pending connections for a listener.
     */
    uint8_t backlog_;
    /**
     * @brief Allows rebinding a port held by retired flows.
     */
    bool reuse_;
    /**
     * @brief Whether the blocking connect has returned success.
     */
    bool active_reported_;
    /**
     * @brief True when an application no longer owns the connection.
     */
    bool detached_;
    /**
     * @brief Local receive half was shut down.
     */
    bool rx_shutdown_;
    /**
     * @brief Remote receive stream reached EOF.
     */
    bool peer_fin_;
    /**
     * @brief Local transmit half is set to close.
     */
    bool tx_shutdown_;
    /**
     * @brief FIN has consumed a sequence number.
     */
    bool fin_sent_;
    /**
     * @brief Remote ACK covered the FIN.
     */
    bool fin_acked_;
    /**
     * @brief Negative ABI error in the terminal state.
     */
    int error_;
    /**
     * @brief Bounded receive ring.
     */
    uint8_t rx_[kReceiveBytes];
    /**
     * @brief Copy of the one flight for retransmission.
     */
    uint8_t tx_[kTcpMss];
};

namespace {

using namespace Abi;

constinit TcpStream g_tcp[kStreams]{};
constinit uint32_t  g_sequence     = 0;
constinit uint16_t  g_ephemeral    = 49152;
constinit bool      g_ready        = false;
constinit uint64_t  g_accept_order = 0;

/**
 * @brief Compares TCP serial numbers modulo 2^32 for distances smaller than 2^31.
 * @param first Left sequence number.
 * @param second Right sequence number.
 * @return True when first precedes second.
 */
bool Before(uint32_t first, uint32_t second) noexcept {
    return static_cast<int32_t>(first - second) < 0;
}

/**
 * @brief Tests for a conflicting local port assignment, including retiring connections.
 * @param endpoint Candidate local endpoint.
 * @param reuse Whether both sockets can share a local port while one has an established tuple.
 * @return True if an incompatible local endpoint already exists.
 */
bool InUse(Endpoint endpoint, bool reuse = false) noexcept {
    for (const TcpStream& stream : g_tcp) {
        if (stream.state_ != TcpState::FREE && stream.state_ != TcpState::ENDED &&
            stream.local_.port_ == endpoint.port_ &&
            (stream.local_.address_ == 0 || endpoint.address_ == 0 ||
             stream.local_.address_ == endpoint.address_) &&
            (!reuse || !stream.reuse_ || stream.state_ == TcpState::OPEN ||
             stream.state_ == TcpState::LISTEN)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Allocates the next unoccupied port in the ephemeral range.
 * @return Local port or zero on exhaustion.
 */
uint16_t EphemeralPort() noexcept {
    for (unsigned attempt = 0; attempt <= kStreams; ++attempt) {
        const uint16_t port = g_ephemeral++;
        if (g_ephemeral == 0) {
            g_ephemeral = 49152;
        }
        if (!InUse({0, port})) {
            return port;
        }
    }
    return 0;
}

/**
 * @brief Computes the receive window available to the peer.
 * @param stream Open connection.
 * @return Number of bytes the receive ring can accept.
 */
uint16_t ReceiveWindow(const TcpStream& stream) noexcept {
    return static_cast<uint16_t>(kReceiveBytes - stream.rx_count_);
}

/**
 * @brief Transmits a connection segment using the current receive ACK and window.
 * @param stream Open connection.
 * @param sequence Sequence number on the wire.
 * @param flags TCP control flags.
 * @param bytes Borrowed payload.
 * @param size Payload length.
 * @return Zero on submit or a negative routing error.
 */
int Emit(
    const TcpStream& stream,
    uint32_t         sequence,
    uint8_t          flags,
    const uint8_t*   bytes = nullptr,
    size_t           size  = 0) noexcept {
    return SendTcpSegment(
        {stream.local_,
         stream.remote_,
         sequence,
         (flags & kAck) != 0 ? stream.receive_next_ : 0u,
         ReceiveWindow(stream),
         0,
         flags,
         bytes,
         size});
}

/**
 * @brief Acknowledges data or advertises a changed receive window.
 * @param stream Open connection.
 */
void Acknowledge(const TcpStream& stream) noexcept {
    static_cast<void>(Emit(stream, stream.next_, kAck));
}

/**
 * @brief Frees an unowned stream or preserves its terminal condition for the application.
 * @param stream Connection that has finished.
 * @param error Negative error or zero for normal EOF.
 */
void Finish(TcpStream& stream, int error) noexcept {
    if (stream.detached_ || stream.listener_ != nullptr) {
        stream.state_ = TcpState::FREE;
    } else {
        stream.state_ = TcpState::ENDED;
        stream.error_ = error;
    }
    stream.deadline_        = 0;
    stream.orphan_deadline_ = 0;
    stream.flight_          = 0;
    g_ready                 = true;
}

/**
 * @brief Starts a single reliable SYN, FIN or data flight.
 * @param stream Open connection with no unacknowledged flight.
 * @param flags Control flags, including ACK for data.
 * @param length Payload bytes already copied into the transmit buffer.
 * @return Zero or an unrecoverable route error.
 */
int StartFlight(TcpStream& stream, uint8_t flags, size_t length) noexcept {
    stream.flight_   = flags;
    stream.tx_count_ = static_cast<uint16_t>(length);
    stream.retries_  = 0;
    stream.next_ += length + ((flags & (kSyn | kFin)) != 0 ? 1 : 0);
    stream.deadline_ = CounterNow() + CounterInterval(1);
    const int status = Emit(stream, stream.oldest_, flags, stream.tx_, length);
    if (status < 0 && status != -kAgain) {
        Finish(stream, status);
        return status;
    }
    return 0;
}

/**
 * @brief Initializes the sequence space for a new tuple.
 * @param stream New active or passive connection.
 */
void InitializeSequence(TcpStream& stream) noexcept {
    g_sequence += 65537;
    stream.oldest_ = static_cast<uint32_t>(CounterNow()) + g_sequence;
    stream.next_   = stream.oldest_;
}

/**
 * @brief Starts FIN when outstanding data has been acknowledged.
 * @param stream Established connection.
 */
void MaybeSendFin(TcpStream& stream) noexcept {
    if (stream.state_ == TcpState::ESTABLISHED && stream.tx_shutdown_ && !stream.fin_sent_ &&
        stream.flight_ == 0) {
        if (stream.peer_window_ == 0) {
            if (stream.deadline_ == 0) {
                stream.deadline_ = CounterNow() + CounterInterval(2);
            }
            return;
        }
        stream.fin_sent_ = true;
        static_cast<void>(StartFlight(stream, kFin | kAck, 0));
    }
}

/**
 * @brief Keeps a fully closed connection around to answer duplicate FINs.
 * @param stream Established connection whose two halves may now be closed.
 */
void MaybeRetire(TcpStream& stream) noexcept {
    if (stream.state_ == TcpState::ESTABLISHED && stream.fin_acked_ && stream.peer_fin_) {
        stream.state_           = TcpState::TIME_WAIT;
        stream.deadline_        = CounterNow() + CounterInterval(kTimeWaitSeconds);
        stream.orphan_deadline_ = 0;
        g_ready                 = true;
    }
}

/**
 * @brief Recognizes whether the TCP receive interval overlaps a segment's sequence space.
 * @param stream Connection in a synchronized state.
 * @param segment Parsed incoming header.
 * @return True when the segment or its endpoint lands in the receive window.
 */
bool InWindow(const TcpStream& stream, const TcpSegment& segment) noexcept {
    const uint32_t offset = segment.sequence_ - stream.receive_next_;
    const size_t   size   = segment.length_ + ((segment.flags_ & (kSyn | kFin)) != 0 ? 1 : 0);
    const uint16_t window = ReceiveWindow(stream);
    if (window == 0) {
        return size == 0 && offset == 0;
    }
    return offset < window || (size != 0 && static_cast<uint32_t>(offset + size - 1) < window);
}

/**
 * @brief Applies a valid in-window acknowledgment and updates the send window ordering.
 * @param stream Synchronized TCP connection.
 * @param segment Parsed segment with its ACK bit set.
 */
void UpdateAck(TcpStream& stream, const TcpSegment& segment) noexcept {
    const uint32_t ack = segment.acknowledgment_;
    if (!Before(ack, stream.oldest_) &&
        (Before(stream.window_seq_, segment.sequence_) ||
         (stream.window_seq_ == segment.sequence_ && !Before(ack, stream.window_ack_)))) {
        const bool unblocked = stream.peer_window_ == 0 && segment.window_ != 0;
        stream.window_seq_   = segment.sequence_;
        stream.window_ack_   = ack;
        stream.peer_window_  = segment.window_;
        if (unblocked) {
            if (stream.flight_ == 0) {
                stream.deadline_ = 0;
            }
            g_ready = true;
        }
    }
    if (!Before(stream.oldest_, ack)) {
        return;
    }
    if (ack == stream.next_) {
        stream.fin_acked_ |= (stream.flight_ & kFin) != 0;
        stream.flight_   = 0;
        stream.tx_count_ = 0;
        stream.deadline_ = 0;
        g_ready          = true;
    } else {
        // A data flight can be acknowledged in pieces. Retain only its unacknowledged suffix.
        const size_t consumed = ack - stream.oldest_;
        for (size_t byte = consumed; byte < stream.tx_count_; ++byte) {
            stream.tx_[byte - consumed] = stream.tx_[byte];
        }
        stream.tx_count_ -= consumed;
        stream.retries_  = 0;
        stream.deadline_ = CounterNow() + CounterInterval(1);
    }
    stream.oldest_ = ack;
}

/**
 * @brief Accepts the in-order prefix of a segment within the advertised receive window.
 * @param stream Connected stream.
 * @param segment Incoming segment with a validated ACK.
 */
void ReceiveBytes(TcpStream& stream, const TcpSegment& segment) noexcept {
    const uint32_t skipped = stream.receive_next_ - segment.sequence_;
    const bool     fin     = (segment.flags_ & kFin) != 0;
    if (stream.peer_fin_ || skipped > segment.length_ || (segment.length_ == 0 && !fin)) {
        return;
    }

    const size_t   available = segment.length_ - skipped;
    const uint16_t window    = ReceiveWindow(stream);
    const size_t   count     = available < window ? available : window;
    if (!stream.rx_shutdown_) {
        for (size_t index = 0; index < count; ++index) {
            stream.rx_[(stream.rx_head_ + stream.rx_count_ + index) % kReceiveBytes] =
                segment.payload_[skipped + index];
        }
        stream.rx_count_ += count;
    }
    stream.receive_next_ += count;
    g_ready |= count != 0;
    if (fin && count == available && count < window) {
        stream.peer_fin_ = true;
        ++stream.receive_next_;
        g_ready = true;
    }
}

/**
 * @brief Handles an established flow after handshake completion.
 * @param stream Current connection.
 * @param segment Received segment.
 */
void ReceiveEstablished(TcpStream& stream, const TcpSegment& segment) noexcept {
    if (!InWindow(stream, segment)) {
        if ((segment.flags_ & kRst) == 0) {
            Acknowledge(stream);
        }
        return;
    }
    if ((segment.flags_ & kRst) != 0) {
        if (segment.sequence_ == stream.receive_next_) {
            Finish(stream, -kConnectionReset);
        } else {
            Acknowledge(stream);
        }
        return;
    }
    if ((segment.flags_ & kSyn) != 0 || (segment.flags_ & kAck) == 0 ||
        Before(stream.next_, segment.acknowledgment_)) {
        Acknowledge(stream);
        return;
    }
    UpdateAck(stream, segment);
    if (segment.length_ != 0 || (segment.flags_ & kFin) != 0) {
        ReceiveBytes(stream, segment);
        Acknowledge(stream);
    }
    MaybeSendFin(stream);
    MaybeRetire(stream);
}

/**
 * @brief Resets an unopened tuple using the incoming segment's sequence semantics.
 * @param segment Received segment that had no destination stream.
 */
void ResetPeer(const TcpSegment& segment) noexcept {
    if ((segment.flags_ & kRst) != 0) {
        return;
    }
    const bool     ack = (segment.flags_ & kAck) != 0;
    const uint32_t response =
        segment.sequence_ + segment.length_ + ((segment.flags_ & (kSyn | kFin)) != 0 ? 1 : 0);
    static_cast<void>(SendTcpSegment(
        {segment.destination_,
         segment.source_,
         ack ? segment.acknowledgment_ : 0,
         ack ? 0 : response,
         0,
         0,
         static_cast<uint8_t>(ack ? kRst : kRst | kAck),
         nullptr,
         0}));
}

/**
 * @brief Completes an active three-way handshake or records a refused connection.
 * @param stream Active opening connection.
 * @param segment Reply matching the selected tuple.
 */
void ReceiveSynSent(TcpStream& stream, const TcpSegment& segment) noexcept {
    if ((segment.flags_ & kAck) == 0) {
        return;
    }
    if (segment.acknowledgment_ != stream.next_) {
        ResetPeer(segment);
        return;
    }
    if ((segment.flags_ & kRst) != 0) {
        Finish(stream, -kConnectionRefused);
        return;
    }
    if ((segment.flags_ & kSyn) == 0) {
        return;
    }
    stream.peer_mss_     = segment.mss_ == 0 ? 536 : segment.mss_;
    stream.receive_next_ = segment.sequence_ + 1;
    stream.state_        = TcpState::ESTABLISHED;
    stream.window_seq_   = segment.sequence_;
    stream.window_ack_   = segment.acknowledgment_;
    UpdateAck(stream, segment);
    Acknowledge(stream);
}

/**
 * @brief Completes a passive handshake and validates its first data segment.
 * @param stream Child in the listener backlog.
 * @param segment Reply matching the selected tuple.
 */
void ReceiveSynAcked(TcpStream& stream, const TcpSegment& segment) noexcept {
    if ((segment.flags_ & kSyn) != 0 && (segment.flags_ & kAck) == 0 &&
        segment.sequence_ + 1 == stream.receive_next_) {
        static_cast<void>(Emit(stream, stream.oldest_, kSyn | kAck));
        return;
    }
    if ((segment.flags_ & kRst) != 0 && segment.sequence_ == stream.receive_next_) {
        Finish(stream, -kConnectionReset);
        return;
    }
    if (!InWindow(stream, segment) || (segment.flags_ & kAck) == 0 ||
        segment.acknowledgment_ != stream.next_ || (segment.flags_ & (kRst | kSyn)) != 0) {
        return;
    }
    stream.state_        = TcpState::ESTABLISHED;
    stream.window_seq_   = segment.sequence_;
    stream.window_ack_   = segment.acknowledgment_;
    stream.accept_order_ = ++g_accept_order;
    ReceiveEstablished(stream, segment);
}

/**
 * @brief Creates a passive child if the listener has room in its pending queue.
 * @param listener Matching listening endpoint.
 * @param segment Incoming SYN.
 */
void AcceptSyn(TcpStream& listener, const TcpSegment& segment) noexcept {
    if ((segment.flags_ & (kSyn | kAck | kRst)) != kSyn) {
        ResetPeer(segment);
        return;
    }
    unsigned pending = 0;
    for (const TcpStream& stream : g_tcp) {
        pending += stream.state_ != TcpState::FREE && stream.listener_ == &listener;
    }
    if (pending >= listener.backlog_) {
        return;
    }

    TcpStream* child = OpenTcp();
    if (child == nullptr) {
        return;
    }
    child->state_        = TcpState::SYN_RECEIVED;
    child->listener_     = &listener;
    child->reuse_        = listener.reuse_;
    child->local_        = segment.destination_;
    child->remote_       = segment.source_;
    child->receive_next_ = segment.sequence_ + 1;
    child->peer_window_  = segment.window_;
    child->peer_mss_     = segment.mss_ == 0 ? 536 : segment.mss_;
    InitializeSequence(*child);
    static_cast<void>(StartFlight(*child, kSyn | kAck, 0));
}

/**
 * @brief Services a due retransmission, persist probe or close deadline.
 * @param stream TCP control block.
 * @param now Current physical counter ticks.
 */
void Tick(TcpStream& stream, uint64_t now) noexcept {
    if (stream.orphan_deadline_ != 0 && stream.orphan_deadline_ <= now) {
        Finish(stream, 0);
        return;
    }
    if (stream.deadline_ == 0 || stream.deadline_ > now) {
        return;
    }
    if (stream.state_ == TcpState::TIME_WAIT) {
        Finish(stream, 0);
        return;
    }
    if (stream.flight_ == 0) {
        // An ACK just outside the peer's window prompts another window advertisement.
        static_cast<void>(Emit(stream, stream.oldest_ - 1, kAck));
        stream.deadline_ = now + CounterInterval(2);
        return;
    }
    const unsigned limit = (stream.flight_ & kSyn) != 0 ? kSynRetries : kDataRetries;
    if (stream.retries_ == limit) {
        Finish(stream, -kTimedOut);
        return;
    }
    static_cast<void>(Emit(stream, stream.oldest_, stream.flight_, stream.tx_, stream.tx_count_));
    ++stream.retries_;
    stream.deadline_ = now + CounterInterval(1u << stream.retries_);
}

/**
 * @brief Finds the first matching connection, excluding unconnected and expired handles.
 * @param segment Incoming segment.
 * @return Matching live tuple or null.
 */
TcpStream* FindConnection(const TcpSegment& segment) noexcept {
    for (TcpStream& stream : g_tcp) {
        if (stream.state_ != TcpState::FREE && stream.state_ != TcpState::OPEN &&
            stream.state_ != TcpState::LISTEN && stream.state_ != TcpState::ENDED &&
            SameEndpoint(stream.local_, segment.destination_) &&
            SameEndpoint(stream.remote_, segment.source_)) {
            return &stream;
        }
    }
    return nullptr;
}

}  // namespace

/**
 * @brief Allocates an unconnected stream with clear protocol state.
 * @return Owned stream or null when the table is full.
 */
TcpStream* OpenTcp() noexcept {
    for (TcpStream& stream : g_tcp) {
        if (stream.state_ == TcpState::FREE) {
            stream        = {};
            stream.state_ = TcpState::OPEN;
            return &stream;
        }
    }
    return nullptr;
}

/**
 * @brief Reserves a local endpoint for a closed stream.
 * @param stream Caller-owned stream.
 * @param endpoint Desired local address and port.
 * @return Zero or a negative ABI error.
 */
int BindTcp(TcpStream& stream, Endpoint endpoint) noexcept {
    if (stream.state_ != TcpState::OPEN || stream.local_.port_ != 0) {
        return -kInvalid;
    }
    if (!IsBindable(endpoint.address_)) {
        return -kAddressUnavailable;
    }
    if (endpoint.port_ == 0) {
        endpoint.port_ = EphemeralPort();
    }
    if (endpoint.port_ == 0 || InUse(endpoint, stream.reuse_)) {
        return -kAddressInUse;
    }
    stream.local_ = endpoint;
    return 0;
}

/**
 * @brief Allows compatible rebinding after an earlier listener has closed.
 * @param stream Caller-owned socket.
 * @param enabled Requested reuse policy.
 */
void SetTcpReuseAddress(TcpStream& stream, bool enabled) noexcept {
    stream.reuse_ = enabled;
}

/**
 * @brief Starts listening on a local TCP endpoint.
 * @param stream Caller-owned stream.
 * @param backlog Requested pending child count.
 * @return Zero or a negative ABI error.
 */
int ListenTcp(TcpStream& stream, int backlog) noexcept {
    if (stream.state_ != TcpState::OPEN && stream.state_ != TcpState::LISTEN) {
        return -kInvalid;
    }
    if (stream.local_.port_ == 0) {
        const int status = BindTcp(stream, {});
        if (status < 0) {
            return status;
        }
    }
    stream.backlog_ = static_cast<uint8_t>(
        backlog <= 0
            ? 1
            : (backlog < static_cast<int>(kStreams) ? backlog : static_cast<int>(kStreams - 1)));
    stream.state_ = TcpState::LISTEN;
    return 0;
}

/**
 * @brief Returns a ready child without advancing the accept queue.
 * @param listener Listening endpoint.
 * @param child Out parameter receiving a ready child on success.
 * @return Zero, EAGAIN, or a negative ABI error.
 */
int PeekTcpAccept(TcpStream& listener, TcpStream*& child) noexcept {
    if (listener.state_ != TcpState::LISTEN) {
        return -kInvalid;
    }
    child = nullptr;
    for (TcpStream& stream : g_tcp) {
        if (stream.listener_ == &listener && stream.state_ == TcpState::ESTABLISHED &&
            (child == nullptr || stream.accept_order_ < child->accept_order_)) {
            child = &stream;
        }
    }
    return child != nullptr ? 0 : -kAgain;
}

/**
 * @brief Transfers a ready child from the listener to its accepted descriptor.
 * @param child Ready pending connection.
 */
void AdoptTcp(TcpStream& child) noexcept {
    child.listener_        = nullptr;
    child.active_reported_ = true;
}

/**
 * @brief Starts an active open or completes the blocked connect after a response.
 * @param stream Caller-owned descriptor state.
 * @param remote Remote tuple.
 * @param nonblocking True when the caller will wait for completion separately.
 * @return Zero or a negative status. EINPROGRESS and EALREADY indicate a pending handshake.
 */
int ConnectTcp(TcpStream& stream, Endpoint remote, bool nonblocking) noexcept {
    switch (stream.state_) {
    case TcpState::SYN_SENT:
        return nonblocking || !SameEndpoint(stream.remote_, remote) ? -kAlready : -kInProgress;
    case TcpState::ESTABLISHED:
        if (!stream.active_reported_ && SameEndpoint(stream.remote_, remote)) {
            stream.active_reported_ = true;
            return 0;
        }
        return -kIsConnected;
    case TcpState::ENDED: {
        const int result = stream.error_ != 0 ? stream.error_ : -kNotConnected;
        stream.error_    = 0;
        return result;
    }
    case TcpState::OPEN: break;
    default:             return -kInvalid;
    }
    if (remote.port_ == 0 || remote.address_ == 0 || (remote.address_ >> 28) >= 0xe) {
        return -kInvalid;
    }
    const uint32_t source = remote.address_ == kLoopbackIpv4 ? kLoopbackIpv4 : kGuestIpv4;
    if (stream.local_.address_ != 0 && stream.local_.address_ != source) {
        return -kNetworkUnreachable;
    }
    if (stream.local_.port_ == 0) {
        const int status = BindTcp(stream, {source, 0});
        if (status != 0) {
            return status;
        }
    }
    stream.local_.address_  = source;
    stream.remote_          = remote;
    stream.state_           = TcpState::SYN_SENT;
    stream.active_reported_ = nonblocking;
    InitializeSequence(stream);
    const int status = StartFlight(stream, kSyn, 0);
    return status == 0 ? -kInProgress : status;
}

/**
 * @brief Returns the stream's remote IPv4 address and port.
 * @param stream Connection to inspect.
 * @return Peer tuple.
 */
Endpoint GetTcpPeer(const TcpStream& stream) noexcept {
    return stream.remote_;
}

/**
 * @brief Reads the local transport address.
 * @param stream TCP description.
 * @return Local endpoint.
 */
Endpoint GetTcpLocal(const TcpStream& stream) noexcept {
    return stream.local_;
}

/**
 * @brief Checks that getpeername can report a connected address.
 * @param stream TCP description.
 * @return True if the handshake established a live or closing connection.
 */
bool HasTcpPeer(const TcpStream& stream) noexcept {
    return stream.state_ == TcpState::ESTABLISHED || stream.state_ == TcpState::TIME_WAIT;
}

/**
 * @brief Reads the positive errno pending on the socket.
 * @param stream TCP description.
 * @return Pending error, or zero.
 */
int PendingTcpError(const TcpStream& stream) noexcept {
    return -stream.error_;
}

/**
 * @brief Clears the socket error after a successful SO_ERROR read.
 * @param stream TCP description.
 */
void ClearTcpError(TcpStream& stream) noexcept {
    stream.error_ = 0;
}

/**
 * @brief Reports the socket address reuse option.
 * @param stream TCP description.
 * @return Whether the application enabled SO_REUSEADDR.
 */
bool TcpReuseAddress(const TcpStream& stream) noexcept {
    return stream.reuse_;
}

/**
 * @brief Calculates the amount that fits the one-flight transmit budget and peer window.
 * @param stream Owned stream.
 * @param requested Requested send length.
 * @return Sendable bytes or a negative error.
 */
int TcpSendSpace(TcpStream& stream, size_t requested) noexcept {
    if (stream.error_ != 0) {
        return stream.error_;
    }
    if (stream.tx_shutdown_ || stream.state_ == TcpState::TIME_WAIT) {
        return -kBrokenPipe;
    }
    if (stream.state_ != TcpState::ESTABLISHED) {
        return -kNotConnected;
    }
    if (requested == 0) {
        return 0;
    }
    if (stream.flight_ != 0) {
        return -kAgain;
    }
    if (stream.peer_window_ == 0) {
        if (stream.deadline_ == 0) {
            stream.deadline_ = CounterNow() + CounterInterval(2);
        }
        return -kAgain;
    }
    const size_t mss  = stream.peer_mss_ < kTcpMss ? stream.peer_mss_ : kTcpMss;
    const size_t room = stream.peer_window_ < mss ? stream.peer_window_ : mss;
    return static_cast<int>(requested < room ? requested : room);
}

/**
 * @brief Retains a copy of application bytes until acknowledged.
 * @param stream Connected stream.
 * @param bytes Borrowed payload.
 * @param size Size admitted by TcpSendSpace().
 */
void WriteTcp(TcpStream& stream, const uint8_t* bytes, size_t size) noexcept {
    for (size_t index = 0; index < size; ++index) {
        stream.tx_[index] = bytes[index];
    }
    static_cast<void>(StartFlight(stream, kAck | kPsh, size));
}

/**
 * @brief Reports the bytes available, an orderly EOF, or the appropriate error.
 * @param stream Owned stream.
 * @param requested User buffer length.
 * @return Number of readable bytes or negative status.
 */
int TcpReceiveSize(const TcpStream& stream, size_t requested) noexcept {
    if (stream.rx_count_ != 0) {
        return static_cast<int>(requested < stream.rx_count_ ? requested : stream.rx_count_);
    }
    if (stream.error_ != 0) {
        return stream.error_;
    }
    if (stream.peer_fin_ || stream.rx_shutdown_ || stream.state_ == TcpState::TIME_WAIT ||
        stream.state_ == TcpState::ENDED) {
        return 0;
    }
    if (stream.state_ != TcpState::ESTABLISHED) {
        return -kNotConnected;
    }
    return requested == 0 ? 0 : -kAgain;
}

/**
 * @brief Drains contiguous stream bytes from its receive ring.
 * @param stream Connected stream.
 * @param bytes Writable destination.
 * @param size Number admitted by TcpReceiveSize().
 */
void ReadTcp(TcpStream& stream, uint8_t* bytes, size_t size) noexcept {
    for (size_t index = 0; index < size; ++index) {
        bytes[index] = stream.rx_[(stream.rx_head_ + index) % kReceiveBytes];
    }
    stream.rx_head_ = (stream.rx_head_ + size) % kReceiveBytes;
    stream.rx_count_ -= size;
    if (stream.state_ == TcpState::ESTABLISHED) {
        Acknowledge(stream);
    }
}

/**
 * @brief Closes the requested direction while leaving the other half usable.
 * @param stream Connected stream.
 * @param how POSIX shutdown direction.
 * @return Zero or a negative ABI error.
 */
int ShutdownTcp(TcpStream& stream, unsigned how) noexcept {
    if (how > 2) {
        return -kInvalid;
    }
    if (stream.state_ != TcpState::ESTABLISHED && stream.state_ != TcpState::TIME_WAIT) {
        return -kNotConnected;
    }
    if (how != 1) {
        stream.rx_shutdown_ = true;
        stream.rx_count_    = 0;
        if (stream.state_ == TcpState::ESTABLISHED) {
            Acknowledge(stream);
        }
    }
    if (how != 0) {
        stream.tx_shutdown_ = true;
        MaybeSendFin(stream);
    }
    g_ready = true;
    return 0;
}

/**
 * @brief Releases an owned stream with a background close when a handshake has completed.
 * @param stream Connection or listener whose last descriptor is closing.
 */
void CloseTcp(TcpStream& stream) noexcept {
    if (stream.state_ == TcpState::LISTEN) {
        for (TcpStream& child : g_tcp) {
            if (child.state_ != TcpState::FREE && child.listener_ == &stream) {
                static_cast<void>(Emit(child, child.next_, kRst | kAck));
                child.state_ = TcpState::FREE;
            }
        }
    }
    if (stream.state_ == TcpState::ESTABLISHED || stream.state_ == TcpState::TIME_WAIT) {
        stream.detached_ = true;
        if (stream.state_ == TcpState::ESTABLISHED) {
            stream.orphan_deadline_ = CounterNow() + CounterInterval(kTimeWaitSeconds);
        }
        static_cast<void>(ShutdownTcp(stream, 2));
    } else {
        stream.state_ = TcpState::FREE;
    }
}

/**
 * @brief Demultiplexes validated segments into listeners or exact connection tuples.
 * @param source IPv4 sender address.
 * @param destination IPv4 destination address.
 * @param packet TCP header and payload.
 * @param size Packet length excluding the IP header.
 */
void ReceiveTcp(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* packet,
    size_t         size) noexcept {
    TcpSegment segment{};
    if (!DecodeTcpSegment(source, destination, packet, size, segment)) {
        return;
    }
    if (TcpStream* stream = FindConnection(segment); stream != nullptr) {
        switch (stream->state_) {
        case TcpState::SYN_SENT:     ReceiveSynSent(*stream, segment); break;
        case TcpState::SYN_RECEIVED: ReceiveSynAcked(*stream, segment); break;
        case TcpState::ESTABLISHED:  ReceiveEstablished(*stream, segment); break;
        case TcpState::TIME_WAIT:
            if ((segment.flags_ & kFin) != 0 &&
                segment.sequence_ + segment.length_ + 1 == stream->receive_next_) {
                Acknowledge(*stream);
                stream->deadline_ = CounterNow() + CounterInterval(kTimeWaitSeconds);
            }
            break;
        default: break;
        }
        return;
    }
    for (TcpStream& listener : g_tcp) {
        if (listener.state_ == TcpState::LISTEN &&
            listener.local_.port_ == segment.destination_.port_ &&
            (listener.local_.address_ == 0 ||
             listener.local_.address_ == segment.destination_.address_)) {
            AcceptSyn(listener, segment);
            return;
        }
    }
    ResetPeer(segment);
}

/**
 * @brief Services retransmissions and installs the earliest remaining protocol deadline.
 * @return True when a previously blocked socket may now make progress.
 */
bool PollTcp() noexcept {
    const uint64_t now  = CounterNow();
    uint64_t       next = 0;
    for (TcpStream& stream : g_tcp) {
        if (stream.state_ == TcpState::FREE || stream.state_ == TcpState::ENDED) {
            continue;
        }
        Tick(stream, now);
        if (stream.deadline_ != 0 && (next == 0 || stream.deadline_ < next)) {
            next = stream.deadline_;
        }
        if (stream.orphan_deadline_ != 0 && (next == 0 || stream.orphan_deadline_ < next)) {
            next = stream.orphan_deadline_;
        }
    }
    SetNetworkDeadline(next);
    const bool ready = g_ready;
    g_ready          = false;
    return ready;
}

/**
 * @brief Inspects backlog, stream windows, EOF and transport errors.
 * @param stream Valid TCP stream.
 * @param requested Read/write bits the caller is interested in.
 * @return Readiness bits without consuming accepted connections or data.
 */
uint16_t TcpEvents(TcpStream& stream, uint16_t requested) noexcept {
    if (stream.state_ == TcpState::LISTEN) {
        TcpStream* child;
        return PeekTcpAccept(stream, child) == 0 ? kPollReadMask : 0;
    }

    uint16_t events = stream.error_ != 0 ? kPollError : 0;
    if (stream.rx_count_ != 0 || stream.peer_fin_ || stream.rx_shutdown_) {
        events |= kPollReadMask;
    }
    if (stream.peer_fin_ || stream.rx_shutdown_) {
        events |= kPollPeerClosed;
    }
    switch (stream.state_) {
    case TcpState::ESTABLISHED:
        if ((requested & kPollWriteMask) != 0 &&
            (stream.tx_shutdown_ || TcpSendSpace(stream, 1) > 0)) {
            events |= kPollWriteMask;
        }
        break;
    case TcpState::ENDED:
    case TcpState::TIME_WAIT: events |= kPollReadMask | kPollWriteMask | kPollHangup; break;
    default:                  break;
    }
    return events;
}

}  // namespace XOS::MiniOS::Detail
