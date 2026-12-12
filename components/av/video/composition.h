/**
 * @file composition.h
 * @brief Provides a file-based editor timeline and one-call track muxing.
 */

#ifndef XOS_AV_VIDEO_COMPOSITION_H
#define XOS_AV_VIDEO_COMPOSITION_H

#include "../error.h"
#include "audio-clip.h"
#include "composition-settings.h"
#include "composition-preview.h"
#include "export-job.h"
#include "mux-options.h"
#include "video-clip.h"

#include <vector>

namespace XOS::AV {

/**
 * @brief Assemble video cuts, picture layers, and independently positioned audio.
 * @details Export() renders a constant-frame-rate MP4. Mux() preserves compressed packets.
 */
class Composition final {
public:

    /**
     * @brief Add a video clip at its requested time or append it to the timeline.
     * @param clip Source and range copied into the composition.
     * @return This composition for chaining.
     */
    Composition& AddVideo(const VideoClip& clip);

    /**
     * @brief Place an audio layer on the video timeline.
     * @param clip Source, placement, and gain copied into the composition.
     * @return This composition for chaining.
     */
    Composition& AddAudio(const AudioClip& clip);

    /**
     * @brief Append an entire source using the same defaults as AddVideo().
     * @param path Local source file.
     * @return This composition for chaining.
     */
    Composition& Append(const std::filesystem::path& path);

    /**
     * @brief Resolve and prepare an independent preview of the current edit.
     * @param settings Canvas size, frame rate, decode policy, and processing callbacks.
     * @return A snapshot for random-access video and mixed audio, or an input error.
     */
    Result<std::unique_ptr<CompositionPreview>> OpenPreview(
        const CompositionSettings& settings = {}) const;

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Prepare a preview snapshot off the caller's thread.
     * @param settings Configuration and callbacks copied into the task.
     * @return Future with the same result as OpenPreview().
     */
    std::future<Result<std::unique_ptr<CompositionPreview>>> OpenPreviewAsync(
        CompositionSettings settings = {}) const;
#endif

    /**
     * @brief Render the timeline and publish an MP4 after finalization.
     * @param output Destination file path.
     * @param settings Encoding, progress, and cancellation settings.
     * @return Success when the final file has been published, or the failed stage.
     */
    Result<> Export(const std::filesystem::path& output, const CompositionSettings& settings = {})
        const;

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Render a snapshot of the timeline on a background worker.
     * @param output Owned destination path.
     * @param settings Settings and callback copied into the task.
     * @return Future with the same result as Export().
     */
    std::future<Result<>> ExportAsync(
        std::filesystem::path output,
        CompositionSettings   settings = {}) const;

    /**
     * @brief Start an export with polling, progress and cancellation for UI callers.
     * @param output Owned destination path.
     * @param settings Encoding configuration and optional caller callbacks.
     * @return Job handle that can be polled or cancelled without waiting on the worker.
     */
    ExportJob StartExport(std::filesystem::path output, CompositionSettings settings = {}) const;
#endif

    /**
     * @brief Probe hardware MP4 encoding without creating a file.
     * @param settings Video options. Defaults to 1920 by 1080 when dimensions are unspecified.
     * @return Name of an encoder able to initialize, or an empty value when unavailable.
     */
    static Result<std::optional<std::string>> ProbeHardware(
        const CompositionSettings& settings = {});

    /**
     * @brief Combine one video track and one audio track without re-encoding.
     * @param video File containing the video track.
     * @param audio File containing the audio track.
     * @param output Path whose extension selects the output container.
     * @param options Track selection, offset, cancellation, and progress.
     * @return Success or an error for incompatible codecs, missing streams, or I/O.
     */
    static Result<> Mux(
        const std::filesystem::path& video,
        const std::filesystem::path& audio,
        const std::filesystem::path& output,
        const MuxOptions&            options = {});

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Combine compressed tracks on a background worker.
     * @param video Owned video source path.
     * @param audio Owned audio source path.
     * @param output Owned destination path.
     * @param options Track selection and callback copied into the task.
     * @return Future with the same result as Mux().
     */
    static std::future<Result<>> MuxAsync(
        std::filesystem::path video,
        std::filesystem::path audio,
        std::filesystem::path output,
        MuxOptions            options = {});
#endif

private:

    std::vector<VideoClip> video_;  ///< Sequential clips in append order.
    std::vector<AudioClip> audio_;  ///< Independently placed audio layers.
};

}  // namespace XOS::AV

#endif
