/**
 * @file av-tests.cc
 * @brief Exercises the preview, export, and hardware-probe entry points with generated media.
 */

#include <components/av/av.h>
#include <components/av/audio/audio.h>
#include <components/av/video/system-support.h>
#include <common/files/temporary-directory.h>

#include "../../components/av/video/timeline-output.h"
#include "../../components/av/video/media-input.h"
#include "../../components/av/video/frame-layout.h"

#if __has_include(<libavutil/hwcontext_drm.h>)
#include "../../components/av/video/linux/dma-buf-plane.h"
#endif

extern "C" {
#include <libavutil/hwcontext.h>
}

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace std::chrono_literals;
using namespace XOS::AV;

/**
 * @brief Report a failed expectation without relying on debug assertions.
 * @param passed Observed test predicate.
 * @param message Diagnostic shown on failure.
 */
void Require(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Access a valid AV result or report its diagnostic.
 * @param result Result whose value is transferred to the caller.
 * @return Successful payload when present.
 */
template <class T>
T Take(Result<T> result) {
    if (!result) {
        throw std::runtime_error(result.GetError().message_);
    }
    return std::move(result).GetValue();
}

/**
 * @brief Create two seconds of video, a reference tone and a copy with delayed audio.
 * @param directory Test workspace storing source.mp4, tone.wav and muxed.mkv.
 */
void MakeSources(const std::filesystem::path& directory) {
    using XOS::AV::Detail::TimelineOutput;
    constexpr int  kSize = 64;  // Square source images simplify color checks.
    constexpr int  kRate = 10;
    TimelineOutput output(
        directory / "source.mp4",
        kSize,
        kSize,
        false,
        {.encode_acceleration_ = Acceleration::SOFTWARE, .frame_rate_ = kRate});
    VideoFrame image{.width_ = kSize, .height_ = kSize, .stride_ = kSize * 4};
    image.pixels_.resize(kSize * kSize * 4);
    for (int frame = 0; frame < 2 * kRate; ++frame) {
        for (std::size_t pixel = 0; pixel < image.pixels_.size(); pixel += 4) {
            image.pixels_[pixel]     = frame < kRate ? 224 : 15;
            image.pixels_[pixel + 1] = 16;
            image.pixels_[pixel + 2] = frame < kRate ? 15 : 224;
            image.pixels_[pixel + 3] = 255;
        }
        output.WriteVideo(&image, frame);
    }
    output.Finish({});

    XOS::AudioWriter   sound(directory / "tone.wav");
    std::vector<float> pcm(48000 * 2);
    for (int i = 0; i < 48000; ++i) {
        const auto value =
            0.2f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 440.0 * i / 48000.0));
        pcm[2 * i] = pcm[2 * i + 1] = value;
    }
    sound.Write(pcm);
    sound.Finish();
    Take(
        Composition::MuxAsync(
            directory / "source.mp4",
            directory / "tone.wav",
            directory / "muxed.mkv",
            {.audio_delay_ = 150ms})
            .get());
}

/**
 * @brief Verify the decoded center pixel belongs to the expected color.
 * @param frame A decoded video frame.
 * @param blue True when expecting blue, false when expecting red.
 */
void CheckColor(const VideoFramePtr& frame, bool blue) {
    Require(frame != nullptr, "Expected a video picture");
    const auto offset = (frame->height_ / 2) * frame->stride_ + (frame->width_ / 2) * 4;
    Require(
        frame->pixels_[offset + (blue ? 2 : 0)] > 150 &&
            frame->pixels_[offset + (blue ? 0 : 2)] < 80,
        "Incorrect video picture");
}

#if __has_include(<libavutil/hwcontext_drm.h>)
/**
 * @brief Exercise the layout checks shared by EGL and Vulkan without opening a driver.
 */
void CheckDmaBufBounds() {
    Detail::DmaBufPlane  plane;
    AVDRMFrameDescriptor drm{};
    drm.nb_objects = 1;
    drm.objects[0] = {4, 40, 0};
    drm.nb_layers  = 1;
    drm.layers[0]  = {
        0x3231564e, 2, {{0, 0, 8}, {0, 24, 8}}
    };
    Require(
        plane.Read(&drm, 0, 7, 3) && plane.Read(&drm, 1, 4, 2), "Rejected an odd-sized NV12 image");
    drm.objects[0].size = 39;
    Require(!plane.Read(&drm, 1, 4, 2), "Accepted truncated interleaved chroma");
    drm.objects[0].size = 40;
    Require(
        !plane.Read(&drm, 0, 9, 1) && !plane.Read(&drm, 1, INT_MAX, INT_MAX),
        "Accepted an invalid plane extent");
    drm.nb_layers = 2;
    drm.layers[0] = {0x20203852, 1, {{0, 0, 8}}};
    drm.layers[1] = {0x38385247, 1, {{0, 24, 8}}};
    Require(plane.Read(&drm, 1, 4, 2), "Rejected a valid split NV12 frame");
    drm.layers[1].planes[0].object_index = 1;
    Require(!plane.Read(&drm, 1, 4, 2), "Accepted a missing DMA-BUF object");
    drm.nb_objects = AV_DRM_MAX_PLANES + 1;
    Require(!plane.Read(&drm, 0, 7, 3), "Accepted a malformed object count");
    drm.nb_objects      = 1;
    drm.nb_layers       = 1;
    drm.objects[0].size = 80;
    drm.layers[0]       = {
        0x30313050, 2, {{0, 0, 16}, {0, 48, 16}}
    };
    Require(
        plane.Read(&drm, 0, 7, 3, true) && plane.format_ == 0x20363152 &&
            plane.Read(&drm, 1, 4, 2, true) && plane.format_ == 0x32335247 &&
            !plane.Read(&drm, 0, 7, 3),
        "Incorrect P010 plane formats");
    drm.objects[0].size = 79;
    Require(!plane.Read(&drm, 1, 4, 2, true), "Accepted truncated P010 chroma");
    drm.objects[0].size = 80;
    drm.nb_layers       = 2;
    drm.layers[0]       = {0x20363152, 1, {{0, 0, 16}}};
    drm.layers[1]       = {0x32335247, 1, {{0, 48, 16}}};
    Require(
        plane.Read(&drm, 0, 7, 3, true) && plane.Read(&drm, 1, 4, 2, true),
        "Rejected valid split P010 planes");
    XOS::Detail::FfmpegPtr<AVFrame, av_frame_free> native(av_frame_alloc());
    Require(!!native, "Cannot allocate a native DRM test frame");
    native->width  = 7;
    native->height = 3;
    native->format = AV_PIX_FMT_DRM_PRIME;
    native->buf[0] = av_buffer_alloc(sizeof(drm));
    Require(native->buf[0] != nullptr, "Cannot allocate a DRM descriptor");
    native->data[0] = native->buf[0]->data;
    std::memcpy(native->data[0], &drm, sizeof(drm));
    Require(
        Detail::DmaBufPlane::Layout(*native) == AV_PIX_FMT_P010,
        "Native DRM frame without a hardware context lost its P010 layout");
    --native->buf[0]->size;
    try {
        static_cast<void>(Detail::DmaBufPlane::Layout(*native));
        throw std::runtime_error("Accepted truncated DRM descriptor");
    } catch (const Error& error) {
        Require(error.code_ == Error::Code::DECODE, "Incorrect DRM descriptor error");
    }
    drm.layers[1].planes[0].offset = 47;
    Require(!plane.Read(&drm, 1, 4, 2, true), "Accepted unaligned 16-bit chroma");
    drm.layers[1].planes[0] = {0, 48, 8};
    Require(!plane.Read(&drm, 1, 4, 2, true), "Accepted 8-bit pitch for P010");
}
#endif

