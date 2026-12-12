/**
 * @file av-tests.cc
 * @brief Exercises the preview, export, and hardware-probe entry points with generated media.
 */

#include <components/av/av.h>
#include <components/av/audio/audio.h>
#include <components/video/system-support.h>
#include <common/files/temporary-directory.h>

#include "../../components/av/video/timeline-output.h"
#include "../../components/av/video/media-input.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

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
 * @brief Create two seconds of easily distinguished video and a reference tone.
 * @param directory Test workspace storing source.mp4 and tone.wav.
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
    Take(Composition::MuxAsync(source, tone, muxed, {.audio_delay_ = 150ms}).get());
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
    Take(Composition()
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

}  // namespace

/**
 * @brief Run AV integration checks with temporary generated media.
 * @param argc Number of command-line arguments.
 * @param argv Optional --audio-device flag enables the native output test.
 * @return Zero when all checks pass.
 */
int main(int argc, char** argv) {
    try {
        auto temp = XOS::Common::TemporaryDirectory::Create();
        Require(static_cast<bool>(temp), "Could not make the test workspace");
        const auto& directory = temp.GetValue().Path();
        Require(
            XOS::Video::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED &&
                XOS::AV::IsCurrentSystemSupported() == XOS::Audio::IsCurrentSystemSupported(),
            "Video system support is missing");
        MakeSources(directory);
        TestPreview(directory / "source.mp4");
        TestExports(directory);
        TestTimeline(directory);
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
