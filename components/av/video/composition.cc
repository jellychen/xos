/**
 * @file composition.cc
 * @brief Prepares composition snapshots and streams shared timeline frames into MP4.
 */

#include "composition.h"
#include "export-control.h"
#include "timeline.h"
#include "timeline-output.h"
#include "timeline-time.h"

#include <algorithm>
#include <utility>

namespace XOS::AV {
namespace {

/**
 * @brief Use an independent queue so long exports cannot occupy preview preparation workers.
 * @return Executor owned by the component.
 */
Common::TaskRunner& ExportTasks() {
    static Common::TaskRunner tasks(2, 32);
    return tasks;
}

/**
 * @brief Publish a prepared edit with interleaved PCM and video frame timing.
 * @param path Final output file.
 * @param settings Encoder options and export control.
 * @param timeline Prepared edit to render.
 */
void Render(
    const std::filesystem::path& path,
    const CompositionSettings&   settings,
    Detail::Timeline&            timeline) {
    Detail::TimelineOutput output(
        path, timeline.Width(), timeline.Height(), timeline.HasAudio(), settings);
    const AVRational videoBase{1, settings.frame_rate_};
    const auto       videoCount = timeline.FrameCount();
    const auto       audioCount =
        timeline.HasAudio() ? av_rescale_q(videoCount, videoBase, Detail::kPcmTimeBase) : 0;
    std::int64_t       frame    = 0;  // Output video index.
    std::int64_t       sample   = 0;  // Next sample frame at 48 kHz.
    double             reported = 0;  // Last notified progress fraction.
    std::vector<float> mix(static_cast<std::size_t>(output.AudioBlock()) * kAudioChannelCount);
    while (frame < videoCount || sample < audioCount) {
        Detail::CheckStop(settings.control_.stop_);
        if (frame < videoCount &&
            (sample >= audioCount ||
             av_compare_ts(frame, videoBase, sample, Detail::kPcmTimeBase) <= 0)) {
            const auto picture = timeline.RenderFrame(frame);
            output.WriteVideo(picture.get(), frame++);
        } else {
            const auto count = std::min<std::int64_t>(output.AudioBlock(), audioCount - sample);
            auto block = std::span(mix).first(static_cast<std::size_t>(count) * kAudioChannelCount);
            timeline.RenderAudio(sample, block);
            output.WriteAudio(block, sample);
            sample += count;
        }
        const auto progress = std::min(0.99, static_cast<double>(frame) / videoCount);
        if (settings.control_.progress_ && progress - reported >= 0.01) {
            Detail::Report(settings.control_, progress);
            reported = progress;
        }
    }
    output.Finish(settings.control_);
}

}  // namespace

/**
 * @brief Add one cut or overlay to the edit.
 * @param clip Source trim, optional timeline placement and compositing settings.
 * @return This composition.
 */
Composition& Composition::AddVideo(const VideoClip& clip) {
    video_.push_back(clip);
    return *this;
}

/**
 * @brief Add an audio clip to the mix.
 * @param clip Source, placement, trim and gain.
 * @return This composition.
 */
Composition& Composition::AddAudio(const AudioClip& clip) {
    audio_.push_back(clip);
    return *this;
}

/**
 * @brief Append a whole file with default placement.
 * @param path Local video file.
 * @return This composition.
 */
Composition& Composition::Append(const std::filesystem::path& path) {
    return AddVideo({.path_ = path});
}

/**
 * @brief Prepare a seekable preview without opening an output file or device.
 * @param settings Decoder, canvas and processing settings.
 * @return Independent prepared timeline or validation error.
 */
Result<std::unique_ptr<CompositionPreview>> Composition::OpenPreview(
    const CompositionSettings& settings) const {
    return Detail::Run(Error::Code::INPUT, [&] {
        auto timeline = std::make_unique<Detail::Timeline>(video_, audio_, settings);
        return std::unique_ptr<CompositionPreview>(new CompositionPreview(std::move(timeline)));
    });
}

/**
 * @brief Prepare an independent preview on the background worker queue.
 * @param settings Owned preview settings.
 * @return Future containing the prepared preview or an error.
 */
std::future<Result<std::unique_ptr<CompositionPreview>>> Composition::OpenPreviewAsync(
    CompositionSettings settings) const {
    return Detail::RunAsync([composition = *this, settings = std::move(settings)] {
        return composition.OpenPreview(settings);
    });
}

/**
 * @brief Render and atomically publish the current edit as MP4.
 * @param output Final file path.
 * @param settings Decoder, canvas, and encoder settings.
 * @return Success or a typed error describing the failed operation.
 */
Result<> Composition::Export(
    const std::filesystem::path& output,
    const CompositionSettings&   settings) const {
    return Detail::Run(Error::Code::OUTPUT, [&] {
        if (output.empty() || settings.video_bit_rate_ <= 0) {
            throw Error{
                Error::Code::INVALID_ARGUMENT,
                "Export requires a destination and positive bitrate"};
        }
        Detail::Report(settings.control_, 0);
        Detail::Timeline timeline(video_, audio_, settings);
        Detail::CheckStop(settings.control_.stop_);
        Render(output, settings, timeline);
    });
}

/**
 * @brief Export an independent timeline snapshot on the worker queue.
 * @param output Owned destination file path.
 * @param settings Owned export settings.
 * @return Future with the export outcome.
 */
std::future<Result<>> Composition::ExportAsync(
    std::filesystem::path output,
    CompositionSettings   settings) const {
    return Detail::RunAsync(
        [composition = *this, output = std::move(output), settings = std::move(settings)] {
            return composition.Export(output, settings);
        },
        ExportTasks);
}

}  // namespace XOS::AV