/**
 * @brief Validate the exact last byte of odd, padded, reversed and truncated video planes.
 */
void TestFrameBounds() {
    auto release = [](AVFrame* frame) { av_frame_free(&frame); };
    std::unique_ptr<AVFrame, decltype(release)> frame(av_frame_alloc(), release);
    Require(!!frame, "Cannot allocate test frame");
    for (const auto format : {AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12, AV_PIX_FMT_P010, AV_PIX_FMT_RGBA,
                              AV_PIX_FMT_PAL8}) {
        av_frame_unref(frame.get());
        frame->format = format;
        frame->width = 65;
        frame->height = 33;
        Require(av_frame_get_buffer(frame.get(), 64) == 0, "Cannot allocate test planes");
        const auto valid = [&] { return XOS::AV::Detail::ValidFrameLayout(*frame); };
        Require(valid(), "Rejected padded odd-size frame");
        const auto stride = frame->linesize[0];
        frame->data[0] += (frame->height - 1) * stride;
        frame->linesize[0] = -stride;
        Require(valid(), "Rejected bottom-up frame");
        frame->data[0] -= (frame->height - 1) * stride;
        Require(!valid(), "Read before the start of a plane");
        frame->linesize[0] = std::numeric_limits<int>::min();
        Require(!valid(), "Accepted overflowing stride");
        frame->linesize[0] = 1;
        Require(!valid(), "Accepted undersized pitch");
        frame->linesize[0] = stride;
        const auto last = format == AV_PIX_FMT_YUV420P ? 2 : format == AV_PIX_FMT_RGBA ? 0 : 1;
        auto* buffer = av_frame_get_plane_buffer(frame.get(), last);
        Require(buffer && buffer->size, "Missing owner");
        frame->data[last] = buffer->data + buffer->size - 1;
        Require(!valid(), "Accepted truncated last plane");
        frame->data[last] = nullptr;
        Require(!valid(), "Accepted missing plane");
    }
}

/**
 * @brief Keep the original planes through seeks, storage switches and reader destruction.
 * @param source Generated 4:2:0 clip.
 */
void TestPresentation(const std::filesystem::path& source) {
    const auto incompatible = VideoReader::Open(
        source, {.acceleration_ = Acceleration::SOFTWARE, .output_ = FrameOutput::DIRECT});
    Require(!incompatible && incompatible.GetError().code_ == Error::Code::UNSUPPORTED,
            "Direct output accepted software decoding");
    auto reader = Take(
        VideoReader::Open(
            source,
            {.acceleration_ = Acceleration::SOFTWARE, .output_ = FrameOutput::PRESENTATION}));
    auto first = Take(reader->Read());
    Require(
        first && first->surface_ && first->pixels_.empty() && first->stride_ == 0 &&
            first->surface_->storage_ == VideoSurface::Storage::CPU &&
            first->surface_->format_ == VideoSurface::Format::I420 && first->surface_->planes_[0] &&
            first->surface_->planes_[2] && first->surface_->DecoderFrame(),
        "Expected retained YUV planes");
    Require(Take(reader->FrameAt(20ms)) == first, "Rewrapped an unchanged picture");
    const auto submitted = first->surface_->PresentToSurface();
    Require(!submitted && submitted.GetError().code_ == Error::Code::UNSUPPORTED,
            "CPU picture accepted native output submission");
    reader->SetFrameOutput(FrameOutput::RGBA);
    auto packed = Take(reader->RefreshFrame());
    Require(packed && packed->timestamp_ == first->timestamp_ && !packed->surface_,
            "Re-export moved the decoder cursor");
    CheckColor(packed, false);
    CheckColor(Take(reader->FrameAt(1300ms)), true);
    reader->SetFrameOutput(FrameOutput::YUV_PLANES);
    auto next = Take(reader->FrameAt(1200ms));
    reader->SetFrameOutput(FrameOutput::SHARED_RGBA);
    auto software = Take(reader->FrameAt(100ms));
    Require(software && software->surface_ && software->pixels_.empty() &&
                software->surface_->storage_ == VideoSurface::Storage::CPU,
            "A GPU output preference changed the software decoder's storage");
    CheckColor(Take(software->surface_->ReadRgba()), false);
    reader->SetFrameOutput(FrameOutput::DIRECT);
    const auto direct = reader->RefreshFrame();
    Require(!direct && direct.GetError().code_ == Error::Code::UNSUPPORTED,
            "Changing output to direct returned CPU storage");
    reader.reset();
    Require(next && next->surface_, "Lost plane output after seek");
    CheckColor(Take(next->surface_->ReadRgba()), true);
    const auto rgba = Take(first->surface_->ReadRgba());
    Require(
        rgba->timestamp_ == first->timestamp_ && rgba->duration_ == first->duration_ &&
            !rgba->surface_,
        "Readback lost timing or retained the decoder");
    CheckColor(rgba, false);
}

