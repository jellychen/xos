/**
 * @file audio-tests.cc
 * @brief Verifies decode, conversion, metadata, mixing, and asynchronous streaming.
 */

#include "../../../common/functional/scope-exit.h"
#include "../../../components/av/audio/audio.h"
#include "../../../components/av/audio/audio-stream.h"
#include "../../../components/av/audio/audio-voice-slot.h"
#include "../../../components/av/audio/http-audio-source.h"
#include <net/core/error.h>
#include <net/protocol/http/downloader.h>
#include <net/protocol/http/request-options.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <latch>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <thread>

namespace XOS::Detail {

/**
 * @brief Coordinates a native render with a deliberately contended voice.
 */
class AudioMixerTestAccess final {
public:

    /**
     * @brief Render one device block while a control thread holds one voice.
     * @param mixer Mixer with two active fixture voices.
     * @param voice Active voice to protect during the render.
     * @param samples Device block receiving the mix.
     */
    static void
    RenderWithLockedVoice(AudioMixer& mixer, AudioVoiceId voice, std::span<float> samples) {
        auto* slot = mixer.FindVoice(voice);
        if (!slot) {
            throw std::runtime_error("Contention fixture has no active voice");
        }
        std::latch  locked(1);
        std::latch  finished(1);
        std::thread control([&] {
            const std::lock_guard lock(slot->mutex_);
            locked.count_down();
            finished.wait();
        });
        locked.wait();
        mixer.RenderDevice(samples);
        finished.count_down();
        control.join();
    }
};

}  // namespace XOS::Detail

namespace {
using namespace std::chrono_literals;

/**
 * @brief Fail the test when an invariant does not hold.
 * @param condition Required condition.
 * @param message Description of the expected behavior.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify that destruction invalidates one voice and clears undelivered progress.
 */
void TestDestroyVoice() {
    using State = XOS::AudioProgress::State;
    XOS::AudioContext audio(2);
    int               callbacks  = 0;
    const auto        onProgress = [&](const XOS::AudioProgress&) { ++callbacks; };
    auto              clip       = XOS::AudioBuffer::FromInterleaved({0.5f, 0.5f});
    const std::weak_ptr<const XOS::AudioBuffer> owner = clip;
    const auto                                  destroyed =
        audio.Mixer().Play(std::move(clip), {.loop_ = true, .on_progress_ = onProgress});
    const auto survivor =
        audio.Mixer().Play(XOS::AudioBuffer::FromInterleaved({0.25f, 0.25f}), {.loop_ = true});
    std::array<float, 2> output;
    audio.Mixer().Render(output);
    Expect(output == std::array{0.75f, 0.75f}, "Both voices should initially mix");
    Expect(
        audio.Destroy(destroyed) && owner.expired() && !audio.Status(destroyed) &&
            !audio.Resume(destroyed) && !audio.Destroy(destroyed),
        "A destroyed voice kept its handle or clip");
    audio.DispatchProgress();
    audio.Mixer().Render(output);
    Expect(
        callbacks == 0 && output == std::array{0.25f, 0.25f},
        "Destroy left audio or progress behind, or affected another voice");
    Expect(audio.Stop(survivor), "Could not stop the remaining voice");
    const auto stopped = audio.Status(survivor);
    Expect(
        stopped && stopped->state_ == State::STOPPED && audio.Destroy(survivor) &&
            !audio.Status(survivor),
        "A stopped voice did not retain status until destruction");

    XOS::AudioContext single(1);
    const auto        finished = single.Mixer().Play(
        XOS::AudioBuffer::FromInterleaved({0.25f, 0.25f}), {.on_progress_ = onProgress});
    single.Mixer().Render(output);
    const auto replacement =
        single.Mixer().Play(XOS::AudioBuffer::FromInterleaved({-0.25f, -0.25f}), {.loop_ = true});
    Expect(
        replacement != XOS::kInvalidAudioVoice && single.Destroy(finished),
        "Destroy could not discard a queued terminal notification");
    single.DispatchProgress();
    single.Mixer().Render(output);
    Expect(
        callbacks == 0 && output == std::array{-0.25f, -0.25f},
        "Queued progress survived destruction or changed a reused slot");
}

/**
 * @brief Verify shared mixing, routing, playhead control, clipping and slot reuse.
 */
void TestMixer() {
    // Use two clips with different rates of contribution to each output channel.
    XOS::AudioMixer mixer(2);
    const auto      clip = XOS::AudioBuffer::FromInterleaved({0.25f, 0.5f, 0.5f, 0.75f});
    const auto      bus  = mixer.CreateBus(0.5f);
    const auto      a    = mixer.Play(clip, {.bus_ = bus, .loop_ = true});
    const auto      b    = mixer.Play(clip, {.pan_ = -1});
    Expect(a != 0 && b != 0 && mixer.Play(clip) == 0, "Voice capacity was not enforced");

    // The first frames add through different group and pan gains.
    std::array<float, 6> output{};
    mixer.Render(output);
    Expect(
        output == std::array{0.375f, 0.25f, 0.75f, 0.375f, 0.125f, 0.25f},
        "Stereo mix, bus gain or loop was incorrect");
    Expect(!mixer.Position(b) && mixer.Position(a) == 1, "Voice playheads did not advance");

    // Pausing and seeking preserve the voice ID, and completion retires old handles.
    Expect(mixer.SetPaused(a, true), "Could not pause a live voice");
    mixer.Render(output);
    Expect(output == std::array<float, 6>{} && mixer.Position(a) == 1, "Paused voice advanced");
    Expect(
        mixer.Seek(a, 0) && mixer.SetPaused(a, false) && !mixer.Stop(b),
        "Seek, resume or stale handle check failed");
    Expect(mixer.SetBusGain(bus, 4) && mixer.SetMasterGain(4), "Gain update was rejected");
    mixer.Render(output);
    Expect(
        output == std::array{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        "Final mix should clamp at full scale");
}

/**
 * @brief Keep an independent voice audible when one control operation is delayed.
 */
void TestVoiceContention() {
    XOS::AudioMixer mixer(2);
    const auto blocked = mixer.Play(XOS::AudioBuffer::FromInterleaved({0.5f, 0.5f, 0.5f, 0.5f}));
    const auto ready = mixer.Play(XOS::AudioBuffer::FromInterleaved({0.25f, -0.25f, 0.1f, -0.1f}));
    std::array<float, 2> output;
    XOS::Detail::AudioMixerTestAccess::RenderWithLockedVoice(mixer, blocked, output);
    Expect(output == std::array{0.25f, -0.25f}, "One contended slot silenced another voice");
    Expect(
        mixer.Position(blocked) == 0 && mixer.Position(ready) == 1,
        "Playheads advanced incorrectly");
    Expect(mixer.Stats().contended_blocks_ == 1, "Missed voice was not counted");
    mixer.Render(output);
    Expect(output == std::array{0.6f, 0.4f}, "Contended voice did not resume");
}

/**
 * @brief Reclaim a failed voice with capacity one and no native or offline render calls.
 * @param directory Private temp directory for the missing input path.
 */
void TestFailedVoiceReclamation(const std::filesystem::path& directory) {
    XOS::AudioContext context(1);
    const auto        failed = context.PlayFile(directory / "absent.wav");
    Expect(failed != XOS::kInvalidAudioVoice, "Worker-backed voice could not be admitted");
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (!context.Mixer().VoiceError(failed) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    Expect(
        context.Mixer().VoiceError(failed) && !context.Mixer().Position(failed),
        "A failed worker still appeared active without rendering");
    const auto next = context.Mixer().Play(XOS::AudioBuffer::FromInterleaved({0.5f, 0.5f}));
    Expect(next != XOS::kInvalidAudioVoice && next != failed, "Failed voice kept the only slot");
    Expect(!context.SetVolume(failed, 0), "Finished handle could modify the replacement voice");
}

/**
 * @brief Generate stereo PCM for encoding tests.
 * @param frames Number of frames requested.
 * @return 48 kHz stereo test tone.
 */
std::vector<float> MakeTone(std::size_t frames) {
    // Different stereo amplitudes help identify channel and resampler mistakes.
    std::vector<float> samples(frames * XOS::kAudioChannelCount);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const auto point =
            static_cast<float>(frame) * 440 * 2 * std::numbers::pi_v<float> / XOS::kAudioSampleRate;
        samples[2 * frame]     = 0.6f * std::sin(point);
        samples[2 * frame + 1] = 0.4f * std::sin(point);
    }
    return samples;
}

/**
 * @brief Wait for a worker-backed test voice while rendering locally.
 * @param context Context used for offline mixing.
 * @param voice Active playback handle.
 * @return True if a non-silent PCM sample was emitted.
 */
bool DrainVoice(XOS::AudioContext& context, XOS::AudioVoiceId voice) {
    // Render only ready frames and allow the decoder worker to run between blocks.
    std::array<float, 2048> block{};
    bool                    heard    = false;
    const auto              deadline = std::chrono::steady_clock::now() + 5s;
    while (context.Mixer().Position(voice) && std::chrono::steady_clock::now() < deadline) {
        context.Mixer().Render(block);
        heard = heard ||
                std::ranges::any_of(block, [](float sample) { return std::abs(sample) > 0.1f; });
        std::this_thread::sleep_for(2ms);
    }
    Expect(!context.Mixer().Position(voice), "Asynchronous voice did not finish");
    return heard;
}

/**
 * @brief Render until the expected signal is observed rather than assuming worker timing.
 * @param context Offline audio context containing the active voice.
 * @param left Expected left-channel amplitude.
 */
void ExpectSignal(XOS::AudioContext& context, float left) {
    std::array<float, 512> block{};
    const auto             deadline = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < deadline) {
        context.Mixer().Render(block);
        if (std::abs(block[0] - left) < 0.005f) {
            return;
        }
        std::this_thread::sleep_for(1ms);
    }
    throw std::runtime_error("Expected signal was not emitted");
}

/**
 * @brief Fail a source with already-buffered samples and verify immediate retirement.
 */
void TestBufferedStreamFailure() {
    std::vector<std::byte> media;
    {
        XOS::AudioWriter writer(media, {.format_ = "wav"});
        writer.Write(MakeTone(8 * XOS::kAudioSampleRate));
        writer.Finish();
    }

    std::atomic<bool>        fail{};
    std::atomic<bool>        injected{};
    XOS::Detail::AudioStream stream(
        [&](Net::StopToken stop) {
            return std::make_unique<XOS::AudioReader>(
                media.size(),
                [&](std::uint64_t offset, std::span<std::byte> bytes) {
                    if (fail.load()) {
                        injected.store(true);
                        throw std::runtime_error("Injected playback input failure");
                    }
                    std::memcpy(bytes.data(), media.data() + offset, bytes.size());
                    return bytes.size();
                },
                std::nullopt,
                stop);
        },
        false,
        {});
    stream.Start();

    std::array<float, 512> block{};
    const auto             deadline = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < deadline && !stream.WorkerDone()) {
        if (stream.Mix(block, 1, 1) != 0) {
            fail.store(true);
        }
        std::this_thread::sleep_for(1ms);
    }
    Expect(injected.load(), "Buffered playback never requested more input after startup");
    Expect(stream.Error() && stream.IsFinished(), "A failed voice kept an active stream slot");
    Expect(stream.Mix(block, 1, 1) == 0, "A failed voice continued mixing buffered PCM");
}

