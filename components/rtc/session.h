/**
 * @file session.h
 * @brief Connects two endpoints and transports data, voice and video.
 */

#ifndef XOS_RTC_SESSION_H
#define XOS_RTC_SESSION_H

#include "audio-block.h"
#include "options.h"
#include "result.h"
#include "system-support.h"

#include <memory>
#include <string_view>

namespace XOS::Rtc {

/**
 * @brief One peer connection, owned by an application worker thread.
 * @details Open both peers, pass Offer() to Answer(), then pass the answer to Accept().
 * Exchange SDP over the application's authenticated signaling transport. Serialize signaling
 * calls. After negotiation, each media input and output may run on its own thread. Stop them
 * before destroying the session on the owning thread. Destruction closes the call and drains
 * native callbacks before releasing their captures. Without a linked backend, Open(), Connect()
 * and AcceptCall() return ErrorCode::UNSUPPORTED without running application callbacks.
 */
class Session {
public:

    /**
     * @brief Release the connection and its media resources.
     */
    virtual ~Session() = default;
    /**
     * @brief Create an endpoint with its own native workers.
     * @param options Media selection, ICE servers and callbacks.
     * @return Owned endpoint or a configuration or initialization error.
     */
    [[nodiscard]] static Result<std::unique_ptr<Session>> Open(const Options& options = {});
    /**
     * @brief Open a session, exchange SDP and wait for the enabled transports.
     * @param exchange Send the borrowed offer and return the remote answer or a signaling error.
     * The function runs on the caller's worker. It owns its signaling deadline.
     * @param options Media selection, ICE servers and callbacks.
     * @return A connected session ready for media and enabled data, or the first failure.
     */
    [[nodiscard]] static Result<std::unique_ptr<Session>> Connect(
        const std::function<Result<std::string>(std::string_view)>& exchange,
        const Options&                                              options = {});

    /**
     * @brief Answer an incoming offer and wait for the enabled transports.
     * @param offer Complete remote offer delivered by the application signaling service.
     * @param sendAnswer Publish the borrowed answer before returning. Own the signaling deadline.
     * @param options Media selection, ICE servers and callbacks.
     * @return A connected session ready for media and enabled data, or the first failure.
     */
    [[nodiscard]] static Result<std::unique_ptr<Session>> AcceptCall(
        std::string_view                                     offer,
        const std::function<Result<void>(std::string_view)>& sendAnswer,
        const Options&                                       options = {});

    /**
     * @brief Gather a complete local offer on the initiating endpoint.
     * @return SDP to send to the answering endpoint, or a negotiation error.
     */
    [[nodiscard]] virtual Result<std::string> Offer() = 0;
    /**
     * @brief Apply an offer and gather the complete local answer.
     * @param offer Initiator SDP, including ICE candidates.
     * @return SDP to return to the initiator, or a negotiation error.
     */
    [[nodiscard]] virtual Result<std::string> Answer(std::string_view offer) = 0;
    /**
     * @brief Finish the initiator negotiation.
     * @param answer Answerer SDP, including ICE candidates.
     * @return Success or a negotiation error.
     */
    [[nodiscard]] virtual Result<void> Accept(std::string_view answer) = 0;
    /**
     * @brief Wait for transport establishment after a successful Answer() or Accept().
     * @return Success once media and enabled data are ready, or a connection error.
     */
    [[nodiscard]] virtual Result<void> WaitUntilConnected() = 0;

    /**
     * @brief Read the latest transport state.
     * @return State reported by the native peer.
     */
    [[nodiscard]] virtual State GetState() const noexcept = 0;
    /**
     * @brief Check whether SCTP can accept application messages.
     * @return True while the enabled data channel is open.
     */
    [[nodiscard]] virtual bool IsDataReady() const = 0;
    /**
     * @brief Queue a reliable binary message.
     * @param bytes Complete message, at most 16 KiB.
     * @return Success if queued, or an error including temporary backpressure.
     */
    [[nodiscard]] virtual Result<void> SendData(std::span<const std::uint8_t> bytes) = 0;
    /**
     * @brief Submit one microphone block every 10 ms.
     * @param pcm Exactly 480 mono signed 16-bit samples at 48 kHz.
     * @return Success or a capture error.
     */
    [[nodiscard]] virtual Result<void> SendAudio(std::span<const std::int16_t> pcm) = 0;
    /**
     * @brief Pull the next 10 ms for speaker playback at the device cadence.
     * @param pcm Space for exactly 480 mono signed 16-bit samples at 48 kHz.
     * @return Success or a playout error.
     */
    [[nodiscard]] virtual Result<void> ReadAudio(std::span<std::int16_t> pcm) = 0;
    /**
     * @brief Submit an upright packed camera frame.
     * @param bgra Blue, green, red and alpha bytes in row-major order.
     * @param width Frame width in pixels, 1 through 4096.
     * @param height Frame height in pixels, 1 through 4096.
     * @return Success or a frame validation or conversion error.
     */
    [[nodiscard]] virtual Result<void>
    SendVideo(std::span<const std::uint8_t> bgra, int width, int height) = 0;
};

}

#endif
