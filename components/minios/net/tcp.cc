/**
 * @file tcp.cc
 * @brief TCP connection state, sliding windows, stream reassembly and NewReno loss recovery.
 */

#include "net/tcp.h"

#include "net/ipv6.h"

#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "kernel/frame-allocator.h"
#include "net/tcp-segment.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr unsigned kPortBuckets       = 256;
constexpr size_t   kReceiveBytes      = 4096;
constexpr size_t   kTransmitBytes     = 8192;
constexpr unsigned kSynRetries        = 4;
constexpr unsigned kDataRetries       = 6;
constexpr unsigned kTimeWaitSeconds   = 60;
constexpr unsigned kMaximumRtoSeconds = 60;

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
     * @brief Retransmission interval in counter ticks, or zero for the initial default.
     */
    uint64_t rto_;

    /**
     * @brief Smoothed round-trip time in counter ticks.
     */
    uint64_t rtt_average_;

    /**
     * @brief Smoothed absolute deviation in round-trip time.
     */
    uint64_t rtt_variation_;

    /**
     * @brief Counter value at which the current sample's segment was sent, or zero.
     */
    uint64_t rtt_started_;

    /**
     * @brief ACK value that completes the current round-trip measurement.
     */
    uint32_t rtt_end_;

    /**
     * @brief First byte after the window of data outstanding at the last loss.
     */
    uint32_t recovery_end_;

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
     * @brief Ring index of the first unacknowledged or queued transmit byte.
     */
    uint16_t tx_head_;

    /**
     * @brief Total of unacknowledged and unsent transmit bytes.
     */
    uint16_t tx_count_;

    /**
     * @brief Congestion window in bytes.
     */
    uint16_t congestion_window_;

    /**
     * @brief Slow-start threshold in bytes.
     */
    uint16_t slow_start_threshold_;

    /**
     * @brief Consecutive duplicate ACKs received while data is in flight.
     */
    uint8_t duplicate_acks_;

    /**
     * @brief Whether a partial ACK has already restarted the recovery timer.
     */
    bool recovery_partial_;

    /**
     * @brief SYN or FIN currently awaiting acknowledgment, with its wire flags.
     */
    uint8_t flight_;

    /**
     * @brief Retransmissions for the current flight.
     */
    uint8_t retries_;

    /**
     * @brief Exponent for zero-window probe backoff, independent of retransmission retries.
     */
    uint8_t persist_shift_;

    /**
     * @brief Maximum pending connections for a listener.
     */
    unsigned backlog_;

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
     * @brief Whether a FIN is waiting for earlier bytes.
     */
    bool fin_pending_;

    /**
     * @brief Sequence number of the pending FIN.
     */
    uint32_t receive_fin_;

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
    uint8_t* rx_;

    /**
     * @brief Marks received positions in the ring beyond the contiguous prefix.
     */
    uint8_t rx_present_[kReceiveBytes / 8];

    /**
     * @brief Send ring, retained until acknowledged.
     */
    uint8_t* tx_[kTransmitBytes / kPageSize];

    /**
     * @brief Membership in the protocol timer list and local port index.
     */
    TcpStream* active_;

    /**
     * @brief Link referencing this stream in the active list.
     */
    TcpStream** active_link_;

    /**
     * @brief Next stream in the local port bucket.
     */
    TcpStream* port_next_;

    /**
     * @brief Link referencing this stream in the port bucket.
     */
    TcpStream** port_link_;

    /**
     * @brief Indexes the transmit ring without requiring physically contiguous pages.
     * @param index Byte offset from the start of the ring, with wraparound.
     * @return Mutable byte in the allocated transmit page.
     */
    uint8_t& Tx(size_t index) const noexcept {
        index %= kTransmitBytes;
        return tx_[index / kPageSize][index % kPageSize];
    }
};

namespace {

using namespace Abi;

static_assert(kReceiveBytes == kPageSize && kTransmitBytes == 2 * kPageSize);
constinit KernelObjectPool<TcpStream> g_streams;
constinit TcpStream*                  g_tcp{};
constinit TcpStream*                  g_ports[kPortBuckets]{};

/**
 * @brief Publishes a bound socket or a passive child under its immutable local port.
 * @param stream Bound control block without index membership.
 */
void IndexStream(TcpStream& stream) noexcept {
    auto& bucket      = g_ports[stream.local_.port_ % kPortBuckets];
    stream.port_next_ = bucket;
    stream.port_link_ = &bucket;
    if (bucket) {
        bucket->port_link_ = &stream.port_next_;
    }
    bucket = &stream;
}

/**
 * @brief Drops data pages on a failed handshake allocation or final transport retirement.
 * @param stream Control block owning zero or more pages.
 */
void FreeBuffers(TcpStream& stream) noexcept {
    for (auto& page : stream.tx_) {
        if (page) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(page));
            page = nullptr;
        }
    }
    if (stream.rx_) {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(stream.rx_));
        stream.rx_ = nullptr;
    }
}