/**
 * @brief Seek in a short voice after its decoder has reached EOF and while PCM remains.
 */
void TestSeekWithBufferedTail() {
    // The whole clip fits below the prebuffer threshold, so audible PCM requires decoder EOF.
    constexpr std::size_t kHalfFrames  = XOS::kAudioSampleRate / 50;
    constexpr auto        kHalfSamples = kHalfFrames * XOS::kAudioChannelCount;
    std::vector<float>    samples(2 * kHalfSamples, -0.5f);
    std::fill_n(samples.begin(), kHalfSamples, 0.5f);
    std::vector<std::byte> encoded;
    {
        XOS::AudioWriter writer(encoded, {.format_ = "wav"});
        writer.Write(samples);
        writer.Finish();
    }

    XOS::AudioContext audio(1);
    const auto        voice = audio.PlayMemory(std::move(encoded), {.start_paused_ = true});
    Expect(voice != XOS::kInvalidAudioVoice, "Could not start the short stream");
    const auto paused = audio.Status(voice);
    Expect(
        paused && paused->state_ == XOS::AudioProgress::State::PAUSED && paused->position_ == 0,
        "An initially paused voice did not expose its state");
    std::array<float, 512> block{};
    audio.Mixer().Render(block);
    Expect(
        std::ranges::all_of(block, [](float sample) { return sample == 0; }) && audio.Resume(voice),
        "An initially paused voice advanced before it was started");
    ExpectSignal(audio, 0.5f);
    for (int seek = 0; seek < 8; ++seek) {
        Expect(audio.Seek(voice, 0.02), "The worker rejected a seek with buffered tail samples");
        ExpectSignal(audio, -0.5f);
        Expect(audio.Seek(voice, 0), "The worker retired before serving a seek to the start");
        ExpectSignal(audio, 0.5f);
    }
    Expect(
        DrainVoice(audio, voice) && !audio.Seek(voice, 0),
        "A fully drained voice failed to retire");
    const auto finished = audio.Status(voice);
    Expect(
        finished && finished->state_ == XOS::AudioProgress::State::FINISHED && finished->duration_,
        "A finished voice lost its retained status");
    const auto replacement = audio.Mixer().Play(XOS::AudioBuffer::FromInterleaved({0.25f, 0.25f}));
    Expect(
        replacement != XOS::kInvalidAudioVoice && !audio.Status(voice) &&
            !audio.Status(XOS::kInvalidAudioVoice),
        "An unknown voice exposed another voice's status");
}

/**
 * @brief Exercise async memory ownership, mixing, playback control, seek and looping.
 * @param directory Private writable directory for the encoded fixture.
 */