/**
 * @brief Verify timestamp selection, backward seeking, and transport controls.
 * @param source Generated two-second color video.
 */
void TestPreview(const std::filesystem::path& source) {
    auto reader =
        Take(VideoReader::OpenAsync(source, {.acceleration_ = Acceleration::SOFTWARE}).get());
    const auto first = Take(reader->Read());
    CheckColor(first, false);
    const auto later = Take(reader->FrameAt(1370ms));
    CheckColor(later, true);
    Require(
        later->timestamp_ == 1300ms, "FrameAt must return the frame covering the requested time");
    CheckColor(Take(reader->FrameAt(550ms)), false);
    Require(
        Take(reader->Read())->timestamp_ == 600ms, "Sequential read after seeking skipped a frame");
    Require(reader->Info().hardware_device_.empty(), "Forced software decoding used a device");

    using Event = VideoPlaybackEvent::Type;
    std::vector<Event>         events;
    std::optional<Error::Code> observedError;
    auto                       player = Take(VideoPlayer::OpenAsync(
                           source,
                           {.sound_ = false,
                                                  .on_event_ =
                                                      [&](const auto& event) {
                                    events.push_back(event.type_);
                                    if (event.error_) {
                                        observedError = event.error_->code_;
                                    }
                                }})
                           .get());
    Require(
        events == std::vector{Event::OPENING, Event::READY}, "Open callbacks were out of order");
    CheckColor(Take(player->Update()), false);
    Take(player->BeginScrub());
    const auto scrubbed = Take(player->ScrubTo(1370ms));
    CheckColor(scrubbed, true);
    Require(
        scrubbed->timestamp_ == 1300ms && player->GetState() == VideoPlayer::State::SCRUBBING,
        "Scrub did not decode the requested frame");
    Require(Take(player->ScrubTo(1150ms))->timestamp_ == 1100ms, "Reverse preview skipped a frame");
    Require(Take(player->RefreshFrame())->timestamp_ == 1100ms, "Refresh changed the preview");
    Take(player->EndScrub(1150ms));
    Require(
        Take(player->StepForward()) && player->Position() == 1200ms,
        "Frame step jumped past retained pictures");
    Require(
        Take(player->StepForward()) && player->Position() == 1300ms,
        "Frame step did not return to the decoder cursor");
    Require(
        Take(player->StepForward()) && player->Position() == 1400ms,
        "Frame step lost the lookahead after a reverse preview");
    Require(Take(player->ScrubTo(550ms))->timestamp_ == 500ms, "Backward scrub was inaccurate");
    Take(player->EndScrub(650ms));
    Require(
        events.back() == Event::SEEKED && player->GetState() == VideoPlayer::State::PAUSED,
        "Scrub completion did not restore the paused state");
    Require(
        Take(player->StepForward()) && player->CurrentFrame()->timestamp_ == 700ms,
        "Frame stepping skipped the next frame");
    Take(player->SeekBy(-200ms));
    Require(player->Position() == 500ms, "Relative seek was inaccurate");
    Take(player->Seek(1950ms));
    CheckColor(Take(player->Update()), true);
    Take(player->Play());
    std::this_thread::sleep_for(80ms);
    Take(player->Update());
    Require(player->GetState() == VideoPlayer::State::ENDED, "Player missed the end of video");
    Require(events.back() == Event::ENDED, "Playback end event was not sent");
    Take(player->Play());
    std::this_thread::sleep_for(60ms);
    Take(player->Pause());
    const auto paused = player->Position();
    Require(paused > 0ms && paused < 1s, "Replay did not resume from the beginning");
    Take(player->Update());
    Require(player->Position() == paused, "Paused player advanced");
    Take(player->Stop());
    Require(player->Position() == 0ms, "Stop did not rewind");
    player->SetLooping(true);
    Take(player->Seek(1950ms));
    Take(player->Play());
    std::this_thread::sleep_for(80ms);
    Take(player->Pause());
    Require(player->Position() == 2s, "Pausing at the end unexpectedly looped the player");
    Require(!player->Seek(-1ms) && !player->SetVolume(5), "Invalid transport settings accepted");
    Require(
        events.back() == Event::ERROR && observedError == Error::Code::INVALID_ARGUMENT,
        "Playback error callback lost its typed cause");

    auto missing = VideoPlayer::Open(source.parent_path() / "missing.mp4");
    Require(
        !missing && missing.GetError().code_ == Error::Code::FILE_IO,
        "Missing video is not a file error");
    const std::vector<std::byte> corrupt(128, std::byte{0x35});
    auto                         invalid = VideoPlayer::OpenSource(MediaSource::Memory(corrupt));
    Require(
        !invalid && invalid.GetError().code_ == Error::Code::PARSE,
        "Corrupt video is not a parse error");
}

/**
 * @brief Test compressed muxing and a two-cut, overlapping-audio timeline.
 * @param directory Test workspace holding generated sources.
 */
