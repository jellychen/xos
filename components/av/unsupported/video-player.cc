/**
 * @file video-player.cc
 * @brief Completes player opens and controls on targets without media support.
 */

#include "../video/video-player.h"
#include "../video/playback-notify.h"
#include "result.h"

namespace XOS::AV {

/** @brief There is no current picture on targets without native playback. */
Result<VideoFramePtr> VideoPlayer::RefreshFrame() {
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief Complete the private type so clients can destroy ordinary player results.
 */
class VideoPlayer::Impl {};

/** @brief Unsupported players never advance. */
std::uint64_t VideoPlayer::LoopCount() const noexcept {
    return 0;
}

/**
 * @brief Allow normal destruction in code shared with native players.
 */
VideoPlayer::~VideoPlayer() = default;

/**
 * @brief Report the same opening and failure events for all input types.
 * @param options Caller notifications. No device or decoder is opened.
 * @return Unsupported with a diagnostic borrowed by the error event.
 */
Result<std::unique_ptr<VideoPlayer>> VideoPlayer::OpenSource(
    const MediaSource&,
    const VideoPlayerOptions& options) {
    using Type = VideoPlaybackEvent::Type;
    Detail::Notify(options.on_event_, {.type_ = Type::OPENING});
    auto result = Detail::Unsupported<std::unique_ptr<VideoPlayer>>();
    Detail::Notify(options.on_event_, {.type_ = Type::ERROR, .error_ = &result.GetError()});
    return result;
}

/**
 * @brief Report a failed local open without reading the file.
 * @param path Requested location.
 * @param options Playback settings and observer.
 * @return Unsupported.
 */
Result<std::unique_ptr<VideoPlayer>> VideoPlayer::Open(
    const std::filesystem::path& path,
    const VideoPlayerOptions&    options) {
    return OpenSource(MediaSource::File(path), options);
}

#if XOS_AV_HAS_ASYNC
/**
 * @brief Finish before returning so no worker is needed.
 * @param path Requested location.
 * @param options Playback settings and observer.
 * @return Ready failure.
 */
std::future<Result<std::unique_ptr<VideoPlayer>>> VideoPlayer::OpenAsync(
    std::filesystem::path path,
    VideoPlayerOptions    options) {
    return Detail::Ready(Open(path, options));
}

/**
 * @brief Notify observers without retaining the source or starting a worker.
 * @param source Owned input descriptor.
 * @param options Playback settings and observer.
 * @return Ready failure.
 */
std::future<Result<std::unique_ptr<VideoPlayer>>> VideoPlayer::OpenSourceAsync(
    MediaSource        source,
    VideoPlayerOptions options) {
    return Detail::Ready(OpenSource(source, options));
}
#endif

/**
 * @brief Decline starting playback.
 * @return Unsupported.
 */
Result<> VideoPlayer::Play() {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline pausing playback.
 * @return Unsupported.
 */
Result<> VideoPlayer::Pause() {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline stopping playback.
 * @return Unsupported.
 */
Result<> VideoPlayer::Stop() {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline absolute seeking.
 * @return Unsupported.
 */
Result<> VideoPlayer::Seek(MediaTime) {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline relative seeking.
 * @return Unsupported.
 */
Result<> VideoPlayer::SeekBy(MediaTime) {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline restarting playback.
 * @return Unsupported.
 */
Result<> VideoPlayer::Replay() {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline frame stepping.
 * @return Unsupported.
 */
Result<bool> VideoPlayer::StepForward() {
    return Detail::Unsupported<bool>();
}

/**
 * @brief Decline starting a scrub.
 * @return Unsupported.
 */
Result<> VideoPlayer::BeginScrub() {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline scrub preview decoding.
 * @return Unsupported.
 */
#if XOS_AV_HAS_ASYNC
Result<VideoFramePtr> VideoPlayer::ScrubTo(MediaTime, Common::StopToken) {
#else
Result<VideoFramePtr> VideoPlayer::ScrubTo(MediaTime) {
#endif
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief Decline committing a scrub.
 * @return Unsupported.
 */
Result<> VideoPlayer::EndScrub(MediaTime) {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline audio gain changes.
 * @return Unsupported.
 */
Result<> VideoPlayer::SetVolume(float) {
    return Detail::Unsupported<>();
}

/**
 * @brief Decline clock and picture updates.
 * @return Unsupported.
 */
Result<VideoFramePtr> VideoPlayer::Update() {
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief No session retains an observer.
 */
void VideoPlayer::SetOnEvent(VideoPlaybackCallback) {
}

/**
 * @brief No mixer is active.
 */
void VideoPlayer::SetMuted(bool) {
}

/**
 * @brief No session can loop.
 */
void VideoPlayer::SetLooping(bool) noexcept {
}

/**
 * @brief Inspect the displayed picture.
 * @return An empty frame.
 */
VideoFramePtr VideoPlayer::CurrentFrame() const noexcept {
    return {};
}

/**
 * @brief Inspect transport state.
 * @return An idle transport.
 */
VideoPlayer::State VideoPlayer::GetState() const noexcept {
    return State::PAUSED;
}

/**
 * @brief Inspect the transport cursor.
 * @return Zero time.
 */
MediaTime VideoPlayer::Position() const noexcept {
    return {};
}

/**
 * @brief Inspect media metadata.
 * @return Empty stream description.
 */
const VideoInfo& VideoPlayer::Info() const noexcept {
    static const VideoInfo kEmpty;
    return kEmpty;
}

/** @brief Select storage for subsequent pictures. */
void VideoPlayer::SetFrameOutput(FrameOutput) noexcept {
}

}  // namespace XOS::AV