void TestPlaybackControls(const std::filesystem::path& directory) {
    // A positive first second and negative tail identify old queued PCM after a seek.
    const auto         path = directory / "seek.wav";
    std::vector<float> samples(3 * XOS::kAudioSampleRate * XOS::kAudioChannelCount, -0.5f);
    std::fill_n(samples.begin(), XOS::kAudioSampleRate * XOS::kAudioChannelCount, 0.5f);
    {
        XOS::AudioWriter writer(path);
        writer.Write(samples);
        writer.Finish();
    }
    {
        XOS::AudioReader       reader(path);
        std::array<float, 256> block{};
        reader.Seek(2 * XOS::kAudioSampleRate);
        Expect(
            reader.Read(block) == block.size() / 2 && block.front() < -0.49f,
            "Decoder timestamp seek landed before the requested section");
        reader.Seek(0);
        Expect(
            reader.Read(block) == block.size() / 2 && block.front() > 0.49f,
            "Decoder rewind did not reset pending samples");
    }

    std::ifstream          source(path, std::ios::binary | std::ios::ate);
    std::vector<std::byte> encoded(static_cast<std::size_t>(source.tellg()));
    source.seekg(0);
    source.read(
        reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));

    // Enqueue two independently controlled voices using the same PCM program.
    using State = XOS::AudioProgress::State;
    XOS::AudioContext               context;
    std::vector<XOS::AudioProgress> progress;
    const auto                      local  = context.PlayFile(path, {.gain_ = 0.5f, .loop_ = true});
    const auto                      memory = context.PlayMemory(
        std::move(encoded),
        {.gain_ = 0.5f, .loop_ = true, .on_progress_ = [&](const XOS::AudioProgress& update) {
             progress.push_back(update);
             context.DispatchProgress();
         }});
    Expect(context.Pause(local) && context.Pause(memory), "Could not pause stream voices");
    context.DispatchProgress();
    Expect(
        !progress.empty() && progress.back().state_ == State::PAUSED,
        "Paused progress state was missing");

    Expect(
        context.Seek(memory, 2.1) && context.Seek(memory, 0.3) && context.Seek(memory, 2.0),
        "Rapid stream seeks were rejected");
    context.DispatchProgress();
    Expect(
        std::abs(progress.back().position_ - 2) < 0.0001,
        "Latest seek was not reflected in progress");
    Expect(context.Resume(memory), "Could not resume memory playback");
    ExpectSignal(context, -0.25f);
    Expect(context.SetVolume(memory, 0.25f), "Memory voice rejected a valid volume");
    ExpectSignal(context, -0.125f);

    // The file resumes at its own playhead and adds to the memory voice after its prebuffer.
    Expect(context.Resume(local), "Could not resume file playback");
    ExpectSignal(context, 0.125f);
    Expect(context.Stop(local), "Could not stop local playback");

    // The loop must return to the start after the negative tail, with wrapped progress.
    Expect(context.Seek(memory, 2.94), "Could not seek near the end of a looping stream");
    ExpectSignal(context, -0.125f);
    ExpectSignal(context, 0.125f);
    context.DispatchProgress();
    Expect(
        progress.back().position_ < 1 && progress.back().duration_ &&
            std::abs(*progress.back().duration_ - 3) < 0.001,
        "Progress did not wrap to the beginning of the loop");
    Expect(context.Stop(memory), "Could not stop memory playback");
    context.DispatchProgress();
    Expect(progress.back().state_ == State::STOPPED, "Stopped progress state was missing");
    const auto reports = progress.size();
    context.DispatchProgress();
    Expect(progress.size() == reports, "Terminal progress was delivered more than once");

    // A new voice can take the same slot before the host dispatches the first terminal event.
    XOS::AudioContext                 single(1);
    std::optional<XOS::AudioProgress> finished;
    const auto                        clip  = XOS::AudioBuffer::FromInterleaved({0.25f, 0.25f});
    const auto                        first = single.Mixer().Play(
        clip, {.on_progress_ = [&](const XOS::AudioProgress& update) { finished = update; }});
    std::array<float, 2> frame{};
    single.Mixer().Render(frame);
    Expect(single.Mixer().Play(clip) != 0, "Terminal callback held a reusable slot");
    single.DispatchProgress();
    Expect(
        finished && finished->voice_ == first && finished->state_ == State::FINISHED,
        "A reused slot lost its terminal progress");
}

/**
 * @brief Stress voice admission and cancellation while rendering on a separate thread.
 * @param directory Directory containing the seek audio fixture.
 */
void TestConcurrentControls(const std::filesystem::path& directory) {
    XOS::AudioContext            context(8);
    const auto                   path = directory / "seek.wav";
    std::atomic<bool>            stopping{};
    std::thread                  render([&] {
        std::array<float, 512> block{};
        while (!stopping.load(std::memory_order_relaxed)) {
            context.Mixer().Render(block);
            std::this_thread::sleep_for(1ms);
        }
    });
    const XOS::Common::ScopeExit join([&]() noexcept {
        stopping.store(true, std::memory_order_relaxed);
        render.join();
    });

    // Reuse a small voice pool repeatedly while seeking, pausing, and cancelling workers.
    for (int attempt = 0; attempt < 100; ++attempt) {
        auto       voice    = context.PlayFile(path, {.loop_ = true});
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (voice == XOS::kInvalidAudioVoice && std::chrono::steady_clock::now() < deadline) {
            context.Mixer().CollectFinished();
            std::this_thread::sleep_for(1ms);
            voice = context.PlayFile(path, {.loop_ = true});
        }
        Expect(voice != 0, "Cancelled voices permanently exhausted the mixer");
        Expect(
            context.Pause(voice) && context.Seek(voice, 1.25) && context.SetVolume(voice, 0.01f) &&
                context.Resume(voice),
            "Concurrent render invalidated an active loop");
        if (attempt % 4 == 0) {
            std::this_thread::sleep_for(2ms);
        }
        Expect(context.Stop(voice), "Concurrent rendering prevented stream cancellation");
    }
}

/**
 * @brief Verify metadata, duration, file and memory decoding, conversion and publication.
 * @param directory Isolated temporary directory for test outputs.
 */