void TestExports(const std::filesystem::path& directory) {
    const auto source = directory / "source.mp4";
    const auto tone   = directory / "tone.wav";
    const auto muxed  = directory / "muxed.mkv";
    auto       joined = Take(VideoReader::Open(muxed));
    const auto first  = Take(joined->Read());
    Require(joined->Info().audio_track_.has_value(), "Mux output has no audio");
    Require(joined->Info().audio_start_ - first->timestamp_ == 150ms, "Mux lost audio delay");
    std::size_t packetFrames = 1;
    while (Take(joined->Read())) {
        ++packetFrames;
    }
    Require(packetFrames == 20, "Mux lost video frames");

    const auto  output = directory / "cut.mp4";
    Composition timeline;
    timeline.AddVideo({.path_ = source, .duration_ = 400ms})
        .AddVideo({.path_ = source, .start_ = 1200ms, .duration_ = 400ms})
        .AddAudio({.path_ = tone, .at_ = 200ms, .duration_ = 400ms})
        .AddAudio({.path_ = tone, .at_ = 200ms, .duration_ = 400ms, .gain_ = 0.5f});
    double progress = 0;
    Take(timeline
             .ExportAsync(
                 output,
                 {.decode_acceleration_ = Acceleration::SOFTWARE,
                  .encode_acceleration_ = Acceleration::SOFTWARE,
                  .frame_rate_          = 10,
                  .video_encoder_       = "mpeg4",
                  .control_ =
                      {.progress_ =
                           [&](double fraction) {
                               Require(
                                   fraction >= progress && fraction <= 1,
                                   "Invalid export progress");
                               progress = fraction;
                           }},
                  .process_video_ =
                      [](MediaTime at, VideoFramePtr picture) {
                          return at == 0ms ? VideoFramePtr{} : std::move(picture);
                      },
                  .process_audio_ =
                      [](MediaTime at, std::span<float> samples) {
                          if (at < 200ms) {
                              std::fill(samples.begin(), samples.end(), 0.0f);
                          }
                      }})
             .get());
    Require(progress == 1, "Export omitted completion progress");
    auto exported = Take(VideoReader::Open(output));
    Require(exported->Info().duration_ == 800ms, "Composition duration is incorrect");
    const auto opening = Take(exported->FrameAt(0ms));
    Require(
        opening && opening->pixels_[0] < 8 && opening->pixels_[2] < 8,
        "Video processing callback did not replace the opening frame");
    CheckColor(Take(exported->FrameAt(300ms)), false);
    CheckColor(Take(exported->FrameAt(500ms)), true);
    XOS::AudioReader   audio(output);
    std::vector<float> pcm(48000 * 2);
    const auto         count = audio.Read(pcm);
    Require(count >= 38400, "Export audio ended before picture");
    const auto rms = [&](int begin, int end) {
        double power = 0;
        for (auto i = begin * 2; i < end * 2; ++i) {
            power += pcm[i] * pcm[i];
        }
        return std::sqrt(power / ((end - begin) * 2));
    };
    Require(
        rms(2400, 7200) < 0.01 && rms(14400, 24000) > 0.17 && rms(31200, 36000) < 0.01,
        "PCM mix did not preserve audio placement and gain");

    XOS::Common::StopSource stop;
    const auto              originalLength = std::filesystem::file_size(output);
    const auto              cancelled      = timeline.Export(
        output,
        {
                              .encode_acceleration_ = Acceleration::SOFTWARE,
                              .control_ = {.stop_ = stop.get_token(), .progress_ = [&](double fraction) {
                             if (fraction > 0.15) {
                                 stop.request_stop();
                             }
                         }}
    });
    Require(
        !cancelled && cancelled.GetError().code_ == Error::Code::CANCELLED &&
            std::filesystem::file_size(output) == originalLength,
        "Cancelled export replaced its destination");
    const auto invalid = Composition::Mux(source, tone, directory / "missing" / "bad.mkv");
    Require(
        !invalid && invalid.GetError().code_ == Error::Code::OUTPUT, "Invalid output was accepted");
}

/**
 * @brief Compare overlapping layers, backward audio scrubs, and final export.
 * @param directory Test workspace holding the generated sources.
 */
void TestTimeline(const std::filesystem::path& directory) {
    const auto source = directory / "source.mp4";
    const auto tone   = directory / "tone.wav";
    const auto probed = Take(VideoReader::Probe(source));
    Require(
        probed.width_ == 64 && probed.duration_ == 2s && probed.hardware_device_.empty(),
        "Video inspection did not return independent metadata");

    Composition edit;
    edit.Append(source)
        .AddVideo({
            .path_          = source,
            .start_         = 1200ms,
            .duration_      = 400ms,
            .include_audio_ = false,
            .at_            = 200ms,
            .layer_         = 5,
            .placement_     = {.x_ = 0.5, .y_ = 0.25, .width_ = 0.5, .height_ = 0.5},
            .opacity_       = 0.5f
    })
        .AddAudio({.path_ = tone, .at_ = 100ms, .duration_ = 400ms, .gain_ = 0.5f});
    const CompositionSettings settings{
        .decode_acceleration_ = Acceleration::SOFTWARE,
        .encode_acceleration_ = Acceleration::SOFTWARE,
        .frame_rate_          = 10};
    auto preview = Take(edit.OpenPreviewAsync(settings).get());
    Require(preview->Duration() == 2s, "Short overlay extended the base edit");
    const auto mixed = Take(preview->FrameAt(300ms));
    Require(
        mixed && mixed->timestamp_ == 300ms && mixed->duration_ == 100ms,
        "Preview did not use the composed frame grid");
    Require(Take(preview->FrameAt(320ms)) == mixed, "Preview did not reuse a completed frame");
    const auto overlay = static_cast<std::size_t>(32 * mixed->stride_ + 48 * 4);
    const auto base    = static_cast<std::size_t>(32 * mixed->stride_ + 16 * 4);
    Require(
        mixed->pixels_[overlay] > 125 && mixed->pixels_[overlay] < 200 &&
            mixed->pixels_[overlay + 2] > 125 && mixed->pixels_[overlay + 2] < 200 &&
            mixed->pixels_[base] > 195 && mixed->pixels_[base + 2] < 60,
        "Overlay placement or linear opacity did not match the edit");
    CheckColor(Take(preview->FrameAt(600ms)), false);
    CheckColor(Take(preview->FrameAt(100ms)), false);
    Require(
        !Take(preview->FrameAt(2s)) && !preview->FrameAt(-1ms),
        "Unexpected preview result beyond the valid timeline");

    std::vector<float> samples(2048);
    Require(Take(preview->ReadAudio(200ms, samples)) == 1024, "Short audio preview block");
    const auto original = samples;
    Take(preview->ReadAudio(800ms, samples));
    Require(
        std::ranges::all_of(samples, [](float sample) { return sample == 0; }),
        "Audio preview has noise in a gap");
    Take(preview->ReadAudio(200ms, samples));
    Require(
        samples == original &&
            std::ranges::any_of(samples, [](float sample) { return sample > 0.07f; }),
        "Backward audio scrub changed the same mix block");
    Require(Take(preview->ReadAudio(2s, samples)) == 0, "Audio preview did not stop at EOF");

    const auto output = directory / "layered.mp4";
    auto       job    = edit.StartExport(output, settings);
    Take(job.Wait());
    const auto completed = job.Poll();
    Require(
        job.Progress() == 1 && completed && static_cast<bool>(*completed),
        "Completed job did not report finish and publication");
    auto exported = Take(VideoReader::Open(output, {.acceleration_ = Acceleration::SOFTWARE}));
    const auto rendered = Take(exported->FrameAt(300ms));
    const auto encoded  = static_cast<std::size_t>(32 * rendered->stride_ + 48 * 4);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        Require(
            std::abs(
                static_cast<int>(rendered->pixels_[encoded + channel]) -
                mixed->pixels_[overlay + channel]) <= 18,
            "Preview and export rendered different layer colors");
    }

    Composition gaps;
    gaps.AddVideo({.path_ = source, .duration_ = 100ms, .at_ = 300ms});
    auto       gapPreview = Take(gaps.OpenPreview(settings));
    const auto black      = Take(gapPreview->FrameAt(0ms));
    Require(
        black && black->pixels_[0] == 0 && black->pixels_[3] == 255,
        "A timeline gap is not opaque black");
    CheckColor(Take(gapPreview->FrameAt(300ms)), false);
    gaps.AddVideo({.path_ = source, .duration_ = 100ms, .placement_ = {.x_ = 0.9}});
    const auto invalid = gaps.OpenPreview(settings);
    Require(
        !invalid && invalid.GetError().code_ == Error::Code::INVALID_ARGUMENT,
        "Invalid overlay placement was accepted");
}

