/**
 * @file media.cc
 * @brief Adapts data, PCM audio and decoded or captured video.
 */

#include "peer.h"

#include <api/video/i420_buffer.h>
#include <libyuv.h>
#include <rtc_base/time_utils.h>

namespace XOS::Rtc::Detail {

/**
 * @brief Check the channel state through the WebRTC proxy.
 * @return True when SCTP can accept a send.
 */
bool Peer::IsDataReady() const {
    return channel_ && channel_->state() == webrtc::DataChannelInterface::kOpen;
}

/**
 * @brief Queue a binary message after SCTP opens.
 * @param bytes One nonempty message, no more than 16 KiB.
 * @return Queue acceptance or an actionable error.
 */
Result<void> Peer::SendData(std::span<const std::uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > 16 * 1024) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "Data messages must contain 1 to 16384 bytes"});
    }
    if (!channel_) {
        return Result<void>::Failure({ErrorCode::INVALID_STATE, "Data is disabled"});
    }
    if (IsDataReady() &&
        channel_->Send({NativeRtc::CopyOnWriteBuffer(bytes.data(), bytes.size()), true})) {
        return Result<void>::Success();
    }

    /*
     * A remote close can race a send. Read both states after rejection so an application
     * can decide whether retrying on this connection is worthwhile.
     */
    const auto state   = GetState();
    const auto channel = channel_->state();
    if (state == State::FAILED || state == State::CLOSED ||
        channel == webrtc::DataChannelInterface::kClosing ||
        channel == webrtc::DataChannelInterface::kClosed) {
        return Result<void>::Failure(
            {ErrorCode::CONNECTION_FAILED, "Data channel closed. Open a new session"});
    }
    return Result<void>::Failure({ErrorCode::NOT_READY, "Data channel busy or connecting"});
}

/**
 * @brief Pass one microphone block to the encoder.
 * @param pcm Mono samples.
 * @return Success or a validation or transport error.
 */
Result<void> Peer::SendAudio(std::span<const std::int16_t> pcm) {
    if (!options_.audio_) {
        return Result<void>::Failure({ErrorCode::INVALID_STATE, "Audio is disabled"});
    }
    if (pcm.size() != std::tuple_size_v<AudioBlock>) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "SendAudio expects 480 samples"});
    }
    return audio_->Capture(pcm);
}

/**
 * @brief Read one block of mixed audio for playback.
 * @param pcm Mono output samples.
 * @return Success or a validation or transport error.
 */
Result<void> Peer::ReadAudio(std::span<std::int16_t> pcm) {
    if (!options_.audio_) {
        return Result<void>::Failure({ErrorCode::INVALID_STATE, "Audio is disabled"});
    }
    if (pcm.size() != std::tuple_size_v<AudioBlock>) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "ReadAudio expects 480 samples"});
    }
    return audio_->Render(pcm);
}

/**
 * @brief Convert and publish a camera frame without retaining caller storage.
 * @param bgra Packed pixels.
 * @param width Pixel columns.
 * @param height Pixel rows.
 * @return Success or a validation or conversion error.
 */
Result<void> Peer::SendVideo(std::span<const std::uint8_t> bgra, int width, int height) {
    if (!video_) {
        return Result<void>::Failure({ErrorCode::INVALID_STATE, "Video is disabled"});
    }
    if (width <= 0 || width > 4096 || height <= 0 || height > 4096 ||
        bgra.size() != static_cast<std::size_t>(width) * height * 4) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT,
             "SendVideo expects packed BGRA, with each dimension in 1..4096"});
    }
    auto pixels = webrtc::I420Buffer::Create(width, height);
    if (libyuv::ARGBToI420(
            bgra.data(),
            width * 4,
            pixels->MutableDataY(),
            pixels->StrideY(),
            pixels->MutableDataU(),
            pixels->StrideU(),
            pixels->MutableDataV(),
            pixels->StrideV(),
            width,
            height)) {
        return Result<void>::Failure(
            {ErrorCode::BACKEND, "Converting camera pixels to I420 failed"});
    }
    video_->Publish(webrtc::VideoFrame::Builder()
                        .set_video_frame_buffer(pixels)
                        .set_timestamp_us(NativeRtc::TimeMicros())
                        .build());
    return Result<void>::Success();
}

/**
 * @brief Dispatch the message before the native buffer is released.
 * @param buffer Received message.
 */
void Peer::OnMessage(const webrtc::DataBuffer& buffer) {
    if (options_.on_data_) {
        options_.on_data_({buffer.data.data(), buffer.size()});
    }
}

/**
 * @brief Subscribe to each negotiated remote video track at most once.
 * @param transceiver Native transceiver with the receiving track.
 */
void Peer::OnTrack(NativeRtc::scoped_refptr<webrtc::RtpTransceiverInterface> transceiver) {
    if (!options_.video_ || !options_.on_video_) {
        return;
    }
    auto media = transceiver->receiver()->track();
    if (!media || media->kind() != webrtc::MediaStreamTrackInterface::kVideoKind) {
        return;
    }
    auto* track = static_cast<webrtc::VideoTrackInterface*>(media.get());
    for (const auto& registered : remote_video_) {
        if (registered.get() == track) {
            return;
        }
    }
    remote_video_.emplace_back(track);
    NativeRtc::VideoSinkWants wants;
    wants.rotation_applied = true;
    track->AddOrUpdateSink(this, wants);
}

/**
 * @brief Deliver an upright decoded frame in the same format used for capture.
 * @param frame Native decoded frame.
 */
void Peer::OnFrame(const webrtc::VideoFrame& frame) {
    auto planes = frame.video_frame_buffer()->ToI420();
    if (!planes || planes->width() > 4096 || planes->height() > 4096) {
        return;
    }
    if (frame.rotation() != webrtc::kVideoRotation_0) {
        planes = webrtc::I420Buffer::Rotate(*planes, frame.rotation());
    }
    const int                 width = planes->width(), height = planes->height();
    std::vector<std::uint8_t> bgra(static_cast<std::size_t>(width) * height * 4);
    if (libyuv::I420ToARGB(
            planes->DataY(),
            planes->StrideY(),
            planes->DataU(),
            planes->StrideU(),
            planes->DataV(),
            planes->StrideV(),
            bgra.data(),
            width * 4,
            width,
            height) == 0) {
        options_.on_video_(bgra, width, height);
    }
}

}