void TestFiles(const std::filesystem::path& directory) {
    // Encode multiple chunks across an output frame boundary and request mono resampling.
    const auto input   = directory / u8"音频.wav";
    const auto samples = MakeTone(24000);
    {
        XOS::AudioWriter writer(
            input,
            {.sample_rate_ = 32000, .channel_count_ = 1, .tags_ = {{"title", "Audio test"}}});
        writer.Write(std::span(samples).first(1536));
        writer.Write(std::span(samples).subspan(1536));
        Expect(!std::filesystem::exists(input), "Previous or partial audio output was published");
        writer.Finish();
    }

    auto info = XOS::AudioReader::ReadInfoAsync(input).get();
    Expect(info.format_ == "wav" && info.tracks_.size() == 1, "Container metadata is wrong");
    Expect(
        info.tracks_[0].sample_rate_ == 32000 && info.tracks_[0].channels_ == 1,
        "Track layout or rate is wrong");
    Expect(
        info.tags_.at("title") == "Audio test" && info.duration_ &&
            std::abs(*info.duration_ - 0.5) < 0.001,
        "Tags or metadata duration did not round trip");

    const auto clip = XOS::AudioBuffer::DecodeFileAsync(input).get();
    Expect(clip->FrameCount() == 24000, "Decode or resampling lost audio at EOF");
    Expect(clip->Samples()[21] == clip->Samples()[20], "Mono was not copied to both channels");

    // Open the same input from memory and confirm the same decoded PCM length.
    std::ifstream          inputFile(input, std::ios::binary | std::ios::ate);
    std::vector<std::byte> encoded(static_cast<std::size_t>(inputFile.tellg()));
    inputFile.seekg(0);
    inputFile.read(
        reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    Expect(
        XOS::AudioBuffer::Decode(encoded)->FrameCount() == clip->FrameCount(),
        "Memory decoding did not match file decoding");

    // Convert incrementally into lossless and compressed containers.
    const auto flac = directory / "tone.flac";
    XOS::AudioWriter::ConvertFileAsync(input, flac).get();
    Expect(
        XOS::AudioBuffer::DecodeFile(flac)->FrameCount() == 24000, "FLAC round trip lost frames");
    const auto ogg    = directory / "tone.ogg";
    const auto vorbis = XOS::AudioWriter::HasEncoder("libvorbis") ? "libvorbis" : "vorbis";
    XOS::AudioWriter::ConvertFileAsync(input, ogg, {.encoder_ = vorbis}).get();
    XOS::AudioReader oggInput(ogg);
    Expect(oggInput.Info().tracks_.at(0).codec_ == "vorbis", "OGG Vorbis encoding failed");
    Expect(XOS::AudioBuffer::Decode(oggInput)->Duration() > 0.45, "OGG audio did not decode");

    const auto m4a = directory / "tone.m4a";
    XOS::AudioWriter::ConvertFileAsync(input, m4a).get();
    XOS::AudioReader aacInput(m4a);
    Expect(
        aacInput.Info().tracks_.at(0).codec_ == "aac" &&
            XOS::AudioBuffer::Decode(aacInput)->Duration() > 0.45,
        "M4A audio did not encode and decode");
    const auto             unseeked = XOS::AudioBuffer::DecodeFile(m4a);
    std::array<float, 256> again{};
    aacInput.Seek(313);
    Expect(
        aacInput.Read(again) == again.size() / 2 &&
            std::ranges::equal(again, unseeked->Samples().subspan(626, again.size())),
        "AAC seek near the start lost decoder preroll");

    const auto opus = directory / "tone.opus";
    XOS::AudioWriter::ConvertFileAsync(input, opus).get();
    XOS::AudioReader opusInput(opus);
    Expect(
        opusInput.Info().tracks_.at(0).codec_ == "opus" &&
            XOS::AudioBuffer::Decode(opusInput)->Duration() > 0.45,
        "Ogg Opus audio did not encode and decode");

    if (XOS::AudioWriter::HasEncoder("libmp3lame")) {
        const auto mp3 = directory / "tone.mp3";
        XOS::AudioWriter::ConvertFileAsync(input, mp3).get();
        XOS::AudioReader mp3Input(mp3);
        Expect(
            mp3Input.Info().tracks_.at(0).codec_ == "mp3" &&
                XOS::AudioBuffer::Decode(mp3Input)->Duration() > 0.45,
            "MP3 audio did not encode and decode");
    }

    // A progressive file voice and its open failures are reported on the mixer.
    XOS::AudioContext context;
    const auto        local = context.PlayFile(input);
    Expect(
        local != 0 && DrainVoice(context, local), "Asynchronous file playback produced no sound");
    const auto missing = context.PlayFile(directory / "missing.wav");
    Expect(
        missing != 0 && !DrainVoice(context, missing) && context.Mixer().VoiceError(missing),
        "Missing input did not report an asynchronous voice error");
}

/**
 * @brief Verify native PCM, encoded packets, and bounded destinations.
 * @param directory Local fixture and staging directory.
 */
void TestMediaPrimitives(const std::filesystem::path& directory) {
    // M4A rewrites container metadata on finish, exercising backward output seeks.
    const auto             tone = MakeTone(24000);
    std::vector<std::byte> encoded{std::byte{19}};
    XOS::AudioWriter memory(encoded, {.format_ = "ipod", .tags_ = {{"title", "Packet test"}}});
    memory.Write(tone);
    Expect(encoded == std::vector{std::byte{19}}, "Partial output replaced the memory destination");
    memory.Finish();
    memory.Finish();
    XOS::AudioReader input(encoded);
    Expect(
        input.Info().tags_.at("title") == "Packet test" &&
            input.Info().tracks_.front().can_decode_ &&
            !input.Info().tracks_.front().codec_config_.empty(),
        "Memory muxing or codec configuration did not round trip");
    bool rejectedOverlap = false;
    try {
        XOS::AudioWriter::Remux(input, encoded, {.format_ = "ipod"});
    } catch (const std::invalid_argument&) {
        rejectedOverlap = true;
    }
    Expect(rejectedOverlap, "Remux could invalidate the reader's borrowed memory");

    const auto first = input.ReadPacket();
    Expect(
        first && !first->data_.empty() && first->timestamp_ && *first->timestamp_ < 0us &&
            first->skip_samples_ > 0,
        "Encoded AAC packet lost its preroll data or signed timing");
    try {
        (void)input.ReadSample();
        Expect(false, "Changing the read representation silently discarded decoder state");
    } catch (const std::logic_error&) {
    }
    input.Rewind();
    const auto sample = input.ReadSample();
    Expect(
        sample && sample->frame_count_ > 0 && sample->sample_rate_ == 48000 &&
            sample->channel_count_ == 2 && sample->format_ == XOS::AudioSampleFormat::F32 &&
            sample->planar_ && sample->timestamp_ == 0us &&
            sample->data_.size() == sample->frame_count_ * 2 * sizeof(float),
        "Decoded native PCM lost its format, timing, or channel planes");
    input.SeekTimestamp(200ms);
    const auto near = input.ReadPacket();
    Expect(
        near && near->timestamp_ && *near->timestamp_ <= 200ms && *near->timestamp_ > 150ms,
        "Packet timestamp seek did not land at the nearby preceding packet");

    // A packet copy must preserve every compressed payload, including the first preroll packet.
    std::vector<std::byte> copied;
    XOS::AudioWriter::Remux(input, copied, {.format_ = "ipod"});
    XOS::AudioReader remuxed(copied);
    Expect(remuxed.Info().tags_.at("title") == "Packet test", "Remux discarded container tags");
    input.Rewind();
    std::size_t packets = 0;
    while (const auto expected = input.ReadPacket()) {
        const auto actual = remuxed.ReadPacket();
        Expect(
            actual && actual->data_ == expected->data_ &&
                actual->timestamp_ == expected->timestamp_ &&
                actual->skip_samples_ == expected->skip_samples_,
            "Remux changed encoded payload, timestamps, or gapless priming");
        ++packets;
    }
    Expect(packets > 10 && !remuxed.ReadPacket(), "Remux changed the audio packet count");

    std::vector<std::byte> callbacks;
    XOS::AudioWriter       output(
        [&](std::uint64_t offset, std::span<const std::byte> bytes) {
            if (offset + bytes.size() > callbacks.size()) {
                callbacks.resize(offset + bytes.size());
            }
            std::memcpy(callbacks.data() + offset, bytes.data(), bytes.size());
        },
        {.format_ = "wav", .sample_rate_ = 32000, .channel_count_ = 1});
    output.Write(tone);
    output.Finish();
    XOS::AudioReader callbackInput(
        callbacks.size(), [&](std::uint64_t offset, std::span<std::byte> bytes) {
            const auto count = std::min<std::size_t>(bytes.size(), 137);
            std::memcpy(bytes.data(), callbacks.data() + offset, count);
            return count;
        });
    const auto* track  = &callbackInput.Info().tracks_.front();
    const auto  native = callbackInput.ReadSample();
    Expect(
        native && native->sample_rate_ == 32000 && native->channel_count_ == 1 &&
            native->format_ == XOS::AudioSampleFormat::S16 && !native->planar_ &&
            native->data_.size() == native->frame_count_ * sizeof(std::int16_t),
        "Callback I/O or native mono format failed");
    std::vector<std::byte> nativeCopy;
    XOS::AudioWriter       nativeWriter(
        nativeCopy, {.format_ = "wav", .sample_rate_ = 32000, .channel_count_ = 1});
    nativeWriter.WriteSample(*native);
    nativeWriter.Finish();
    const auto roundTrip = XOS::AudioReader(nativeCopy).ReadSample();
    Expect(
        roundTrip && roundTrip->data_ == native->data_,
        "Native PCM write changed equal-rate, equal-layout samples");
    callbackInput.Rewind();
    Expect(
        track == &callbackInput.Info().tracks_.front() &&
            XOS::AudioBuffer::Decode(callbackInput)->FrameCount() == 24000,
        "Rewind invalidated track metadata or lost PCM");

    std::vector<std::byte> unchanged{std::byte{23}};
    bool                   limitExceeded = false;
    try {
        XOS::AudioWriter writer(unchanged, {.format_ = "wav"}, 512);
        writer.Write(tone);
        writer.Finish();
    } catch (const std::runtime_error&) {
        limitExceeded = true;
    }
    Expect(
        limitExceeded && unchanged == std::vector{std::byte{23}},
        "Output exceeded the memory limit or changed the previous destination");
    try {
        XOS::AudioWriter output(
            [](std::uint64_t, std::span<const std::byte>) {
                throw std::range_error("Sink failed");
            },
            {.format_ = "wav"});
        output.Write(tone);
        output.Finish();
        Expect(false, "Output callback failure was ignored");
    } catch (const std::range_error&) {
    }

    const auto source = directory / "tone.m4a";
    const auto target = directory / "copied.m4a";
    XOS::AudioWriter::RemuxFileAsync(source, target).get();
    Net::StopSource stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        XOS::AudioWriter::RemuxFileAsync(source, target, {.stop_ = stop.get_token()}).get();
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    Expect(
        cancelled && XOS::AudioReader(target).ReadPacket().has_value(),
        "Cancelled remux replaced the previous destination");
}

/**
 * @brief Exercise native planar input and a multichannel encoder destination.
 */
void TestMultichannel() {
    constexpr int    kChannels = 6;
    constexpr int    kFrames   = 2048;
    XOS::AudioSample source;
    source.planar_         = true;
    source.sample_rate_    = 48000;
    source.channel_count_  = kChannels;
    source.channel_layout_ = "5.1";
    source.format_         = XOS::AudioSampleFormat::S16;
    source.frame_count_    = kFrames;
    source.data_.resize(kChannels * kFrames * sizeof(std::int16_t));
    const auto valueAt = [](int channel) { return static_cast<std::int16_t>(250 * (channel + 1)); };
    for (int channel = 0; channel < kChannels; ++channel) {
        const auto value = valueAt(channel);
        for (int frame = 0; frame < kFrames; ++frame) {
            const auto offset = (channel * kFrames + frame) * sizeof(value);
            std::memcpy(source.data_.data() + offset, &value, sizeof(value));
        }
    }

    std::vector<std::byte> encoded;
    XOS::AudioWriter       writer(encoded, {.format_ = "wav", .channel_count_ = kChannels});
    writer.WriteSample(source);
    writer.Finish();
    XOS::AudioReader reader(encoded);
    Expect(
        reader.Info().tracks_.front().channels_ == kChannels,
        "Multichannel output lost its layout");
    std::size_t frames = 0;
    while (const auto sample = reader.ReadSample()) {
        Expect(
            sample->channel_count_ == kChannels && !sample->planar_,
            "Six-channel PCM was flattened or unexpectedly planar");
        for (int channel = 0; channel < kChannels; ++channel) {
            std::int16_t value{};
            std::memcpy(&value, sample->data_.data() + channel * sizeof(value), sizeof(value));
            Expect(value == valueAt(channel), "Multichannel sample order changed");
        }
        frames += sample->frame_count_;
    }
    Expect(frames == kFrames, "Native sample writing lost multichannel PCM frames");
}

/**
 * @brief Verify frame trimming, block processing, progress, and cancellation before publication.
 * @param directory Directory with the three-second seek fixture.
 */
void TestConversion(const std::filesystem::path& directory) {
    const auto  source    = directory / "seek.wav";
    const auto  target    = directory / "selected.wav";
    std::size_t processed = 0;
    std::size_t progress  = 0;
    XOS::AudioWriter::TranscodeFileAsync(
        source,
        target,
        {.first_frame_ = XOS::kAudioSampleRate + 313,
         .frame_count_ = 5003,
         .process_ =
             [&](std::span<float> pcm) {
                 for (auto& sample : pcm) {
                     sample *= -0.5f;
                 }
                 processed += pcm.size() / XOS::kAudioChannelCount;
             },
         .on_progress_ =
             [&](std::size_t completed) {
                 Expect(
                     completed == processed && completed > progress,
                     "Conversion progress is wrong");
                 progress = completed;
             }})
        .get();
    const auto clip = XOS::AudioBuffer::DecodeFile(target);
    Expect(
        progress == 5003 && clip->FrameCount() == 5003 &&
            std::abs(clip->Samples().front() - 0.25f) < 0.001f &&
            std::abs(clip->Samples().back() - 0.25f) < 0.001f,
        "Conversion did not trim and process the specified audio");

    Net::StopSource stop;
    bool            cancelled = false;
    try {
        XOS::AudioWriter::TranscodeFileAsync(
            source,
            target,
            {.on_progress_ = [&](std::size_t) { stop.request_stop(); }, .stop_ = stop.get_token()})
            .get();
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    Expect(
        cancelled && XOS::AudioBuffer::DecodeFile(target)->FrameCount() == 5003,
        "Cancelling conversion after a partial write changed the previous destination");

    // A late cut after 44.1-to-48 kHz resampling must keep the uninterrupted PCM phase.
    const auto ratePath = directory / "resampled-cut.wav";
    {
        XOS::AudioWriter writer(ratePath, {.sample_rate_ = 44100});
        writer.Write(MakeTone(3 * XOS::kAudioSampleRate));
        writer.Finish();
    }
    const auto             whole   = XOS::AudioBuffer::DecodeFile(ratePath);
    constexpr std::size_t  kStart  = 104313;
    constexpr std::size_t  kFrames = 3003;
    std::vector<std::byte> segment;
    XOS::AudioReader       reader(ratePath);
    XOS::AudioWriter::Transcode(
        reader,
        segment,
        {.output_      = {.format_ = "wav"},
         .first_frame_ = kStart,
         .frame_count_ = kFrames,
         .process_     = [&](std::span<float> pcm) {
             const auto expected = whole->Samples().subspan(
                 kStart * XOS::kAudioChannelCount, kFrames * XOS::kAudioChannelCount);
             Expect(std::ranges::equal(pcm, expected), "Late conversion cut changed the PCM phase");
         }});
    Expect(
        XOS::AudioBuffer::Decode(segment)->FrameCount() == kFrames,
        "Late conversion cut produced the wrong frame count");
}

/**
 * @brief Verify playback and metadata from a test HTTP(S) endpoint.
 * @param url URL provided by the external test server.
 */
void TestUrl(std::string_view url) {
    auto       result = XOS::AudioReader::ReadUrlInfoAsync(std::string(url));
    const auto info   = result.get();
    Expect(
        !info.tracks_.empty() && info.byte_size_ && *info.byte_size_ > 0,
        "No online audio metadata");

    XOS::AudioContext context;
    const auto        voice = context.PlayUrl(url);
    Expect(
        voice != 0 && DrainVoice(context, voice) && !context.Mixer().VoiceError(voice),
        "Net playback did not decode the HTTP resource");
}

/**
 * @brief Start playback before the server releases any bytes beyond the initial window.
 * @param root Local HTTP fixture URL.
 */
void TestHttpStartup(const std::string& root) {
    XOS::AudioContext audio;
    const auto        voice = audio.PlayUrl(root + "/fast-start");
    Expect(voice != XOS::kInvalidAudioVoice, "Could not queue the startup test voice");
    ExpectSignal(audio, 0.5f);
    Net::HttpDownloader control;
    static_cast<void>(control.DownloadToMemory(root + "/release-startup", {.timeout_ = 2s}));
    Expect(
        DrainVoice(audio, voice) && !audio.Mixer().VoiceError(voice),
        "The rest of the stream did not play after startup");
}

/**
 * @brief Replace two stalled byte reads with the newest position without waiting for the server.
 * @param root Local HTTP fixture URL.
 */
void TestHttpSeekWhileWaiting(const std::string& root) {
    XOS::AudioContext   audio;
    Net::HttpDownloader control;
    const auto          voice = audio.PlayUrl(root + "/seek-stall");
    Expect(voice != XOS::kInvalidAudioVoice, "Could not start the seek test voice");
    ExpectSignal(audio, 0.5f);
    const auto waitForRead = [&](int sequence) {
        const auto              url = root + "/seek-stall-waiting/" + std::to_string(sequence);
        std::array<float, 2048> block;
        const auto              until = std::chrono::steady_clock::now() + 2s;
        while (std::chrono::steady_clock::now() < until) {
            if (control.DownloadToMemory(url, {.timeout_ = 500ms}).body_ == "yes") {
                return;
            }
            audio.Mixer().Render(block);
            std::this_thread::sleep_for(2ms);
        }
        throw std::runtime_error("Obsolete HTTP seek did not advance to the next range");
    };
    waitForRead(1);
    Expect(audio.Seek(voice, 1.5), "First seek was not accepted during the stalled read");
    waitForRead(2);
    Expect(audio.Seek(voice, 3.0), "Latest seek was not accepted during the stalled read");

    std::array<float, 512> block;
    const auto             until = std::chrono::steady_clock::now() + 2s;
    while (std::chrono::steady_clock::now() < until) {
        audio.Mixer().Render(block);
        if (block.front() != 0.0f) {
            const auto position = audio.Mixer().Position(voice);
            Expect(
                block.front() == -0.5f && position &&
                    *position == 3 * XOS::kAudioSampleRate + block.size() / XOS::kAudioChannelCount,
                "Superseded seek emitted audio from the wrong position");
            return;
        }
        Expect(!audio.Mixer().VoiceError(voice), "Superseding a read failed the voice");
        std::this_thread::sleep_for(2ms);
    }
    throw std::runtime_error("Latest seek waited for a stalled range that was no longer needed");
}

/** @brief Verify reverse seeks hit the bounded range history without new waits or copies. */
void TestVideoRangeHistory() {
    int               requests = 0;
    std::vector<bool> waits;
    const auto        download = [&](std::string_view, const Net::RequestOptions& request) {
        ++requests;
        const auto header = std::ranges::find_if(
            request.headers_, [](const auto& entry) { return entry.first == "Range"; });
        Expect(header != request.headers_.end(), "Missing byte range");
        const auto offset = std::stoi(header->second.substr(6));
        const auto range = "bytes " + std::to_string(offset) + "-" + std::to_string(offset) + "/20";
        return Net::Response{
                   .status_  = 206,
                   .headers_ = {{"Content-Range", range}, {"ETag", "\"immutable\""}},
                   .body_    = std::string(1, static_cast<char>('a' + offset))
        };
    };
    XOS::Detail::HttpAudioSource source(download, "/range", {}, true, [&](bool active) {
        waits.push_back(active);
        if (!active) {
            throw std::runtime_error("An observer must not break the read");
        }
    });
    const auto                   read = [&](int offset) {
        std::byte byte{};
        Expect(
            source.Read(offset, std::span(&byte, 1)) == 1 &&
                byte == static_cast<std::byte>('a' + offset),
            "Incorrect cached byte");
    };
    for (int offset = 1; offset < 8; ++offset) {
        read(offset);
    }
    read(0);
    read(7);
    Expect(requests == 8 && waits.size() == 16, "Cached reverse seek refetched network data");
    read(8);
    read(1);
    Expect(requests == 10 && waits.size() == 20, "Range history exceeded its budget");
    for (std::size_t index = 0; index < waits.size(); ++index) {
        Expect(waits[index] == (index % 2 == 0), "Unbalanced network waits");
    }
}

/**
 * @brief Verify the whole-body cache shares its limit and returns capacity on close.
 */
void TestHttpCacheBudget() {
    const auto open = [] {
        auto download = [](std::string_view, const Net::RequestOptions&) {
            Net::Response response{.status_ = 200, .body_ = "audio"};
            // Reserve capacity without generating large test files or sending network traffic.
            response.body_.reserve(48 * 1024 * 1024);
            return response;
        };
        return std::make_unique<XOS::Detail::HttpAudioSource>(
            download, "/whole", Net::RequestOptions{});
    };
    auto first        = open();
    auto second       = open();
    bool backpressure = false;
    try {
        static_cast<void>(open());
    } catch (const Net::Error& error) {
        backpressure = error.Kind() == Net::ErrorKind::BACKPRESSURE;
    }
    Expect(backpressure, "Whole responses exceeded the shared audio memory budget");
    first.reset();
    const auto replacement = open();
    Expect(
        second->Size() == 5 && replacement->Size() == 5,
        "Closing a source did not return its response capacity");
}

/**
 * @brief Verify uninterrupted PCM across a held or timed-out byte range.
 * @param base Local HTTP fixture URL.
 * @param hold Whether the server waits for the client to release an in-flight response.
 * @param localPath Local WAV used to verify mixing during the hold.
 */
void TestHttpRebuffer(std::string_view base, bool hold, const std::filesystem::path& localPath) {
    using State                       = XOS::AudioProgress::State;
    constexpr auto        kHalfFrames = 2 * XOS::kAudioSampleRate;
    const std::string     root(base);
    State                 state = State::BUFFERING;
    std::optional<double> duration;
    std::size_t           frames = 0;
    XOS::AudioContext     context;
    auto                  downloader = std::make_shared<Net::HttpDownloader>();
    const auto            voice      = context.PlayUrlWithDownloader(
        downloader,
        root + (hold ? "/rebuffer" : "/range-timeout"),
        {.timeout_ = hold ? 5s : 400ms},
        {.on_progress_ = [&](const XOS::AudioProgress& progress) {
            state = progress.state_;
            if (progress.duration_) {
                duration = progress.duration_;
            }
        }});
    Expect(voice != XOS::kInvalidAudioVoice, "Could not open rebuffering test stream");
    const auto render = [&] {
        std::array<float, 2048> block;
        context.Mixer().Render(block);
        for (std::size_t index = 0; index < block.size(); index += XOS::kAudioChannelCount) {
            if (block[index] == 0.0f && block[index + 1] == 0.0f) {
                continue;
            }
            const float expected = frames < kHalfFrames ? 0.5f : -0.5f;
            Expect(
                block[index] == expected && block[index + 1] == expected,
                "A stalled range changed sample order or amplitude");
            ++frames;
        }
        context.DispatchProgress();
    };

    const auto deadline = std::chrono::steady_clock::now() + 5s;
    if (hold) {
        bool waiting = false;
        while (std::chrono::steady_clock::now() < deadline) {
            render();
            Expect(
                state != State::FAILED && state != State::FINISHED,
                "Remote stream ended before the held range");
            if (state == State::BUFFERING && frames > kHalfFrames &&
                downloader->DownloadToMemory(root + "/rebuffer-waiting", {.timeout_ = 1s}).body_ ==
                    "yes") {
                waiting = true;
                break;
            }
            std::this_thread::sleep_for(2ms);
        }
        if (!waiting) {
            throw std::runtime_error(
                "Range stall did not rebuffer after " + std::to_string(frames) + " frames");
        }
        const auto stalled  = frames;
        const auto position = context.Mixer().Position(voice);
        Expect(position && *position == stalled, "Buffering reported the wrong playhead");
        render();
        Expect(
            frames == stalled && state == State::BUFFERING &&
                context.Mixer().Position(voice) == position,
            "A held network range advanced the playhead");

        // The local WAV starts at 0.5 on both channels. Only the two local voices can mix here.
        std::ifstream input(localPath, std::ios::binary | std::ios::ate);
        Expect(input.tellg() > 0, "Could not open the local WAV fixture");
        std::vector<std::byte> bytes(static_cast<std::size_t>(input.tellg()));
        input.seekg(0);
        Expect(
            static_cast<bool>(input.read(
                reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))),
            "Could not load the local WAV into memory");
        const auto file   = context.PlayFile(localPath, {.gain_ = 0.25f});
        const auto memory = context.PlayMemory(std::move(bytes), {.gain_ = 0.5f});
        Expect(file != 0 && memory != 0, "Local voices could not start during a network hold");
        ExpectSignal(context, 0.375f);
        context.DispatchProgress();
        Expect(
            state == State::BUFFERING && context.Mixer().Position(voice) == position,
            "Local voices advanced the stalled network playhead");
        Expect(
            context.Destroy(file) && context.Destroy(memory), "Could not remove the local voices");

        static_cast<void>(
            downloader->DownloadToMemory(root + "/resume-rebuffer", {.timeout_ = 2s}));
    }

    while (state != State::FINISHED && std::chrono::steady_clock::now() < deadline) {
        render();
        Expect(state != State::FAILED, "An interrupted range ended playback");
        std::this_thread::sleep_for(2ms);
    }
    Expect(
        state == State::FINISHED && frames == 2 * kHalfFrames,
        "Playback did not resume with the original frame count");
    Expect(duration && *duration == 4.0, "Bounded startup probing lost the WAV duration");
}

/**
 * @brief Verify transient retry, remote seeking, resource changes and responsive cancellation.
 * @param base Local HTTP fixture URL without a trailing slash.
 * @param directory Directory containing the local seek fixture.
 */
void TestHttp(std::string_view base, const std::filesystem::path& directory) {
    const auto root = std::string(base);
    TestUrl(root + "/range");
    TestUrl(root + "/whole");
    TestUrl(root + "/capped");
    TestUrl(root + "/retry-tail");
    TestHttpStartup(root);
    TestHttpSeekWhileWaiting(root);
    TestHttpRebuffer(base, true, directory / "seek.wav");
    TestHttpRebuffer(base, false, directory / "seek.wav");
    TestHttpCacheBudget();
    TestVideoRangeHistory();

    {
        XOS::AudioContext context;
        const auto        voice = context.PlayUrl(root + "/range-becomes-whole");
        Expect(voice != XOS::kInvalidAudioVoice, "Could not queue the range-limit test voice");
        static_cast<void>(DrainVoice(context, voice));
        const auto error = context.Mixer().VoiceError(voice);
        Expect(static_cast<bool>(error), "A full response replaced an active byte range");
        try {
            std::rethrow_exception(error);
        } catch (const Net::Error& failure) {
            Expect(
                failure.Kind() == Net::ErrorKind::RESPONSE_TOO_LARGE,
                "The later range did not enforce its response body limit");
        }
    }

    {
        XOS::AudioContext context;
        const auto        voice = context.PlayUrl(root + "/retry-exhausted");
        Expect(
            voice != XOS::kInvalidAudioVoice && !DrainVoice(context, voice),
            "An exhausted request emitted audio");
        const auto error = context.Mixer().VoiceError(voice);
        Expect(static_cast<bool>(error), "An exhausted request lost its failure");
        const auto status = context.Status(voice);
        Expect(
            status && status->state_ == XOS::AudioProgress::State::FAILED && status->error_,
            "Polling did not report the terminal HTTP failure");
        try {
            std::rethrow_exception(error);
        } catch (const Net::Error& failure) {
            Expect(
                failure.Kind() == Net::ErrorKind::HTTP && failure.GetResponse() &&
                    failure.GetResponse()->status_ == 503,
                "An exhausted request lost its HTTP service error");
        }
    }

    const auto remote = directory / "remote.wav";
    XOS::AudioWriter::TranscodeUrlAsync(
        root + "/capped", remote, {.first_frame_ = 3 * XOS::kAudioSampleRate, .frame_count_ = 704})
        .get();
    const auto decoded = XOS::AudioBuffer::DecodeFile(remote);
    Expect(
        decoded->FrameCount() == 704 && decoded->Samples().front() < -0.49f,
        "Net-backed conversion missed the requested PCM range");

    // A failed range request is retried, including after a seek across several windows.
    {
        XOS::AudioContext context;
        const auto        voice = context.PlayUrl(root + "/retry");
        ExpectSignal(context, 0.5f);
        Expect(context.Seek(voice, 3), "Remote stream accepted no seek");
        ExpectSignal(context, -0.5f);
        Expect(!context.Mixer().VoiceError(voice), "Transient range failure ended playback");

        // Both encoded memory and file voices must mix with the same live HTTP voice.
        const auto             path = directory / "seek.wav";
        std::ifstream          input(path, std::ios::binary | std::ios::ate);
        std::vector<std::byte> bytes(static_cast<std::size_t>(input.tellg()));
        input.seekg(0);
        input.read(
            reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        const auto file   = context.PlayFile(path, {.gain_ = 0.25f, .start_paused_ = true});
        const auto memory = context.PlayMemory(std::move(bytes), {.gain_ = 0.4f});
        Expect(
            file != 0 && memory != 0 && context.SetVolume(voice, 0.2f),
            "Three-source mixer did not accept a voice or volume");
        const auto fileStatus = context.Status(file);
        Expect(
            fileStatus && fileStatus->state_ == XOS::AudioProgress::State::PAUSED,
            "The queued file did not remain paused during URL playback");
        ExpectSignal(context, 0.1f);
        Expect(context.Resume(file), "The queued file did not start");
        ExpectSignal(context, 0.225f);
        Expect(context.Pause(voice), "The URL voice could not pause");
        const auto urlStatus = context.Status(voice);
        Expect(
            urlStatus && urlStatus->state_ == XOS::AudioProgress::State::PAUSED &&
                context.SetVolume(voice, 0.1f),
            "The paused URL voice did not expose status or accept volume changes");
        ExpectSignal(context, 0.325f);
        Expect(context.Resume(voice), "The URL voice did not resume");
        ExpectSignal(context, 0.275f);
    }

    // A misbehaving server may return a new ETag even when If-Range was supplied.
    {
        XOS::AudioContext context;
        const auto        voice = context.PlayUrl(root + "/revision");
        DrainVoice(context, voice);
        const auto error = context.Mixer().VoiceError(voice);
        Expect(static_cast<bool>(error), "A changed resource was played across revisions");
        try {
            std::rethrow_exception(error);
        } catch (const std::runtime_error& failure) {
            Expect(
                std::string_view(failure.what()).find("changed during playback") !=
                    std::string_view::npos,
                "Changed resource did not report the validator mismatch");
        }
    }

    // Stop must return without waiting for a deliberately stalled network request.
    {
        XOS::AudioContext context;
        const auto        voice = context.PlayUrl(root + "/slow");
        std::this_thread::sleep_for(150ms);
        const auto start = std::chrono::steady_clock::now();
        Expect(context.Stop(voice), "Cancelled URL stayed active");
        Expect(
            std::chrono::steady_clock::now() - start < 250ms,
            "Stopping a stream waited for remote I/O");
    }

    // Application cancellation is a stopped voice even when the request never produced PCM.
    {
        auto                              downloader = std::make_shared<Net::HttpDownloader>();
        Net::StopSource                   stop;
        XOS::AudioContext                 context;
        std::optional<XOS::AudioProgress> terminal;
        using State      = XOS::AudioProgress::State;
        const auto voice = context.PlayUrlWithDownloader(
            downloader,
            root + "/slow",
            Net::RequestOptions{.stop_token_ = stop.get_token()},
            {.on_progress_ = [&](const XOS::AudioProgress& progress) {
                if (progress.state_ == State::FINISHED || progress.state_ == State::STOPPED ||
                    progress.state_ == State::FAILED) {
                    terminal = progress;
                }
            }});
        Expect(voice != 0 && context.Pause(voice), "Could not pause the cancellable HTTP voice");
        stop.request_stop();
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!terminal && std::chrono::steady_clock::now() < deadline) {
            context.DispatchProgress();
            std::this_thread::sleep_for(2ms);
        }
        Expect(
            terminal && terminal->state_ == State::STOPPED && !terminal->error_,
            "HTTP cancellation was reported as a natural finish or failure");
    }

    {
        XOS::AudioContext   audio(1);
        Net::HttpDownloader probe;
        int                 callbacks = 0;
        const auto          voice     = audio.PlayUrl(
            root + "/destroy-stall",
            {.on_progress_ = [&](const XOS::AudioProgress&) { ++callbacks; }});
        Expect(voice != XOS::kInvalidAudioVoice, "Could not queue the destruction test stream");
        const auto waitingDeadline = std::chrono::steady_clock::now() + 3s;
        bool       waiting         = false;
        while (!waiting && std::chrono::steady_clock::now() < waitingDeadline) {
            waiting =
                probe.DownloadToMemory(root + "/destroy-waiting", {.timeout_ = 1s}).body_ == "yes";
            if (!waiting) {
                std::this_thread::sleep_for(5ms);
            }
        }
        Expect(waiting, "The destruction test did not reach the blocked HTTP request");
        const auto start = std::chrono::steady_clock::now();
        Expect(
            audio.Destroy(voice) && !audio.Status(voice) &&
                std::chrono::steady_clock::now() - start < 250ms,
            "Destroy waited for blocked HTTP input or retained its handle");
        audio.DispatchProgress();
        Expect(callbacks == 0, "Destroy dispatched progress for cancelled HTTP input");

        const auto clip          = XOS::AudioBuffer::FromInterleaved({0.25f, 0.25f});
        const auto reuseDeadline = std::chrono::steady_clock::now() + 2s;
        auto       replacement   = XOS::kInvalidAudioVoice;
        while (replacement == XOS::kInvalidAudioVoice &&
               std::chrono::steady_clock::now() < reuseDeadline) {
            replacement = audio.Mixer().Play(clip);
            if (replacement == XOS::kInvalidAudioVoice) {
                std::this_thread::sleep_for(5ms);
            }
        }
        Expect(
            replacement != XOS::kInvalidAudioVoice,
            "A destroyed stream did not release its fixed mixer slot");
    }
}

/**
 * @brief Run silent playback through the real device while issuing typical host controls.
 * @param source Local audio fixture for worker-backed streaming.
 * @param duration Length of the device stress run.
 */
void TestDeviceSoak(const std::filesystem::path& source, std::chrono::seconds duration) {
    XOS::AudioContext     context(32);
    const auto            clip = XOS::AudioBuffer::FromInterleaved(std::vector<float>(514, 0.0f));
    constexpr std::size_t kClipVoices   = 16;
    constexpr std::size_t kStreamVoices = 6;
    std::array<XOS::AudioVoiceId, kClipVoices>   clips;
    std::array<XOS::AudioVoiceId, kStreamVoices> streams;
    for (auto& id : clips) {
        id = context.Mixer().Play(clip, {.loop_ = true});
        Expect(id != 0, "Could not reserve a clip for native stress playback");
    }
    for (auto& id : streams) {
        id = context.PlayFile(
            source,
            {.gain_ = 0.0f, .loop_ = true, .on_progress_ = [](const XOS::AudioProgress&) {}});
        Expect(id != 0, "Could not reserve a stream for native stress playback");
    }

    context.StartAsync().get();
    const auto  begin    = std::chrono::steady_clock::now();
    std::size_t tick     = 0;
    bool        reopened = false;
    while (std::chrono::steady_clock::now() - begin < duration) {
        const auto voice = clips[tick % clips.size()];
        Expect(
            context.SetVolume(voice, static_cast<float>(tick % 10) / 10.0f),
            "Native stress playback lost a clip");
        if (tick % 4 == 0) {
            context.DispatchProgress();
        }
        if (tick % 200 == 0) {
            auto& stream = streams[(tick / 200) % streams.size()];
            Expect(context.Stop(stream), "Native stress playback lost a stream");
            stream = context.PlayFile(source, {.gain_ = 0.0f, .loop_ = true});
            Expect(stream != 0, "Stopped streams exhausted the device stress mixer");
            context.Mixer().CollectFinished();
        }
        if (!reopened && std::chrono::steady_clock::now() - begin >= duration / 2) {
            auto closed = context.StopAsync();
            auto opened = context.StartAsync();
            closed.get();
            opened.get();
            reopened = true;
        }
        ++tick;
        std::this_thread::sleep_for(5ms);
    }

    const auto status = context.DeviceStatus();
    const auto stats  = context.Mixer().Stats();
    context.StopAsync().get();
    Expect(
        status.state_ == XOS::AudioDeviceStatus::State::RUNNING && status.reopen_attempts_ == 0,
        "Native stress playback reported an unexpected device fault");
    Expect(stats.device_blocks_ > 0, "Native stress playback did not receive audio requests");
    std::cout << "Native stress " << duration.count() << "s: " << stats.device_blocks_
              << " device blocks, " << stats.contended_blocks_ << " contention blocks, "
              << stats.stream_underruns_ << " stream underruns, " << tick << " control cycles\n";
}

}  // namespace