/**
 * @brief Verify both channels against the original tone and two 200 ms linear ramps.
 * @param mix Timeline audio from zero to its exact end.
 * @param source Tone samples beginning at the selected source trim.
 * @param first First audible sample frame on the timeline, after any track delay.
 * @param gain Expected amplitude between fades.
 */
void CheckFadedTone(
    std::span<const float> mix,
    std::span<const float> source,
    std::size_t            first,
    float                  gain) {
    constexpr std::size_t kRamp = XOS::kAudioSampleRate / 5;
    const auto            end   = mix.size() / 2;
    for (std::size_t frame = 0; frame < end; ++frame) {
        const auto elapsed = frame < first ? 0 : frame - first;
        const auto ramp    = std::min({elapsed, end - frame, kRamp});
        const auto scale   = gain * static_cast<float>(ramp) / static_cast<float>(kRamp);
        for (std::size_t channel = 0; channel < 2; ++channel) {
            const auto expected = source[elapsed * 2 + channel] * scale;
            Require(
                std::abs(mix[frame * 2 + channel] - expected) < 0.00001f,
                "Audio fade or trim differed from the expected sample gain");
        }
    }
}

/**
 * @brief Compare layered fades, random sample access and the encoded result.
 * @param directory Workspace with the two-color video and reference tone.
 */
void TestClipFades(const std::filesystem::path& directory) {
    const auto          source = directory / "source.mp4";
    const auto          tone   = directory / "tone.wav";
    const auto          output = directory / "fades.mp4";
    constexpr ClipFade  kFade{.in_ = 200ms, .out_ = 200ms};
    CompositionSettings settings{
        .decode_acceleration_ = Acceleration::SOFTWARE,
        .encode_acceleration_ = Acceleration::SOFTWARE,
        .frame_rate_          = 10};
    Composition edit;
    edit.AddVideo({.path_ = source, .duration_ = 800ms})
        .AddVideo({.path_ = source, .start_ = 1s, .duration_ = 600ms, .at_ = 100ms, .fade_ = kFade})
        .AddAudio({.path_ = tone, .at_ = 100ms, .start_ = 100ms, .gain_ = 0.5f, .fade_ = kFade});
    auto preview = Take(edit.OpenPreview(settings));
    CheckColor(Take(preview->FrameAt(100ms)), false);
    CheckColor(Take(preview->FrameAt(300ms)), true);
    CheckColor(Take(preview->FrameAt(700ms)), false);
    for (const auto at : {600ms, 200ms}) {
        const auto frame = Take(preview->FrameAt(at));
        Require(
            frame && frame->pixels_[0] > 125 && frame->pixels_[0] < 200 &&
                frame->pixels_[2] > 125 && frame->pixels_[2] < 200,
            "The midpoint of a picture fade did not blend both layers");
    }

    std::vector<float> original(48000 * 2);
    std::vector<float> mix(38400 * 2);
    Require(XOS::AudioReader(tone).Read(original) == 48000, "Incomplete reference tone");
    Require(Take(preview->ReadAudio(0ms, mix)) == 38400, "Incomplete faded preview");
    CheckFadedTone(mix, std::span(original).subspan(4800 * 2), 4800, 0.5f);
    std::array<float, 514> block{};
    for (const auto at : {650ms, 130ms}) {
        const auto offset = at.count() * 48 * 2;
        Require(
            Take(preview->ReadAudio(at, block)) == block.size() / 2 &&
                std::equal(block.begin(), block.end(), mix.begin() + offset),
            "Scrubbing changed the gain inside a fade");
    }

    // The encoder requests smaller blocks than the single preview read.
    std::size_t checked     = 0;
    settings.process_audio_ = [&](MediaTime, std::span<float> samples) {
        Require(
            checked + samples.size() <= mix.size() &&
                std::equal(samples.begin(), samples.end(), mix.begin() + checked),
            "Export and preview mixed different fades");
        checked += samples.size();
    };
    Take(edit.Export(output, settings));
    Require(checked == mix.size(), "The encoder skipped faded samples");
    const auto encoded = Take(VideoReader::Open(output, {.acceleration_ = Acceleration::SOFTWARE}));
    const auto picture = Take(encoded->FrameAt(200ms));
    const auto middle  = Take(preview->FrameAt(200ms));
    Require(
        picture && middle && std::abs(picture->pixels_[0] - middle->pixels_[0]) <= 18 &&
            std::abs(picture->pixels_[2] - middle->pixels_[2]) <= 18,
        "Export changed the color of a faded frame");

    // The embedded track in this fixture starts 150 ms after its picture.
    settings.process_audio_ = {};
    Composition embedded;
    embedded.AddVideo({
        .path_       = directory / "muxed.mkv",
        .duration_   = 750ms,
        .fade_       = kFade,
        .audio_gain_ = 0.25f,
        .audio_fade_ = kFade,
    });
    auto delayed = Take(embedded.OpenPreview(settings));
    Require(Take(delayed->ReadAudio(0ms, mix)) == 36000, "Incorrect embedded audio length");
    CheckFadedTone(std::span(mix).first(36000 * 2), original, 7200, 0.25f);
    const auto black = Take(delayed->FrameAt(0ms));
    Require(black && black->pixels_[0] == 0, "A full-canvas cut bypassed its fade");
    CheckColor(Take(delayed->FrameAt(200ms)), false);

    Composition muted;
    muted.AddVideo({
        .path_       = directory / "muxed.mkv",
        .duration_   = 400ms,
        .opacity_    = 0.5f,
        .fade_       = kFade,
        .audio_gain_ = 0,
    });
    const auto mutedPath = directory / "muted.mp4";
    Take(muted.Export(mutedPath, settings));
    Require(!Take(VideoReader::Probe(mutedPath)).audio_track_, "Muted source added an AAC track");
    const auto mutedPreview = Take(muted.OpenPreview(settings));
    const auto faded        = Take(mutedPreview->FrameAt(100ms));
    Require(
        faded && faded->pixels_[0] > 100 && faded->pixels_[0] < 135,
        "Picture fade did not multiply the clip opacity");
}