/**
 * @brief Allocates payload pages only when a connection enters the handshake.
 * @param stream Unconnected socket or new passive child.
 * @return True if both ring buffers are available.
 */
bool PrepareBuffers(TcpStream& stream) noexcept {
    stream.rx_ = reinterpret_cast<uint8_t*>(ClaimKernelFrame());
    if (!stream.rx_) {
        return false;
    }
    for (auto& page : stream.tx_) {
        page = reinterpret_cast<uint8_t*>(ClaimKernelFrame());
        if (!page) {
            FreeBuffers(stream);
            return false;
        }
    }
    return true;
}

/**
 * @brief Removes a stream after all callers and background protocol work release it.
 * @param stream Unowned stream outside a receive callback.
 */
void Retire(TcpStream& stream) noexcept {
    if (stream.port_link_) {
        *stream.port_link_ = stream.port_next_;
        if (stream.port_next_) {
            stream.port_next_->port_link_ = stream.port_link_;
        }
    }
    *stream.active_link_ = stream.active_;
    if (stream.active_) {
        stream.active_->active_link_ = stream.active_link_;
    }
    FreeBuffers(stream);
    g_streams.Destroy(stream);
}

constinit bool     g_active       = false;
constinit uint32_t g_sequence     = 0;
constinit uint16_t g_ephemeral    = 49152;
constinit bool     g_ready        = false;
constinit uint64_t g_accept_order = 0;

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
    for (auto* it = g_ports[endpoint.port_ % kPortBuckets]; it; it = it->port_next_) {
        auto& stream = *it;
        if (stream.state_ != TcpState::FREE && stream.state_ != TcpState::ENDED &&
            stream.local_.ipv6_ == endpoint.ipv6_ && stream.local_.port_ == endpoint.port_ &&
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
uint16_t EphemeralPort(bool ipv6) noexcept {
    for (unsigned attempt = 0; attempt < 65536 - 49152; ++attempt) {
        const uint16_t port = g_ephemeral++;
        if (g_ephemeral == 0) {
            g_ephemeral = 49152;
        }
        if (!InUse({0, port, ipv6})) {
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
 * @brief Returns the current interval including any timeout backoff.
 * @param stream Live connection.
 * @return Retransmission timeout in counter ticks.
 */
uint64_t RetransmitInterval(const TcpStream& stream) noexcept {
    return stream.rto_ == 0 ? CounterInterval(1) : stream.rto_;
}

/**
 * @brief Tracks at most one RTT sample at a time.
 * @param stream Live connection.
 * @param end First sequence number after the transmitted segment.
 * @param now Time at which that segment was submitted.
 */
void StartRttSample(TcpStream& stream, uint32_t end, uint64_t now) noexcept {
    if (stream.rtt_started_ == 0 && stream.duplicate_acks_ < 3 && stream.retries_ == 0) {
        stream.rtt_started_ = now;
        stream.rtt_end_     = end;
    }
}

/**
 * @brief Updates the smoothed RTT, variation and retransmit interval per RFC 6298.
 * @param stream Live connection with at most one unambiguous sample.
 * @param ack Latest cumulative acknowledgment.
 * @param now Time at which the acknowledgment arrived.
 */
void UpdateRtt(TcpStream& stream, uint32_t ack, uint64_t now) noexcept {
    if (stream.rtt_started_ == 0 || Before(ack, stream.rtt_end_)) {
        return;
    }

    const uint64_t maximum  = CounterInterval(kMaximumRtoSeconds);
    const uint64_t measured = now - stream.rtt_started_;
    const uint64_t sample   = measured == 0 ? 1 : measured < maximum ? measured : maximum;
    stream.rtt_started_     = 0;
    if (stream.rtt_average_ == 0) {
        stream.rtt_average_   = sample;
        stream.rtt_variation_ = sample / 2;
    } else {
        const uint64_t average    = stream.rtt_average_;
        const uint64_t difference = average < sample ? sample - average : average - sample;
        stream.rtt_variation_     = (3 * stream.rtt_variation_ + difference) / 4;
        stream.rtt_average_       = (7 * average + sample) / 8;
    }
    const uint64_t deviation = 4 * stream.rtt_variation_;
    const uint64_t interval  = stream.rtt_average_ + (deviation == 0 ? 1 : deviation);
    const uint64_t minimum   = CounterInterval(1);
    stream.rto_ = interval < minimum ? minimum : interval < maximum ? interval : maximum;
}

/**
 * @brief Starts a reliable SYN or FIN when no payload is in flight.
 * @param stream Connection undergoing handshake or shutdown.
 * @param flags SYN or FIN and any accompanying ACK.
 * @return Zero or an unrecoverable route error.
 */
int StartFlight(TcpStream& stream, uint8_t flags) noexcept {
    stream.flight_  = flags;
    stream.retries_ = 0;
    ++stream.next_;
    const uint64_t now = CounterNow();
    stream.deadline_   = now + RetransmitInterval(stream);
    const int status   = Emit(stream, stream.oldest_, flags);
    if (status == 0) {
        StartRttSample(stream, stream.next_, now);
    }
    if (status < 0 && status != -kAgain) {
        Finish(stream, status);
        return status;
    }

    return 0;
}

/**
 * @brief Finds the negotiated segment size with the local MTU applied.
 * @param stream Established connection.
 * @return Maximum TCP payload.
 */
size_t SendMss(const TcpStream& stream) noexcept {
    const auto limit = stream.local_.ipv6_ ? 1440 : kTcpMss;
    return stream.peer_mss_ < limit ? stream.peer_mss_ : limit;
}

/**
 * @brief Initializes congestion control after learning the peer MSS.
 * @param stream New connection.
 */
void InitializeCongestion(TcpStream& stream) noexcept {
    const size_t mss = SendMss(stream);

    /*
     * At our MSS, RFC 6928 permits ten segments. The ring can impose a lower limit.
     */
    const size_t window          = 10 * mss;
    stream.congestion_window_    = window < kTransmitBytes ? window : kTransmitBytes;
    stream.slow_start_threshold_ = kTransmitBytes;
}

/**
 * @brief Limits the send burst to the advertised sequence window.
 * @param stream Established connection.
 * @return Distance to the peer's right window edge, or zero if the edge is reached.
 */
size_t PeerRoom(const TcpStream& stream) noexcept {
    const uint32_t edge = stream.window_ack_ + stream.peer_window_;
    return Before(stream.next_, edge) ? edge - stream.next_ : 0;
}

/**
 * @brief Sends a segment from the circular transmit queue.
 * @param stream Established connection.
 * @param offset Byte offset relative to the first unacknowledged byte.
 * @param size Number of bytes to send.
 * @return Zero on submission or a negative transport error.
 */
int SendBytes(const TcpStream& stream, size_t offset, size_t size) noexcept {
    uint8_t packet[kTcpMss];
    for (size_t index = 0; index < size; ++index) {
        packet[index] = stream.Tx(stream.tx_head_ + offset + index);
    }
    return Emit(stream, stream.oldest_ + offset, kAck | kPsh, packet, size);
}

/**
 * @brief Sends queued data while both the receiver and congestion windows allow it.
 * @param stream Established connection with an optional backlog.
 */
void FlushSend(TcpStream& stream) noexcept {
    if (stream.state_ != TcpState::ESTABLISHED || stream.flight_ != 0) {
        return;
    }
    size_t in_flight = stream.next_ - stream.oldest_;
    while (in_flight < stream.tx_count_ && in_flight < stream.congestion_window_) {
        const size_t peer_room = PeerRoom(stream);
        if (peer_room == 0) {
            break;
        }
        size_t       size            = stream.tx_count_ - in_flight;
        const size_t congestion_room = stream.congestion_window_ - in_flight;
        const size_t mss             = SendMss(stream);
        size                         = size < mss ? size : mss;
        size                         = size < congestion_room ? size : congestion_room;
        size                         = size < peer_room ? size : peer_room;
        const int status             = SendBytes(stream, in_flight, size);
        if (status < 0) {
            if (status != -kAgain) {
                Finish(stream, status);
                return;
            }
            break;
        }

        const uint64_t now = CounterNow();
        stream.next_ += size;
        StartRttSample(stream, stream.next_, now);
        if (in_flight == 0) {
            stream.deadline_ = now + RetransmitInterval(stream);
        }
        in_flight += size;
    }
    if (in_flight == 0 && stream.tx_count_ != 0 && stream.deadline_ == 0) {
        /*
         * Retry a submission that could not reach the NIC, or probe a closed window.
         */
        stream.deadline_ = CounterNow() + (PeerRoom(stream) == 0 ? RetransmitInterval(stream)
                                                                 : CounterInterval(1));
    }
}

/**
 * @brief Initializes the sequence space for a new tuple.
 * @param stream New active or passive connection.
 */
void InitializeSequence(TcpStream& stream) noexcept {
    g_sequence += 65537;
    stream.oldest_       = static_cast<uint32_t>(CounterNow()) + g_sequence;
    stream.next_         = stream.oldest_;
    stream.recovery_end_ = stream.oldest_;
}

/**
 * @brief Starts FIN when outstanding data has been acknowledged.
 * @param stream Established connection.
 */
void MaybeSendFin(TcpStream& stream) noexcept {
    if (stream.state_ == TcpState::ESTABLISHED && stream.tx_shutdown_ && !stream.fin_sent_ &&
        stream.flight_ == 0 && stream.tx_count_ == 0) {
        if (PeerRoom(stream) == 0) {
            if (stream.deadline_ == 0) {
                stream.deadline_ = CounterNow() + RetransmitInterval(stream);
            }
            return;
        }

        stream.fin_sent_ = true;
        static_cast<void>(StartFlight(stream, kFin | kAck));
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
    const int32_t  offset = static_cast<int32_t>(segment.sequence_ - stream.receive_next_);
    const int32_t  size   = segment.length_ + ((segment.flags_ & (kSyn | kFin)) != 0 ? 1 : 0);
    const uint16_t window = ReceiveWindow(stream);
    if (window == 0) {
        return size == 0 && offset == 0;
    }
    if (size == 0) {
        return offset >= 0 && offset < window;
    }

    return offset < window && offset > -size;
}

/**
 * @brief Updates the slow-start threshold after observing packet loss.
 * @param stream Established connection with outstanding payload.
 */
void SetLossThreshold(TcpStream& stream) noexcept {
    const size_t half            = (stream.next_ - stream.oldest_) / 2;
    const size_t minimum         = 2 * SendMss(stream);
    stream.slow_start_threshold_ = half > minimum ? half : minimum;
}

/**
 * @brief Retransmits the oldest outstanding bytes, bounded by the negotiated MSS.
 * @param stream Established connection with outstanding payload.
 */
void RetransmitBytes(TcpStream& stream) noexcept {
    /*
     * A cumulative ACK after retransmission cannot identify the original delivery.
     */
    stream.rtt_started_    = 0;
    const size_t in_flight = stream.next_ - stream.oldest_;
    const size_t mss       = SendMss(stream);
    static_cast<void>(SendBytes(stream, 0, in_flight < mss ? in_flight : mss));
}

/**
 * @brief Handles duplicate ACKs for TCP NewReno fast retransmit and recovery.
 * @param stream Established connection with outstanding payload.
 */
void DuplicateAck(TcpStream& stream) noexcept {
    const size_t mss = SendMss(stream);
    if (stream.duplicate_acks_ == 3) {
        const size_t window       = stream.congestion_window_ + mss;
        stream.congestion_window_ = window < kTransmitBytes ? window : kTransmitBytes;
    } else if (!Before(stream.oldest_, stream.recovery_end_) && ++stream.duplicate_acks_ == 3) {
        SetLossThreshold(stream);
        stream.recovery_end_      = stream.next_;
        stream.recovery_partial_  = false;
        const size_t window       = stream.slow_start_threshold_ + 3 * mss;
        stream.congestion_window_ = window < kTransmitBytes ? window : kTransmitBytes;
        RetransmitBytes(stream);
        stream.deadline_ = CounterNow() + RetransmitInterval(stream);
    }
}

/**
 * @brief Advances the congestion window after newly acknowledged bytes.
 * @param stream Connection with a previous congestion window.
 * @param acknowledged Number of newly acknowledged bytes.
 */
void GrowSendWindow(TcpStream& stream, size_t acknowledged) noexcept {
    const size_t mss       = SendMss(stream);
    size_t       increment = acknowledged < mss ? acknowledged : mss;
    if (stream.congestion_window_ >= stream.slow_start_threshold_) {
        increment = mss * increment / stream.congestion_window_;
        if (increment == 0) {
            increment = 1;
        }
    }
    const size_t window       = stream.congestion_window_ + increment;
    stream.congestion_window_ = window < kTransmitBytes ? window : kTransmitBytes;
}

/**
 * @brief Retransmits the next hole when a NewReno ACK covers part of the recovery window.
 * @param stream Connection with its send head already advanced.
 * @param acknowledged Newly acknowledged payload size.
 * @return True if the retransmission timer should restart.
 */
bool RecoverPartialAck(TcpStream& stream, size_t acknowledged) noexcept {
    const size_t mss          = SendMss(stream);
    const size_t window       = stream.congestion_window_;
    const size_t deflated     = acknowledged < window ? window - acknowledged : 0;
    stream.congestion_window_ = deflated + (acknowledged >= mss ? mss : 0);
    if (stream.congestion_window_ < mss) {
        stream.congestion_window_ = mss;
    }
    RetransmitBytes(stream);
    const bool restart       = !stream.recovery_partial_;
    stream.recovery_partial_ = true;
    return restart;
}

/**
 * @brief Applies a valid in-window acknowledgment and updates the send window ordering.
 * @param stream Synchronized TCP connection.
 * @param segment Parsed segment with its ACK bit set.
 */
void UpdateAck(TcpStream& stream, const TcpSegment& segment) noexcept {
    const uint32_t ack = segment.acknowledgment_;
    if (Before(ack, stream.oldest_)) {
        return;
    }

    const uint16_t previous_window = stream.peer_window_;
    const bool     window_changed  = previous_window != segment.window_;
    if (Before(stream.window_seq_, segment.sequence_) ||
        (stream.window_seq_ == segment.sequence_ && !Before(ack, stream.window_ack_))) {
        stream.window_seq_  = segment.sequence_;
        stream.window_ack_  = ack;
        stream.peer_window_ = segment.window_;
    }
    const bool reopened = previous_window == 0 && stream.peer_window_ != 0;
    if (reopened) {
        stream.persist_shift_ = 0;
    }
    if (ack == stream.oldest_) {
        if (reopened && stream.flight_ == 0) {
            stream.deadline_ = 0;
            if (ack != stream.next_) {
                const size_t in_flight    = stream.next_ - ack;
                const size_t mss          = SendMss(stream);
                const size_t segment_size = in_flight < mss ? in_flight : mss;
                const size_t count =
                    stream.peer_window_ < segment_size ? stream.peer_window_ : segment_size;
                stream.rtt_started_ = 0;
                static_cast<void>(SendBytes(stream, 0, count));
                stream.deadline_ = CounterNow() + RetransmitInterval(stream);
            }
        } else if (
            stream.flight_ == 0 && ack != stream.next_ && !window_changed &&
            stream.peer_window_ != 0 && segment.length_ == 0 &&
            (segment.flags_ & (kSyn | kFin)) == 0) {
            DuplicateAck(stream);
        }
        return;
    }

    const uint64_t now = CounterNow();
    UpdateRtt(stream, ack, now);
    bool restart = true;
    if (stream.flight_ != 0) {
        if ((stream.flight_ & kSyn) != 0 && stream.retries_ != 0 &&
            RetransmitInterval(stream) < CounterInterval(3)) {
            stream.rto_ = CounterInterval(3);
        }
        stream.fin_acked_ |= (stream.flight_ & kFin) != 0;
        stream.flight_ = 0;
        stream.oldest_ = ack;
    } else {
        const size_t consumed = ack - stream.oldest_;
        stream.tx_head_       = (stream.tx_head_ + consumed) % kTransmitBytes;
        stream.tx_count_ -= consumed;
        stream.oldest_ = ack;
        if (stream.duplicate_acks_ == 3 && Before(ack, stream.recovery_end_)) {
            restart = RecoverPartialAck(stream, consumed);
        } else {
            if (stream.duplicate_acks_ == 3) {
                const size_t remaining    = stream.next_ - ack;
                const size_t mss          = SendMss(stream);
                const size_t window       = (remaining < mss ? mss : remaining) + mss;
                const size_t threshold    = stream.slow_start_threshold_;
                stream.congestion_window_ = window < threshold ? window : threshold;
            } else {
                GrowSendWindow(stream, consumed);
            }
            stream.duplicate_acks_ = 0;
            if (!Before(ack, stream.recovery_end_)) {
                stream.recovery_end_ = ack;
            }
        }
    }
    stream.retries_ = 0;
    if (restart) {
        stream.deadline_ = ack == stream.next_ ? 0 : now + RetransmitInterval(stream);
    }
    g_ready = true;
}

/**
 * @brief Places a segment in the receive ring and exposes newly contiguous data.
 * @param stream Connected stream.
 * @param segment Incoming segment with a validated ACK.
 */
void ReceiveBytes(TcpStream& stream, const TcpSegment& segment) noexcept {
    if (stream.peer_fin_) {
        return;
    }

    const int32_t start  = static_cast<int32_t>(segment.sequence_ - stream.receive_next_);
    const int32_t end    = start + static_cast<int32_t>(segment.length_);
    const int32_t window = ReceiveWindow(stream);
    if (!stream.fin_pending_ && (segment.flags_ & kFin) != 0 && end >= 0 && end < window) {
        stream.fin_pending_ = true;
        stream.receive_fin_ = stream.receive_next_ + end;
    }
    const int32_t limit = stream.fin_pending_ ? stream.receive_fin_ - stream.receive_next_ : window;
    const int32_t stop  = end < limit ? end : limit;
    for (int32_t offset = start > 0 ? start : 0; offset < stop; ++offset) {
        const size_t  position = (stream.rx_head_ + stream.rx_count_ + offset) % kReceiveBytes;
        uint8_t&      present  = stream.rx_present_[position / 8];
        const uint8_t mask     = 1u << (position % 8);
        if ((present & mask) == 0) {
            stream.rx_[position] = segment.payload_[offset - start];
            present |= mask;
        }
    }
    size_t contiguous = 0;
    while (contiguous < static_cast<size_t>(limit)) {
        const size_t  position = (stream.rx_head_ + stream.rx_count_ + contiguous) % kReceiveBytes;
        uint8_t&      present  = stream.rx_present_[position / 8];
        const uint8_t mask     = 1u << (position % 8);
        if ((present & mask) == 0) {
            break;
        }
        present &= ~mask;
        ++contiguous;
    }
    stream.receive_next_ += contiguous;
    if (stream.rx_shutdown_) {
        stream.rx_head_ = (stream.rx_head_ + contiguous) % kReceiveBytes;
    } else {
        stream.rx_count_ += contiguous;
        g_ready |= contiguous != 0;
    }
    if (stream.fin_pending_ && stream.receive_next_ == stream.receive_fin_) {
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
    FlushSend(stream);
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

    stream.peer_mss_ = segment.mss_ == 0 ? 536 : segment.mss_;
    InitializeCongestion(stream);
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
    for (auto* it = g_ports[listener.local_.port_ % kPortBuckets]; it; it = it->port_next_) {
        auto& stream = *it;
        pending += stream.state_ != TcpState::FREE && stream.listener_ == &listener;
    }
    if (pending >= listener.backlog_) {
        return;
    }

    TcpStream* child = OpenTcp();
    if (child == nullptr) {
        return;
    }
    if (!PrepareBuffers(*child)) {
        Retire(*child);
        return;
    }

    child->state_    = TcpState::SYN_RECEIVED;
    child->listener_ = &listener;
    child->reuse_    = listener.reuse_;
    child->local_    = segment.destination_;
    IndexStream(*child);
    child->remote_       = segment.source_;
    child->receive_next_ = segment.sequence_ + 1;
    child->peer_window_  = segment.window_;
    child->peer_mss_     = segment.mss_ == 0 ? 536 : segment.mss_;
    InitializeCongestion(*child);
    InitializeSequence(*child);
    static_cast<void>(StartFlight(*child, kSyn | kAck));
}

/**
 * @brief Probes a zero receive window and increases the next probe interval.
 * @param stream Established connection waiting to send data or FIN.
 * @param now Current counter ticks.
 */
void ProbeWindow(TcpStream& stream, uint64_t now) noexcept {
    if (stream.tx_count_ != 0) {
        stream.rtt_started_ = 0;
        if (SendBytes(stream, 0, 1) == 0 && stream.oldest_ == stream.next_) {
            ++stream.next_;
        }
    } else {
        /*
         * No data is queued when a FIN alone is waiting for the window.
         */
        static_cast<void>(Emit(stream, stream.oldest_ - 1, kAck));
    }
    if (stream.persist_shift_ < 6) {
        ++stream.persist_shift_;
    }
    const uint64_t interval = RetransmitInterval(stream) << stream.persist_shift_;
    const uint64_t maximum  = CounterInterval(kMaximumRtoSeconds);
    stream.deadline_        = now + (interval < maximum ? interval : maximum);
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
    if (stream.flight_ == 0 && stream.peer_window_ == 0) {
        ProbeWindow(stream, now);
        return;
    }
    if (stream.flight_ == 0 && stream.oldest_ == stream.next_) {
        stream.deadline_ = 0;
        FlushSend(stream);
        MaybeSendFin(stream);
        return;
    }

    const unsigned limit = (stream.flight_ & kSyn) != 0 ? kSynRetries : kDataRetries;
    if (stream.retries_ == limit) {
        Finish(stream, -kTimedOut);
        return;
    }
    if (stream.flight_ != 0) {
        stream.rtt_started_ = 0;
        static_cast<void>(Emit(stream, stream.oldest_, stream.flight_));
    } else {
        if (stream.retries_ == 0) {
            SetLossThreshold(stream);
        }
        stream.congestion_window_ = SendMss(stream);
        stream.duplicate_acks_    = 0;
        stream.recovery_end_      = stream.next_;
        RetransmitBytes(stream);
    }
    ++stream.retries_;
    const uint64_t interval = 2 * RetransmitInterval(stream);
    const uint64_t maximum  = CounterInterval(kMaximumRtoSeconds);
    stream.rto_             = interval < maximum ? interval : maximum;
    stream.deadline_        = now + stream.rto_;
}

/**
 * @brief Finds the first matching connection, excluding unconnected and expired handles.
 * @param segment Incoming segment.
 * @return Matching live tuple or null.
 */
TcpStream* FindConnection(const TcpSegment& segment) noexcept {
    for (auto* it = g_ports[segment.destination_.port_ % kPortBuckets]; it; it = it->port_next_) {
        auto& stream = *it;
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
 * @return Owned stream or null on memory exhaustion.
 */
TcpStream* OpenTcp(bool ipv6) noexcept {
    TcpStream* stream = g_streams.Create();
    if (stream) {
        stream->local_.ipv6_ = ipv6;
        stream->state_       = TcpState::OPEN;
        stream->active_      = g_tcp;
        stream->active_link_ = &g_tcp;
        if (g_tcp) {
            g_tcp->active_link_ = &stream->active_;
        }
        g_tcp    = stream;
        g_active = true;
    }
    return stream;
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

    endpoint.ipv6_ = stream.local_.ipv6_;
    if (endpoint.ipv6_ ? endpoint.address_ > kIpv6Host : !IsBindable(endpoint.address_)) {
        return -kAddressUnavailable;
    }
    if (endpoint.port_ == 0) {
        endpoint.port_ = EphemeralPort(endpoint.ipv6_);
    }
    if (endpoint.port_ == 0 || InUse(endpoint, stream.reuse_)) {
        return -kAddressInUse;
    }

    stream.local_ = endpoint;
    IndexStream(stream);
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
    stream.backlog_ =
        backlog <= 0
            ? 1u
            : static_cast<unsigned>(backlog > Abi::kMaxBacklog ? Abi::kMaxBacklog : backlog);
    stream.state_ = TcpState::LISTEN;
    return 0;
}

/**
 * @brief Tests whether a TCP endpoint is currently accepting connections.
 * @param stream Live endpoint.
 * @return True only in the listening state.
 */
bool IsTcpListener(const TcpStream& stream) noexcept {
    return stream.state_ == TcpState::LISTEN;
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
    for (auto* it = g_ports[listener.local_.port_ % kPortBuckets]; it; it = it->port_next_) {
        auto& stream = *it;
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
    if (remote.port_ == 0 || remote.address_ == 0 ||
        (!remote.ipv6_ && (remote.address_ >> 28) >= 0xe)) {
        return -kInvalid;
    }
    if (remote.ipv6_ && remote.address_ <= kIpv6Host) {
        return -kNetworkUnreachable;
    }

    const uint32_t source = remote.ipv6_                       ? kIpv6Host
                            : remote.address_ == kLoopbackIpv4 ? kLoopbackIpv4
                                                               : GetIpv4Config().address_;
    if (source == 0) {
        return -kNetworkUnreachable;
    }
    if (stream.local_.address_ != 0 && stream.local_.address_ != source) {
        return -kNetworkUnreachable;
    }
    if (stream.local_.port_ == 0) {
        const int status = BindTcp(stream, {source, 0});
        if (status != 0) {
            return status;
        }
    }
    if (!PrepareBuffers(stream)) {
        return -kNoMemory;
    }
    stream.local_.address_  = source;
    stream.remote_          = remote;
    stream.state_           = TcpState::SYN_SENT;
    stream.active_reported_ = nonblocking;
    InitializeSequence(stream);
    const int status = StartFlight(stream, kSyn);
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

    const size_t room = kTransmitBytes - stream.tx_count_;
    if (room == 0) {
        return -kAgain;
    }

    const size_t limit = room < kTcpMss ? room : kTcpMss;
    return static_cast<int>(requested < limit ? requested : limit);
}

/**
 * @brief Retains a copy of application bytes until acknowledged.
 * @param stream Connected stream.
 * @param bytes Borrowed payload.
 * @param size Size admitted by TcpSendSpace().
 */
void WriteTcp(TcpStream& stream, const uint8_t* bytes, size_t size) noexcept {
    for (size_t index = 0; index < size; ++index) {
        stream.Tx(stream.tx_head_ + stream.tx_count_ + index) = bytes[index];
    }
    stream.tx_count_ += size;
    FlushSend(stream);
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
 * @brief Copies stream bytes without advancing the receive window.
 * @param stream Connected stream.
 * @param bytes Writable destination.
 * @param size Number admitted by TcpReceiveSize().
 */
void PeekTcp(const TcpStream& stream, uint8_t* bytes, size_t size) noexcept {
    for (size_t index = 0; index < size; ++index) {
        bytes[index] = stream.rx_[(stream.rx_head_ + index) % kReceiveBytes];
    }
}

/**
 * @brief Advance the receive window only after a successful user copy.
 */
void ConsumeTcp(TcpStream& stream, size_t size) noexcept {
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
        stream.rx_head_     = (stream.rx_head_ + stream.rx_count_) % kReceiveBytes;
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
        for (auto* it = g_ports[stream.local_.port_ % kPortBuckets]; it;) {
            auto& child = *it;
            it          = it->port_next_;
            if (child.state_ != TcpState::FREE && child.listener_ == &stream) {
                static_cast<void>(Emit(child, child.next_, kRst | kAck));
                Retire(child);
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
        Retire(stream);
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
    size_t         size,
    bool           ipv6) noexcept {
    TcpSegment segment{};
    if (!DecodeTcpSegment(source, destination, packet, size, segment, ipv6)) {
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
    for (auto* it = g_ports[segment.destination_.port_ % kPortBuckets]; it; it = it->port_next_) {
        auto& listener = *it;
        if (listener.state_ == TcpState::LISTEN && listener.local_.ipv6_ == ipv6 &&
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
 * @brief Services retransmissions and finds the earliest remaining protocol deadline.
 * @param next Output earliest scheduled deadline, or zero if there is none.
 * @return True when a previously blocked socket may now make progress.
 */
bool PollTcp(uint64_t& next) noexcept {
    const uint64_t now     = CounterNow();
    const uint32_t address = GetIpv4Config().address_;
    next                   = 0;
    g_active               = false;
    for (auto* it = g_tcp; it;) {
        auto& stream = *it;
        it           = it->active_;
        if (stream.state_ == TcpState::FREE) {
            Retire(stream);
            continue;
        }
        if (stream.state_ == TcpState::ENDED) {
            continue;
        }
        if (stream.state_ != TcpState::LISTEN && stream.state_ != TcpState::OPEN &&
            !stream.local_.ipv6_ && stream.local_.address_ != kLoopbackIpv4 &&
            stream.local_.address_ != address) {
            Finish(stream, -kNetworkUnreachable);
            if (stream.state_ == TcpState::FREE) {
                Retire(stream);
            }
            continue;
        }
        g_active = true;
        Tick(stream, now);

        /*
         * A detached TIME_WAIT tuple needs no payload. The local loopback FIFO cannot
         * deliver an old duplicate after the final acknowledgments have passed it.
         * Keep external tuples for the full network duplicate suppression interval.
         */
        if (stream.detached_ && stream.state_ == TcpState::TIME_WAIT) {
            if (stream.local_.address_ == kLoopbackIpv4) {
                Retire(stream);
                continue;
            }
            FreeBuffers(stream);
        }
        if (stream.state_ == TcpState::FREE) {
            Retire(stream);
            continue;
        }
        if (stream.deadline_ != 0 && (next == 0 || stream.deadline_ < next)) {
            next = stream.deadline_;
        }
        if (stream.orphan_deadline_ != 0 && (next == 0 || stream.orphan_deadline_ < next)) {
            next = stream.orphan_deadline_;
        }
    }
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

bool HasTcpWork() noexcept {
    return g_active || g_ready;
}

}  // namespace XOS::MiniOS::Detail