/**
 * @brief Run portable audio regressions, with optional HTTP and native device checks.
 * @param argc Number of command-line arguments.
 * @param argv Optional --url URL, --http ADDRESS, --device or --soak SECONDS arguments.
 * @return Zero when all selected checks pass.
 */
int main(int argc, char** argv) {
    std::filesystem::path directory;
    try {
        std::random_device random;
        const auto         candidate =
            std::filesystem::temp_directory_path() / ("nxr-audio-test-" + std::to_string(random()));
        Expect(
            std::filesystem::create_directory(candidate), "Could not create audio test directory");
        directory = candidate;

        TestMixer();
        TestDestroyVoice();
        TestVoiceContention();
        TestFailedVoiceReclamation(directory);
        TestBufferedStreamFailure();
        TestSeekWithBufferedTail();
        TestFiles(directory);
        TestMediaPrimitives(directory);
        TestMultichannel();
        TestPlaybackControls(directory);
        TestConversion(directory);
        TestConcurrentControls(directory);
        if (argc == 3 && std::string_view(argv[1]) == "--url") {
            TestUrl(argv[2]);
        }
        if (argc == 3 && std::string_view(argv[1]) == "--http") {
            TestHttp(argv[2], directory);
        }
        if (argc == 3 && std::string_view(argv[1]) == "--soak") {
            const std::string_view value(argv[2]);
            unsigned               seconds{};
            const auto [end, error] =
                std::from_chars(value.data(), value.data() + value.size(), seconds);
            Expect(
                error == std::errc{} && end == value.data() + value.size() && seconds >= 2,
                "The stress test requires a duration of at least two seconds");
            TestDeviceSoak(directory / "seek.wav", std::chrono::seconds(seconds));
        }
        if (argc == 2 && std::string_view(argv[1]) == "--device") {
            XOS::AudioContext context;
            auto              first  = context.StartAsync();
            auto              close  = context.StopAsync();
            auto              reopen = context.StartAsync();
            first.get();
            close.get();
            reopen.get();
            Expect(
                context.DeviceStatus().state_ == XOS::AudioDeviceStatus::State::RUNNING,
                "Async device commands ran out of order");
            const auto voice =
                context.Mixer().Play(XOS::AudioBuffer::FromInterleaved(MakeTone(2400)));
            std::this_thread::sleep_for(250ms);
            Expect(!context.Mixer().Position(voice), "Native output did not consume the voice");
            context.StopAsync().get();
            Expect(
                context.DeviceStatus().state_ == XOS::AudioDeviceStatus::State::CLOSED,
                "Async device shutdown did not publish its state");
        }
        std::filesystem::remove_all(directory);
        std::cout << "Audio tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        if (!directory.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(directory, ignored);
        }
        std::cerr << error.what() << '\n';
        return 1;
    }
}
