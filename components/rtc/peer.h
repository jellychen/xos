/**
 * @file peer.h
 * @brief Owns one native connection and its observer registrations.
 */

#ifndef XOS_RTC_PEER_H
#define XOS_RTC_PEER_H

#include "audio-device.h"
#include "session.h"
#include "video-source.h"

#include <api/peer_connection_interface.h>
#include <rtc_base/thread.h>
#if defined(WEBRTC_WIN)
#include <rtc_base/win32_socket_init.h>
#endif

#include <atomic>
#include <condition_variable>

namespace XOS::Rtc::Detail {

/**
 * @brief Owns native workers until the last track and peer have been released.
 */
class Peer final : public Session,
                   public webrtc::PeerConnectionObserver,
                   public webrtc::DataChannelObserver,
                   public NativeRtc::VideoSinkInterface<webrtc::VideoFrame> {
public:

    /**
     * @brief Copy callbacks before WebRTC can invoke them.
     * @param options Validated session options.
     */
    explicit Peer(const Options& options) : options_(options) {
    }

    /**
     * @brief Detach every native observer before destroying its target.
     */
    ~Peer() override;
    /**
     * @brief Start native workers and configure selected tracks.
     * @return Success or initialization failure.
     */
    Result<void> Start();
    /**
     * @brief Produce the offer.
     * @return Complete offer or failure.
     */
    Result<std::string> Offer() override;
    /**
     * @brief Answer the remote offer.
     * @param offer Complete offer SDP.
     * @return Complete answer or failure.
     */
    Result<std::string> Answer(std::string_view offer) override;
    /**
     * @brief Apply the remote answer.
     * @param answer Complete answer SDP.
     * @return Completion status.
     */
    Result<void> Accept(std::string_view answer) override;
    /**
     * @brief Wait for ICE, DTLS and SCTP after negotiation.
     * @return Success when enabled transports are ready, or a connection error.
     */
    Result<void> WaitUntilConnected() override;

    /**
     * @brief Read the latest peer connection state.
     * @return Transport state.
     */
    State GetState() const noexcept override;
    /**
     * @brief Check whether application messages can be sent.
     * @return True when the data channel is open.
     */
    bool IsDataReady() const override;
    /**
     * @brief Queue application data.
     * @param bytes Binary message.
     * @return Send status.
     */
    Result<void> SendData(std::span<const std::uint8_t> bytes) override;
    /**
     * @brief Push captured audio.
     * @param pcm Mono microphone samples.
     * @return Capture status.
     */
    Result<void> SendAudio(std::span<const std::int16_t> pcm) override;
    /**
     * @brief Pull decoded audio.
     * @param pcm Mono speaker destination.
     * @return Playout status.
     */
    Result<void> ReadAudio(std::span<std::int16_t> pcm) override;
    /**
     * @brief Push captured pixels.
     * @param bgra Packed pixel bytes.
     * @param width Pixel columns.
     * @param height Pixel rows.
     * @return Frame status.
     */
    Result<void> SendVideo(std::span<const std::uint8_t> bgra, int width, int height) override;

private:

    /**
     * @brief Generate local SDP and await its complete candidate list.
     * @param deadline End of the negotiation budget.
     * @return Complete description or error.
     */
    Result<std::string> Local(std::chrono::steady_clock::time_point deadline);
    /**
     * @brief Parse and apply remote SDP.
     * @param type Expected offer or answer.
     * @param sdp Received description.
     * @param deadline Negotiation deadline.
     * @return Completion status.
     */
    Result<void> Remote(
        webrtc::SdpType                       type,
        std::string_view                      sdp,
        std::chrono::steady_clock::time_point deadline);
    /**
     * @brief Publish native transport state.
     * @param state State reported by WebRTC on the signaling thread.
     */
    void OnConnectionChange(webrtc::PeerConnectionInterface::PeerConnectionState state) override;
    /**
     * @brief Notify the owner after the last ICE candidate.
     * @param state Native gathering state.
     */
    void OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState state) override;
    /**
     * @brief Install a decoder sink when a remote video track appears.
     * @param transceiver Negotiated receiver.
     */
    void OnTrack(NativeRtc::scoped_refptr<webrtc::RtpTransceiverInterface> transceiver) override;
    /**
     * @brief Deliver a received binary message.
     * @param buffer Borrowed native data.
     */
    void OnMessage(const webrtc::DataBuffer& buffer) override;
    /**
     * @brief Convert a decoded frame for the application.
     * @param frame Borrowed native frame.
     */
    void OnFrame(const webrtc::VideoFrame& frame) override;

    /**
     * @brief Leave individual candidates bundled into the SDP.
     * @param candidate Candidate already added to the local description.
     */
    void OnIceCandidate([[maybe_unused]] const webrtc::IceCandidateInterface* candidate) override {
    }

    /**
     * @brief Leave the native state available for the next SDP operation.
     * @param state Native signaling state.
     */
    void OnSignalingChange(
        [[maybe_unused]] webrtc::PeerConnectionInterface::SignalingState state) override {
    }

    /**
     * @brief Ignore channels outside the negotiated application channel.
     * @param channel Remote in-band channel.
     */
    void OnDataChannel(
        [[maybe_unused]] NativeRtc::scoped_refptr<webrtc::DataChannelInterface> channel) override {
    }

    /**
     * @brief Wake connection waiters when SCTP changes state.
     */
    void OnStateChange() override {
        NotifyTransportChange();
    }

    /**
     * @brief Wake a connection waiter after ICE, SCTP or PCM state changes.
     */
    void NotifyTransportChange();

    /**
     * @brief Immutable settings and callback ownership.
     */
    Options options_;
#if defined(WEBRTC_WIN)
    // Initialize before the socket server and keep Winsock alive until all workers stop.
    NativeRtc::WinsockInitializer winsock_;
#endif
    /**
     * @brief Network I/O, media processing and signaling workers, respectively.
     */
    std::unique_ptr<NativeRtc::Thread> network_, worker_, signaling_;
    /**
     * @brief Factory must outlive all tracks and the connection.
     */
    NativeRtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> factory_;
    /**
     * @brief Peer and its negotiated data channel.
     */
    NativeRtc::scoped_refptr<webrtc::PeerConnectionInterface> peer_;
    NativeRtc::scoped_refptr<webrtc::DataChannelInterface>    channel_;
    /**
     * @brief Application PCM and camera ingress.
     */
    NativeRtc::scoped_refptr<AudioDevice> audio_;
    NativeRtc::scoped_refptr<VideoSource> video_;
    /**
     * @brief Retained registrations, detached on the signaling thread during close.
     */
    std::vector<NativeRtc::scoped_refptr<webrtc::VideoTrackInterface>> remote_video_;
    /**
     * @brief Protects completion of candidate gathering across threads.
     */
    std::mutex              mutex_;
    std::condition_variable gathered_;
    bool                    complete_ = false;
    /**
     * @brief Snapshot updated by the signaling worker.
     */
    std::atomic<State> state_{State::NEW};

    /**
     * @brief Revision protected by mutex_ to catch transitions during native proxy queries.
     */
    std::uint64_t           transport_revision_ = 0;
    std::condition_variable transport_changed_;
    /**
     * @brief A failed or successful local description consumes this one-call session.
     */
    bool started_ = false;
    /**
     * @brief True only after the caller obtained a complete offer.
     */
    bool awaiting_answer_ = false;
    /**
     * @brief Whether SDP was successfully exchanged.
     */
    bool negotiated_ = false;
};

}

#endif