/**
 * @brief Reject invalid gains and fade lengths after resolving actual clip bounds.
 * @param directory Workspace with generated sources and a delayed embedded track.
 */
void TestFadeValidation(const std::filesystem::path& directory) {
    const auto source  = directory / "source.mp4";
    const auto invalid = [](const VideoClip& video, std::optional<AudioClip> audio = {}) {
        Composition edit;
        edit.AddVideo(video);
        if (audio) {
            edit.AddAudio(*audio);
        }
        const auto result = edit.OpenPreview();
        return !result && result.GetError().code_ == Error::Code::INVALID_ARGUMENT;
    };
    Require(
        invalid({
            .path_ = source, .fade_ = {.in_ = -1us}
    }) &&
            invalid({.path_ = source, .fade_ = {.in_ = 1s, .out_ = MediaTime::max()}}),
        "Negative or overflowing picture fades were accepted");
    Require(
        invalid({.path_ = source, .audio_gain_ = std::numeric_limits<float>::quiet_NaN()}) &&
            invalid({.path_ = source, .audio_gain_ = 4.1f}),
        "Invalid embedded audio gain was accepted");
    Require(
        invalid({
            .path_       = directory / "muxed.mkv",
            .duration_   = 500ms,
            .audio_fade_ = {.in_ = 200ms, .out_ = 200ms},
    }),
        "Embedded fades ignored a delayed stream start");
    Require(
        invalid(
            {.path_ = source, .duration_ = 300ms},
            AudioClip{.path_ = directory / "tone.wav", .at_ = 100ms, .fade_ = {.out_ = 201ms}}),
        "Audio fades exceeded the remaining timeline");
}

/**
 * @brief Check cancellation, coalescing and recovery when an effect keeps a frame in flight.
 * @param directory Test directory with local video and audio fixtures.
 */
void TestAsyncPreview(const std::filesystem::path& directory) {
    Composition edit;
    edit.Append(directory / "source.mp4").AddAudio({.path_ = directory / "tone.wav"});
    const auto         entered    = std::make_shared<std::promise<void>>();
    auto               processing = entered->get_future();
    std::promise<void> release;
    auto               gate    = release.get_future().share();
    auto               preview = Take(edit.OpenPreview(
        {.decode_acceleration_ = Acceleration::SOFTWARE,
                       .frame_rate_          = 10,
                       .process_video_ = [entered, gate](MediaTime at, VideoFramePtr picture) {
             if (at == 100ms) {
                 entered->set_value();
                 gate.wait_for(5s);
             }
             if (at == 400ms) {
                 throw std::runtime_error("Effect error for the test");
             }
             return picture;
         }}));
    auto               first   = preview->FrameAtAsync(100ms);
    Require(
        processing.wait_for(3s) == std::future_status::ready,
        "Preview did not render on its worker");
    auto audio = std::async(std::launch::async, [&] {
        std::array<float, 512> samples{};
        return Take(preview->ReadAudio(200ms, samples));
    });
    Require(
        audio.wait_for(2s) == std::future_status::ready && audio.get() == 256,
        "A running picture effect blocked PCM access");
    auto middle = preview->FrameAtAsync(200ms);
    auto last   = preview->FrameAtAsync(1400ms);
    for (auto* old : {&first, &middle}) {
        Require(
            old->wait_for(0s) == std::future_status::ready,
            "Superseded preview request remained pending");
        const auto outcome = old->get();
        Require(
            !outcome && outcome.GetError().code_ == Error::Code::CANCELLED,
            "Superseded request returned a stale picture");
    }
    release.set_value();
    CheckColor(Take(last.get()), true);
    const auto failed = preview->FrameAtAsync(400ms).get();
    Require(
        !failed && failed.GetError().code_ == Error::Code::INTERNAL,
        "Failed preview effect did not surface as a typed result");
    CheckColor(Take(preview->FrameAtAsync(600ms).get()), false);
    Require(!Take(preview->FrameAtAsync(2s).get()), "Asynchronous preview did not report EOF");

    const auto         closingEntered = std::make_shared<std::promise<void>>();
    auto               closingRunning = closingEntered->get_future();
    std::promise<void> closeRelease;
    auto               closeGate = closeRelease.get_future().share();
    auto               closing   = Take(edit.OpenPreview(
        {.decode_acceleration_ = Acceleration::SOFTWARE,
                         .process_video_ = [closingEntered, closeGate](MediaTime, VideoFramePtr picture) {
             closingEntered->set_value();
             closeGate.wait_for(5s);
             return picture;
         }}));
    auto               abandoned = closing->FrameAtAsync(0ms);
    Require(
        closingRunning.wait_for(3s) == std::future_status::ready,
        "Close test did not reach its effect");
    closing.reset();
    const bool cancelled = abandoned.wait_for(0s) == std::future_status::ready;
    closeRelease.set_value();
    Require(cancelled, "Closing a preview did not cancel its outstanding future");
    const auto result = abandoned.get();
    Require(
        !result && result.GetError().code_ == Error::Code::CANCELLED,
        "Closing a preview completed a stale frame");
}

