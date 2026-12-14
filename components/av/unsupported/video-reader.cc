/**
 * @file video-reader.cc
 * @brief Supplies the reader ABI on targets without a media backend.
 */

#include "../video/video-reader.h"
#include "../video/av-capabilities.h"
#include "result.h"

namespace XOS::AV {

/** @brief There is no retained frame on a target without a decoder. */
Result<VideoFramePtr> VideoReader::RefreshFrame() {
    return Detail::Unsupported<VideoFramePtr>();
}

/** @brief Device sharing is unavailable without a decoder. */
Result<> VideoDecodeOptions::UseHardwareDevice(const AVBufferRef*) {
    return Detail::Unsupported();
}

/**
 * @brief Advertise no registered codecs, audio devices or accelerators.
 * @return Empty capability set.
 */
Capabilities QueryCapabilities() {
    return {};
}

/**
 * @brief Complete the private type for destruction of failed reader results.
 */
class VideoReader::Impl {};

/**
 * @brief Preserve ordinary ownership and destruction in portable callers.
 */
VideoReader::~VideoReader() = default;

/**
 * @brief Reject metadata requests before opening the file.
 * @return Unsupported.
 */
Result<VideoInfo> VideoReader::Probe(const std::filesystem::path&, const VideoDecodeOptions&) {
    return Detail::Unsupported<VideoInfo>();
}

/**
 * @brief Reject a local input without touching the filesystem.
 * @return Unsupported.
 */
Result<std::unique_ptr<VideoReader>> VideoReader::Open(
    const std::filesystem::path&,
    const VideoDecodeOptions&) {
    return Detail::Unsupported<std::unique_ptr<VideoReader>>();
}

/**
 * @brief Reject all source kinds before reading or copying any media.
 * @return Unsupported.
 */
Result<std::unique_ptr<VideoReader>> VideoReader::OpenSource(
    const MediaSource&,
    const VideoDecodeOptions&) {
    return Detail::Unsupported<std::unique_ptr<VideoReader>>();
}

#if XOS_AV_HAS_ASYNC
/**
 * @brief Complete an open request without starting a worker.
 * @param path Owned path.
 * @param options Requested decoding policy.
 * @return Ready failure.
 */
std::future<Result<std::unique_ptr<VideoReader>>> VideoReader::OpenAsync(
    std::filesystem::path path,
    VideoDecodeOptions    options) {
    return Detail::Ready(Open(path, options));
}
#endif

/**
 * @brief Distinguish a missing backend from a functioning software-only decoder.
 * @return Unsupported.
 */
Result<std::optional<std::string>> VideoReader::ProbeHardware(
    const std::filesystem::path&,
    const VideoDecodeOptions&) {
    return Detail::Unsupported<std::optional<std::string>>();
}

/**
 * @brief Supply metadata for portable reader clients.
 * @return Empty stream description.
 */
const VideoInfo& VideoReader::Info() const noexcept {
    static const VideoInfo kEmpty;
    return kEmpty;
}

/**
 * @brief Reject sequential decoding.
 * @return Unsupported.
 */
Result<VideoFramePtr> VideoReader::Read() {
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief Reject random access decoding.
 * @return Unsupported.
 */
Result<VideoFramePtr> VideoReader::FrameAt(MediaTime) {
    return Detail::Unsupported<VideoFramePtr>();
}

/**
 * @brief Check for a remaining decodable frame.
 * @return True because the reader cannot produce frames.
 */
bool VideoReader::AtEnd() const noexcept {
    return true;
}

/** @brief Select storage for subsequent pictures. */
void VideoReader::SetFrameOutput(FrameOutput) noexcept {
}

}  // namespace XOS::AV
