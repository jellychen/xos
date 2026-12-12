/**
 * @file composition.cc
 * @brief Rejects unavailable timeline rendering and muxing before any output is opened.
 */

#include "../video/composition.h"
#include "result.h"

namespace XOS::AV {

/**
 * @brief Decline preparation without reading clips.
 * @return Unsupported.
 */
Result<std::unique_ptr<CompositionPreview>> Composition::OpenPreview(
    const CompositionSettings&) const {
    return Detail::Unsupported<std::unique_ptr<CompositionPreview>>();
}

/**
 * @brief Leave the destination and progress callback untouched.
 * @return Unsupported.
 */
Result<> Composition::Export(const std::filesystem::path&, const CompositionSettings&) const {
    return Detail::Unsupported();
}

/**
 * @brief Decline the encoder probe before opening a device.
 * @return Unsupported.
 */
Result<std::optional<std::string>> Composition::ProbeHardware(const CompositionSettings&) {
    return Detail::Unsupported<std::optional<std::string>>();
}

/**
 * @brief Reject packet copying without opening the inputs or output.
 * @return Unsupported.
 */
Result<> Composition::Mux(
    const std::filesystem::path&,
    const std::filesystem::path&,
    const std::filesystem::path&,
    const MuxOptions&) {
    return Detail::Unsupported();
}

/**
 * @brief Allow callers to destroy preview results normally.
 */
CompositionPreview::~CompositionPreview() = default;

/**
 * @brief Query the unavailable timeline.
 * @return Zero duration.
 */
MediaTime CompositionPreview::Duration() const noexcept {
    return {};
}

/**
 * @brief Reject frame rendering.
 * @return Unsupported.
 */
Result<VideoFramePtr> CompositionPreview::FrameAt(MediaTime) {
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief No frame requests are pending.
 */
void CompositionPreview::CancelFrames() noexcept {
}

/**
 * @brief Preserve the caller's sample buffer.
 * @return Unsupported.
 */
Result<std::size_t> CompositionPreview::ReadAudio(MediaTime, std::span<float>) {
    return Detail::Unsupported<std::size_t>();
}

#if XOS_AV_HAS_ASYNC
/**
 * @brief Complete preview preparation on the current thread.
 * @param settings Requested preview configuration.
 * @return Ready failure.
 */
std::future<Result<std::unique_ptr<CompositionPreview>>> Composition::OpenPreviewAsync(
    CompositionSettings settings) const {
    return Detail::Ready(OpenPreview(settings));
}

/**
 * @brief Complete a frame request without scheduling a task.
 * @param time Requested timeline position.
 * @return Ready failure.
 */
std::future<Result<VideoFramePtr>> CompositionPreview::FrameAtAsync(MediaTime time) {
    return Detail::Ready(FrameAt(time));
}

/**
 * @brief Fail export before copying the timeline or invoking callbacks.
 * @param output Destination to preserve.
 * @param settings Requested export configuration.
 * @return Ready failure.
 */
std::future<Result<>> Composition::ExportAsync(
    std::filesystem::path output,
    CompositionSettings   settings) const {
    return Detail::Ready(Export(output, settings));
}

/**
 * @brief Fail muxing without scheduling file I/O.
 * @param video Video source.
 * @param audio Audio source.
 * @param output Destination to preserve.
 * @param options Track configuration.
 * @return Ready failure.
 */
std::future<Result<>> Composition::MuxAsync(
    std::filesystem::path video,
    std::filesystem::path audio,
    std::filesystem::path output,
    MuxOptions            options) {
    return Detail::Ready(Mux(video, audio, output, options));
}
#endif

}  // namespace XOS::AV