/**
 * @brief Exercise rewind fallback on a local H.264 stream with no container index.
 * @param directory Test directory containing the generated MP4.
 */
void TestUnindexedVideo(const std::filesystem::path& directory) {
    XOS::AV::Detail::MediaInput input(directory / "source.mp4");
    const auto*                 video = input.Find(AVMEDIA_TYPE_VIDEO);
    Require(video != nullptr, "Generated fixture has no video");
    if (video->codecpar->codec_id != AV_CODEC_ID_H264) {
        return;
    }
    const auto              path = directory / "unindexed.h264";
    XOS::Detail::MediaMuxer raw(path, "h264");
    auto*                   track = avformat_new_stream(raw.Format(), nullptr);
    Require(
        track && avcodec_parameters_copy(track->codecpar, video->codecpar) >= 0,
        "Could not construct the raw H.264 fixture");
    track->codecpar->codec_tag = 0;
    track->time_base           = video->time_base;
    raw.Format()->flags |= AVFMT_FLAG_AUTO_BSF;
    raw.WriteHeader();
    XOS::Detail::FfmpegPtr<AVPacket, av_packet_free> packet(av_packet_alloc());
    Require(packet != nullptr, "Could not allocate an H.264 fixture packet");
    while (input.Read(packet.get())) {
        av_packet_rescale_ts(packet.get(), video->time_base, track->time_base);
        packet->stream_index = track->index;
        raw.WritePacket(packet.get());
    }
    raw.Finish();
    auto reader = Take(VideoReader::Open(path, {.acceleration_ = Acceleration::SOFTWARE}));
    CheckColor(Take(reader->FrameAt(3s)), true);
    Require(reader->AtEnd(), "Unindexed input did not reach EOF");
    CheckColor(Take(reader->FrameAt(350ms)), false);
    CheckColor(Take(reader->Read()), false);
}

/**
 * @brief Verify explicit cancellation, nonblocking polling, and safe publication.
 * @param directory Test workspace for generated media.
 */
void TestExportJob(const std::filesystem::path& directory) {
    Composition edit;
    edit.Append(directory / "source.mp4");
    const auto destination = directory / "cancel-job.mp4";
    {
        std::ofstream file(destination, std::ios::binary);
        file << "keep";
    }
    auto               entered    = std::make_shared<std::promise<void>>();
    auto               processing = entered->get_future();
    std::promise<void> release;
    auto               gate = release.get_future().share();
    auto               job  = edit.StartExport(
        destination,
        {.encode_acceleration_ = Acceleration::SOFTWARE,
                        .control_             = {.progress_ = [entered, gate](double fraction) {
             if (fraction > 0 && fraction < 1) {
                 entered->set_value();
                 gate.wait_for(5s);
             }
         }}});
    Require(processing.wait_for(3s) == std::future_status::ready, "Export did not begin encoding");
    Require(job.Progress() > 0 && !job.Poll(), "Pending export did not report live progress");
    job.Cancel();
    release.set_value();
    const auto result = job.Wait();
    Require(
        !result && result.GetError().code_ == Error::Code::CANCELLED && job.Progress() < 1,
        "Job cancellation did not return a cancelled status");
    std::ifstream file(destination, std::ios::binary);
    std::string   original;
    file >> original;
    Require(original == "keep", "Cancelled job replaced an existing destination");
}

/**
 * @brief Check build capabilities without initializing the audio or video devices.
 */
void TestCapabilities() {
    const auto caps = QueryCapabilities();
    Require(
        caps.video_decode_ && caps.mp4_export_ && caps.aac_export_,
        "The SDK capability query missed compiled media facilities");
}

/**
 * @brief Verify acceleration probing, strict mode, and software fallback.
 * @param directory Test workspace storing the generated video.
 */
void TestHardware(const std::filesystem::path& directory) {
    const auto source = directory / "source.mp4";
    const auto unsupported =
        Take(VideoReader::ProbeHardware(source, {.device_ = "not_a_video_device"}));
    Require(!unsupported, "Hardware probe accepted an unknown backend");
    const auto strict = VideoReader::Open(
        source, {.acceleration_ = Acceleration::REQUIRED, .device_ = "not_a_video_device"});
    Require(
        !strict && strict.GetError().code_ == Error::Code::UNSUPPORTED,
        "Strict hardware mode fell back");
    auto fallback = Take(VideoReader::Open(source, {.device_ = "not_a_video_device"}));
    CheckColor(Take(fallback->Read()), false);
    Require(fallback->Info().hardware_device_.empty(), "Fallback used an unknown hardware backend");

    const auto encoder = Take(Composition::ProbeHardware({.width_ = 640, .height_ = 360}));
    if (!encoder) {
        std::cout << "No usable hardware encoder on this host\n";
        return;
    }
    const auto output = directory / "hardware.mp4";
    Take(
        Composition()
            .AddVideo({.path_ = source, .duration_ = 300ms})
            .Export(
                output,
                {.encode_acceleration_ = Acceleration::REQUIRED,
                 .width_               = 640,
                 .height_              = 360,
                 .video_encoder_       = *encoder}));
    std::cout << "Hardware encoder: " << *encoder << '\n';
    const auto decoder = Take(VideoReader::ProbeHardware(output));
    if (decoder) {
        auto reader = Take(VideoReader::Open(output, {.acceleration_ = Acceleration::REQUIRED}));
        CheckColor(Take(reader->Read()), false);
        Require(
            reader->Info().hardware_device_ == *decoder, "Hardware decode changed after probing");
        reader->SetFrameOutput(FrameOutput::NATIVE);
        auto native = Take(reader->Read());
        Require(
            native && native->surface_ && native->pixels_.empty() &&
                native->surface_->storage_ != VideoSurface::Storage::CPU &&
                native->surface_->DecoderFrame(),
            "Native decoder output was downloaded");
        reader.reset();
        CheckColor(Take(native->surface_->ReadRgba()), false);
        const auto* ff = native->surface_->DecoderFrame();
        Require(ff->hw_frames_ctx, "Hardware frame has no owning device");
        const auto* pool = reinterpret_cast<const AVHWFramesContext*>(ff->hw_frames_ctx->data);
        VideoDecodeOptions shared{
            .acceleration_ = Acceleration::REQUIRED, .output_ = FrameOutput::NATIVE};
        Take(shared.UseHardwareDevice(pool->device_ref));
        auto second = Take(VideoReader::Open(output, shared));
        Take(shared.UseHardwareDevice(nullptr));
        auto reused = Take(second->Read());
        Require(reused && reused->surface_, "Reused device failed to deliver a native picture");
        const auto* reference = reused->surface_->DecoderFrame()->hw_frames_ctx;
        Require(
            reference && reinterpret_cast<const AVHWFramesContext*>(reference->data)->device_ctx ==
                             pool->device_ctx,
            "Decoder created a different device");
        std::cout << "Hardware decoder: " << *decoder << '\n';
    } else {
        std::cout << "No usable hardware decoder for the encoded stream\n";
    }
}

/**
 * @brief Exercise the real audio device and verify the audio-driven playback clock.
 * @param source Local video with a delayed audio track.
 */
void TestAudioDevice(const std::filesystem::path& source) {
    auto player = Take(VideoPlayer::Open(source, {.volume_ = 0.0f}));
    Take(player->Play());
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (player->Position() < 500ms && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
        Take(player->Update());
    }
    Require(
        player->Position() >= 500ms && player->GetState() == VideoPlayer::State::PLAYING,
        "Audio device did not drive playback beyond the delayed audio start");
    Take(player->Pause());
    Take(player->Seek(300ms));
    Take(player->Play());
    const auto seekDeadline = std::chrono::steady_clock::now() + 3s;
    while (player->Position() < 600ms && std::chrono::steady_clock::now() < seekDeadline) {
        std::this_thread::sleep_for(5ms);
        Take(player->Update());
    }
    Require(player->Position() >= 600ms, "Playback failed to resume after repositioning audio");
    Take(player->Stop());
}

/**
 * @brief Compare nonsequential drag previews to presentation timestamps from a linear decode.
 * @param source A short clip, preferably with reordered frames at open GOP boundaries.
 */
void TestIndexedScrubbing(const std::filesystem::path& source) {
    const VideoDecodeOptions options{
        .acceleration_ = Acceleration::SOFTWARE, .output_ = FrameOutput::PRESENTATION};
    auto                   reader = Take(VideoReader::Open(source, options));
    std::vector<MediaTime> times;
    while (auto picture = Take(reader->Read())) {
        times.push_back(picture->timestamp_);
    }
    Require(!times.empty() && reader->Info().duration_, "Expected a finite video fixture");
    auto player = Take(VideoPlayer::Open(source, {.decode_ = options, .sound_ = false}));
    for (const float fraction :
         {0.15f,
          0.21f,
          0.83f,
          0.76f,
          0.28f,
          0.59f,
          0.71f,
          0.46f,
          0.459f,
          0.458f,
          0.456f,
          0.457f,
          0.46f,
          0.47f,
          0.999f,
          0.996f}) {
        const auto time =
            std::chrono::duration_cast<MediaTime>(*reader->Info().duration_ * fraction);
        const auto upper    = std::upper_bound(times.begin(), times.end(), time);
        const auto frame    = Take(player->ScrubTo(time));
        const auto expected = upper == times.begin() ? std::nullopt : std::optional(*(upper - 1));
        const auto observed = frame ? std::optional(frame->timestamp_) : std::nullopt;
        if (observed != expected) {
            std::cerr << "At position " << time.count() << " us, expected "
                      << expected.value_or(MediaTime(-1)).count() << ", got "
                      << observed.value_or(MediaTime(-1)).count() << '\n';
            throw std::runtime_error("Scrub did not match linear playback");
        }
    }
}

}  // namespace

/**
 * @brief Run AV integration checks with temporary generated media.
 * @param argc Number of command-line arguments.
 * @param argv Optional --audio-device or --check-seeks PATH for an external clip.
 * @return Zero when all checks pass.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--check-seeks") {
            TestIndexedScrubbing(argv[2]);
            return 0;
        }
        auto temp = XOS::Common::TemporaryDirectory::Create();
        Require(static_cast<bool>(temp), "Could not make the test workspace");
        const auto& directory = temp.GetValue().Path();
        Require(
            XOS::Video::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED &&
                XOS::AV::IsCurrentSystemSupported() == XOS::Audio::IsCurrentSystemSupported(),
            "Video system support is missing");
        MakeSources(directory);
#if __has_include(<libavutil/hwcontext_drm.h>)
        CheckDmaBufBounds();
#endif
        TestFrameBounds();
        TestIndexedScrubbing(directory / "source.mp4");
        TestPresentation(directory / "source.mp4");
        TestPreview(directory / "source.mp4");
        TestExports(directory);
        TestTimeline(directory);
        TestClipFades(directory);
        TestFadeValidation(directory);
        TestAsyncPreview(directory);
        TestUnindexedVideo(directory);
        TestExportJob(directory);
        TestCapabilities();
        TestHardware(directory);
        if (argc == 2 && std::string_view(argv[1]) == "--audio-device") {
            TestAudioDevice(directory / "muxed.mkv");
            std::cout << "Audio device playback and seek passed\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
