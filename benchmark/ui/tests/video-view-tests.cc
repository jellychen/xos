/**
 * @file video-view-tests.cc
 * @brief Verifies the optional native VideoView with generated local and HTTP media.
 */

#include <components/ui/view/controller/basic/video-view.h>
#include <components/ui/system-support.h>
#include <components/ui/builder/view-factory.h>
#include <components/ui/builder/layout-builder.h>
#include <components/ui/view/base/element-group.h>
#include <common/files/temporary-directory.h>

#include "../../../components/av/video/timeline-output.h"

#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

#if defined(XOS_TEST_VIDEO_METAL)
void CheckMetalRetirement(const std::filesystem::path& path);
void CheckMetalVideo(
    XOS::UI::VideoView&                        view,
    bool                                       blue,
    XOS::UI::VideoPlaybackStatus::Presentation expected,
    bool                                       enableImport = true);
#endif

namespace {

using namespace XOS::UI;
using namespace std::chrono_literals;
using State = VideoPlaybackStatus::State;

/**
 * @brief Fail a verification even in release builds.
 * @param condition Checked invariant.
 * @param message Diagnostic shown when the invariant fails.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Encode colored pictures to check both frame presentation and seeks.
 * @param path MP4 output path.
 * @param sound Whether to include a stereo AAC track.
 */
void MakeFixture(const std::filesystem::path& path, bool sound = false) {
    using namespace XOS::AV;
    XOS::AV::Detail::TimelineOutput output(
        path, 64, 64, sound, {.encode_acceleration_ = Acceleration::SOFTWARE, .frame_rate_ = 10});
    VideoFrame frame{.width_ = 64, .height_ = 64, .stride_ = 256, .opaque_ = true};
    frame.pixels_.resize(64 * 256);
    for (int index = 0; index < 20; ++index) {
        for (std::size_t pixel = 0; pixel < frame.pixels_.size(); pixel += 4) {
            frame.pixels_[pixel]     = index < 10 ? 214 : 16;
            frame.pixels_[pixel + 1] = 18;
            frame.pixels_[pixel + 2] = index < 10 ? 16 : 214;
            frame.pixels_[pixel + 3] = 255;
        }
        output.WriteVideo(&frame, index);
    }
    if (sound) {
        std::vector<float> samples(static_cast<std::size_t>(output.AudioBlock()) * 2);
        for (int position = 0; position < 96000; position += output.AudioBlock()) {
            const auto count = std::min(96000 - position, output.AudioBlock());
            output.WriteAudio(
                std::span(samples).first(static_cast<std::size_t>(count) * 2), position);
        }
    }
    output.Finish({});
}

/**
 * @brief Poll the detached viewport as a native frame host would.
 * @param view Video viewport to inspect.
 * @param until Predicate evaluated on each UI update.
 * @param message Failure diagnostic if the update never arrives.
 */
template <class Predicate>
void Pump(VideoView& view, Predicate until, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + 6s;
    do {
        view.PollPlayback();
        if (view.Status().error_) {
            throw std::runtime_error(view.Status().error_->message_);
        }
        if (until()) {
            return;
        }
        std::this_thread::sleep_for(8ms);
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error(message);
}

/**
 * @brief Check the presented image using a detached raster canvas.
 * @param view Already prepared viewport.
 * @param blue True for the second half of the fixture.
 */
void CheckPicture(VideoView& view, bool blue) {
    view.Layout({128, 96});
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(128, 96));
    Require(static_cast<bool>(surface), "Could not allocate raster surface");
    view.Paint(*surface->getCanvas());
    Require(view.Status().presentation_ == VideoPlaybackStatus::Presentation::RGBA,
            "A raster target did not consume RGBA pixels");
    SkPixmap pixmap;
    Require(surface->peekPixels(&pixmap), "Could not inspect the video viewport");
    const auto pixel = pixmap.getColor(64, 48);
    Require(
        blue ? SkColorGetB(pixel) > 130 && SkColorGetR(pixel) < 70
             : SkColorGetR(pixel) > 130 && SkColorGetB(pixel) < 70,
        "VideoView painted the wrong frame");
}

/**
 * @brief Close a source during OPENING and verify cancellation cannot call a retired observer.
 */
void CheckCloseDuringOpen() {
    using namespace XOS::AV;
    VideoView           view;
    auto                bytes   = std::make_shared<const std::vector<std::byte>>(32);
    const std::weak_ptr owner   = bytes;
    auto                entered = std::make_shared<std::promise<void>>();
    auto                ready   = entered->get_future();
    std::promise<void>  resume;
    auto                late = std::make_shared<std::atomic_bool>(false);
    view.Open(
        MediaSource::Memory(bytes),
        {.on_event_ =
             [entered, gate = resume.get_future().share(), late](const VideoPlaybackEvent& event) {
                 if (event.type_ == VideoPlaybackEvent::Type::OPENING) {
                     entered->set_value();
                     gate.wait_for(5s);
                 } else {
                     *late = true;
                 }
             }});
    bytes.reset();
    Pump(
        view,
        [&] { return ready.wait_for(0ms) == std::future_status::ready; },
        "The opening callback did not run");
    view.Close();
    resume.set_value();
    Pump(view, [&] { return owner.expired(); }, "A closed session retained the encoded source");
    Require(!late->load(), "A closed source notified the retired observer");
}

/** @brief Verify video blends with normal elements inside a cached parent. */
void CheckCompositing(const std::filesystem::path& path) {
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(
      <Flex width="100%" height="100%" background="#112233" tile-cache="true">
        <Flex width="64" height="48" margin="8">
          <VideoView id="video" width="100%" height="100%" object-fit="cover" />
          <View position="absolute" left="32" top="0" width="32" height="48"
                opacity="0.5" background="#00FF00" />
        </Flex>
      </Flex>)xml",
        {},
        error));
    Require(static_cast<bool>(root), "Could not build the mixed-layer layout");
    const auto video = std::dynamic_pointer_cast<VideoView>(root->FindViewById("video"));
    Require(static_cast<bool>(video), "Could not find the nested VideoView");
    video->OpenFile(path);
    Pump(*video, [&] { return video->Status().state_ == State::PAUSED; }, "Video did not load");
    root->Layout({96, 64});
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(96, 64));
    Require(static_cast<bool>(surface), "Could not allocate composition raster");
    const auto check = [&](bool blue) {
        root->Paint(*surface->getCanvas());
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "Could not read composition pixels");
        const auto plain   = pixels.getColor(20, 25);
        const auto blended = pixels.getColor(57, 25);
        const auto channel = blue ? SkColorGetB(blended) : SkColorGetR(blended);
        Require(
            (blue ? SkColorGetB(plain) : SkColorGetR(plain)) > 170 && channel > 85 &&
                channel < 130 && SkColorGetG(blended) > 120 && pixels.getColor(4, 25) == 0xFF112233,
            "Video clipping, layer order, or opacity did not match the view tree");
    };
    check(false);
    Require(video->Seek(1500ms), "Nested viewport rejected a seek");
    Pump(
        *video,
        [&] { return video->Status().position_ == 1500ms; },
        "Nested viewport did not seek");
    check(true);
}

/**
 * @brief Verify decoder policies on the hardware available to the test host.
 * @param path Generated video used for the decoder probe and XML playback.
 */
void CheckXmlAcceleration(const std::filesystem::path& path) {
    using namespace XOS::AV;
    Require(IsVideoViewSupported() != XOS::SystemSupport::UNSUPPORTED, "Missing VideoView backend");
    std::string error;
    std::vector<std::string> actions;
    auto                     software = std::dynamic_pointer_cast<VideoView>(BuildLayoutXml(
        R"xml(<VideoView src="video.mp4" hardware-acceleration="false" volume="0.25"
                on-loading="prepare" on-ready="show" on-paused="pause"/>)xml",
        {.directory_ = path.parent_path(),
                             .on_event_ = [&](std::string_view name, ViewEvent&) { actions.emplace_back(name); }},
        error));
    Require(static_cast<bool>(software), "Invalid software acceleration XML");
    Require(!software->SetAttribute("hardware-acceleration", "invalid"), "Invalid policy accepted");
    Require(software->HardwareAcceleration() == Acceleration::SOFTWARE, "Lost XML decoder policy");
    Pump(
        *software,
        [&] { return software->Status().state_ == State::PAUSED; },
        "Software decoder did not prepare the video");
    Require(
        actions == std::vector<std::string>{"prepare", "show", "pause"} &&
            software->Status().volume_ == 0.25f,
        "XML subscribers missed source startup or volume configuration");
    Require(
        software->Status().hardware_device_.empty(), "Forced software policy selected hardware");
    CheckPicture(*software, false);
    software->Close();
    Require(
        software->PresentationPolicy() == VideoPresentationPolicy::AUTO &&
            !software->SetAttribute("presentation", "bad"),
        "Invalid presentation accepted");
    for (const auto policy : {"gpu", "direct"}) {
        software->OpenFile(path);
        Require(software->SetAttribute("presentation", policy), "Rejected strict presentation");
        software->PollPlayback();
        Require(
            software->Status().state_ == State::FAILED && software->Status().error_ &&
                software->Status().error_->code_ == Error::Code::UNSUPPORTED,
            "A strict view allowed software decoding");
        software->Close();
    }

    auto probe = VideoReader::ProbeHardware(path);
    Require(static_cast<bool>(probe), "Could not probe decoder capabilities");
    VideoView strict;
    strict.OpenFile(path);
    Require(strict.SetAttribute("hardware-acceleration", "required"), "Strict policy was rejected");
    if (probe.GetValue()) {
        Pump(
            strict,
            [&] { return strict.Status().state_ == State::PAUSED; },
            "Strict hardware decoder did not prepare the video");
        Require(!strict.Status().hardware_device_.empty(), "Strict policy fell back to software");
    } else {
        const auto deadline = std::chrono::steady_clock::now() + 6s;
        while (strict.Status().state_ == State::LOADING &&
               std::chrono::steady_clock::now() < deadline) {
            strict.PollPlayback();
            std::this_thread::sleep_for(8ms);
        }
        Require(
            strict.Status().error_ && strict.Status().error_->code_ == Error::Code::UNSUPPORTED,
            "Hardware policy set after the source did not enforce hardware decoding");
    }
    Require(strict.SetAttribute("hardware-acceleration", "true"), "Boolean policy was rejected");
    strict.OpenFile(path);
    Pump(
        strict,
        [&] { return strict.Status().state_ == State::PAUSED; },
        "Automatic decoder policy did not prepare the video");
}

/**
 * @brief Check the common playback controls on the current source.
 * @param view View with a source ready to open.
 */
void CheckControls(VideoView& view) {
    Pump(view, [&] { return view.Status().state_ == State::PAUSED; }, "Video did not open paused");
    Require(view.Status().duration_ == 2s, "Video duration is incorrect");
    CheckPicture(view, false);
    Require(
        view.Seek(100ms) && view.Seek(700ms) && view.Seek(1500ms), "The view rejected valid seeks");
    Pump(view, [&] { return view.Status().position_ == 1500ms; }, "The latest seek did not settle");
    CheckPicture(view, true);
    view.BeginScrub();
    Pump(view, [&] { return view.Status().state_ == State::SCRUBBING; }, "Scrub did not begin");
    Require(view.ScrubTo(1600ms) && view.ScrubTo(450ms), "Drag previews were rejected");
    Pump(
        view,
        [&] { return view.Status().position_ == 1600ms; },
        "A drag discarded a ready preview");
    CheckPicture(view, true);
    Pump(
        view,
        [&] { return view.Status().position_ == 450ms; },
        "Newest drag preview did not settle");
    CheckPicture(view, false);
    Require(view.EndScrub(1350ms), "Final position was rejected");
    Pump(
        view,
        [&] { return view.Status().state_ == State::PAUSED && view.Status().position_ == 1350ms; },
        "Final drag position was inaccurate");
    CheckPicture(view, true);
    Require(view.ScrubTo(1800ms) && view.EndScrub(350ms), "Could not supersede a drag preview");
    Pump(
        view,
        [&] { return view.Status().state_ == State::PAUSED && view.Status().position_ == 350ms; },
        "Release waited for a stale preview");
    CheckPicture(view, false);
    view.SetMuted(true);
    Require(view.SetVolume(0.4f) && !view.SetVolume(8), "Invalid volume handling");
    view.SetLooping(false);
    view.Play();
    Pump(view, [&] { return view.Status().state_ == State::PLAYING; }, "Playback did not start");
    view.Pause();
    Pump(view, [&] { return view.Status().state_ == State::PAUSED; }, "Playback did not pause");
    view.Stop();
    Pump(view, [&] { return view.Status().position_ == 0ms; }, "Stop did not rewind");
    view.Replay();
    Pump(view, [&] { return view.Status().state_ == State::PLAYING; }, "Replay did not start");
    view.Close();
    Require(view.Status().state_ == State::EMPTY, "Close retained the previous session");
}

using Event = VideoView::Event;

/** @brief Exercise listener lifetime, worker isolation, seek completion and loop transitions. */
void CheckEvents(const std::filesystem::path& path) {
    VideoView          view;
    const auto         ui = std::this_thread::get_id();
    std::vector<Event> events;
    bool               valid  = true;
    int                seeked = 0;
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus& status) {
        valid &= ui == std::this_thread::get_id();
        events.push_back(event);
        if (event == Event::SEEKING) {
            valid &= status.requested_position_.has_value();
        } else if (event == Event::SEEKED) {
            ++seeked;
            valid &= !status.requested_position_ && status.frame_time_ &&
                     *status.frame_time_ <= status.position_;
        } else if (event == Event::PRESENTATION_CHANGED) {
            valid &= status.presentation_ == VideoPlaybackStatus::Presentation::RGBA;
        } else if (event == Event::READY) {
            throw std::runtime_error("Intentional listener failure");
        }
    });
    view.OpenFile(path);
    CheckControls(view);
    Require(
        valid && seeked == 5 && events.front() == Event::LOADING && events.back() == Event::CLOSED,
        "Invalid UI event order, thread, or number of committed seeks");
    for (const auto expected :
         {Event::READY,
          Event::PLAYING,
          Event::PAUSED,
          Event::SEEKING,
          Event::SCRUB_STARTED,
          Event::SCRUBBED,
          Event::POSITION,
          Event::FRAME,
          Event::PRESENTATION_CHANGED,
          Event::SETTINGS_CHANGED,
          Event::STOPPED,
          Event::REPLAYED}) {
        Require(std::ranges::find(events, expected) != events.end(), "A playback event was lost");
    }
    Require(
        std::ranges::find(events, Event::ERROR) == events.end(),
        "Cancellation was reported as failure");
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus& status) {
        events.push_back(event);
        if (event == Event::READY) {
            view.Close();
            valid &= status.state_ == State::PAUSED;
        }
    });
    view.OpenFile(path);
    Pump(view, [&] { return view.Status().state_ == State::EMPTY; }, "Closing in READY failed");
    Require(valid && events.back() == Event::CLOSED, "Stale events after close from callback");
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus&) { events.push_back(event); });
    view.OpenFile(path);
    view.SetLooping(true);
    Require(view.Seek(1950ms), "Seek during open failed");
    view.Play();
    Pump(view, [&] { return view.Status().loop_count_ != 0; }, "Player did not loop");
    Require(std::ranges::find(events, Event::LOOPED) != events.end(), "Missing loop event");
    view.SetLooping(false);
    Require(view.Seek(1950ms), "End seek failed");
    Pump(view, [&] { return view.Status().state_ == State::ENDED; }, "Video did not end");
    Require(std::ranges::find(events, Event::ENDED) != events.end(), "Missing end event");
    view.SetOnEvent({});
    const auto count = events.size();
    view.Close();
    Require(events.size() == count, "Listener remained after unsubscribe");

    // Replacing the source inside an error callback must suppress the retired event batch.
    bool parsed = false;
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus& status) {
        if (event == Event::ERROR && status.error_ &&
            status.error_->code_ == XOS::AV::Error::Code::PARSE) {
            view.OpenFile(path);
            parsed = status.state_ == State::FAILED && !status.buffering_;
        }
    });
    view.OpenMemory(std::vector<std::byte>(128, std::byte{0x35}));
    Pump(
        view,
        [&] { return parsed && view.Status().state_ == State::PAUSED; },
        "Corrupt memory input was misclassified or prevented recovery");
}

/** @brief Check notification order for a slow first response, timeout or malformed range. */
void CheckNetworkEvents(VideoView& view, std::string_view url, bool failure, bool slow) {
    std::vector<Event> events;
    bool               valid = true;
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus& status) {
        if (event == Event::BUFFERING) {
            valid &= status.buffering_;
        } else if (event == Event::BUFFERED) {
            valid &= !status.buffering_ && !status.error_;
        } else if (event == Event::BUFFER_FAILED || event == Event::ERROR) {
            valid &= !status.buffering_ && status.error_ &&
                     status.error_->code_ == XOS::AV::Error::Code::NETWORK;
        }
        events.push_back(event);
    });
    view.OpenUrl(url, slow ? 1500ms : 100ms);
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    while (view.Status().state_ == State::LOADING && std::chrono::steady_clock::now() < deadline) {
        view.PollPlayback();
        std::this_thread::sleep_for(5ms);
    }
    const auto count = [&](Event event) { return std::ranges::count(events, event); };
    Require(
        valid && count(Event::LOADING) == 1 && (!slow || count(Event::BUFFERING) == 1),
        "Missing or duplicated network wait notification");
    if (failure) {
        Require(
            view.Status().state_ == State::FAILED && count(Event::BUFFER_FAILED) == 1 &&
                count(Event::BUFFERED) == 0 && count(Event::ERROR) == 1 &&
                events[events.size() - 2] == Event::BUFFER_FAILED && events.back() == Event::ERROR,
            "Network failure should report buffer-failed followed by playback-error");
    } else {
        Require(
            view.Status().state_ == State::PAUSED && count(Event::BUFFERED) == 1 &&
                count(Event::BUFFER_FAILED) == 0 && count(Event::ERROR) == 0 &&
                std::ranges::find(events, Event::BUFFERED) <
                    std::ranges::find(events, Event::READY),
            "Network recovery was reported incorrectly");
    }
    view.SetOnEvent({});
    view.Close();
}

/** @brief Arm a slow range after preparation so the error is in the seek, not the open. */
void CheckRemoteSeek(VideoView& view, std::string_view url, const std::filesystem::path& marker) {
    view.SetHardwareAcceleration(XOS::AV::Acceleration::SOFTWARE);
    view.OpenUrl(url, 3s);
    Pump(
        view, [&] { return view.Status().state_ == State::PAUSED; }, "Could not open seek fixture");
    Require(view.Status().duration_.has_value(), "Seek test requires a finite clip");
    const auto         target = *view.Status().duration_ * 3 / 4;
    std::vector<Event> events;
    view.SetOnEvent([&](Event event, const VideoPlaybackStatus&) { events.push_back(event); });
    std::ofstream(marker).put('1');
    Require(view.ScrubTo(target), "Remote drag was rejected");
    Pump(view, [&] { return view.Status().buffering_; }, "Seek did not report a range wait");
    const auto count = [&](Event event) { return std::ranges::count(events, event); };
    if (url.ends_with("failure.mp4")) {
        const auto deadline = std::chrono::steady_clock::now() + 4s;
        while (!view.Status().error_ && std::chrono::steady_clock::now() < deadline) {
            view.PollPlayback();
            std::this_thread::sleep_for(4ms);
        }
        Require(
            view.Status().error_ && view.Status().error_->code_ == XOS::AV::Error::Code::NETWORK &&
                count(Event::BUFFER_FAILED) == 1 && count(Event::ERROR) == 1 &&
                !count(Event::BUFFERED) && view.Status().frame_time_.has_value(),
            "Failed seek did not retain the last good frame and network cause");
    } else {
        const auto cancel = url.ends_with("cancel.mp4");
        const auto start  = std::chrono::steady_clock::now();
        if (cancel) {
            Require(view.EndScrub(0ms), "Could not supersede blocked range");
        }
        Pump(
            view,
            [&] { return !view.Status().buffering_ && !view.Status().requested_position_; },
            "Remote seek did not settle");
        Require(
            view.Status().position_ == (cancel ? XOS::AV::MediaTime{} : target) &&
                count(Event::BUFFERED) == 1 && !count(Event::BUFFER_FAILED) &&
                !count(Event::ERROR) && count(cancel ? Event::SEEKED : Event::SCRUBBED) == 1,
            "Recovery returned a stale frame or notified a spurious failure");
        if (cancel) {
            Require(
                std::chrono::steady_clock::now() - start < 1s && !count(Event::SCRUBBED),
                "Seek waited for the cancelled network transfer");
        }
    }
    view.SetOnEvent({});
    view.Close();
}

}  // namespace

/**
 * @brief Run playback smoke checks or produce the HTTP test fixture.
 * @param argc Argument count.
 * @param argv Optional --make-fixture PATH or --url MEDIA_URL.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 3 && (std::string_view(argv[1]) == "--make-fixture" ||
                          std::string_view(argv[1]) == "--make-sound-fixture")) {
            MakeFixture(argv[2], std::string_view(argv[1]) == "--make-sound-fixture");
            return 0;
        }
        auto view = std::dynamic_pointer_cast<VideoView>(ViewFactory{}.Create("VideoView"));
        Require(static_cast<bool>(view), "VideoView is not registered as a UI component");
        if (argc == 4 && std::string_view(argv[1]) == "--url-seek") {
            CheckRemoteSeek(*view, argv[2], argv[3]);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--url") {
            view->OpenUrl(argv[2]);
            CheckControls(*view);
            using namespace XOS::AV;
            using Type = VideoPlaybackEvent::Type;
            std::vector<Type> stages;
            auto              opened = VideoPlayer::OpenSource(
                MediaSource::Url(argv[2]), {.on_event_ = [&](const VideoPlaybackEvent& event) {
                    stages.push_back(event.type_);
                }});
            Require(
                opened &&
                    stages ==
                        std::vector{Type::OPENING, Type::BUFFERING, Type::BUFFERED, Type::READY},
                "AV input wait and recovery were not coalesced during open");
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--url-slow") {
            CheckNetworkEvents(*view, argv[2], false, true);
            bool cancelled = false;
            bool stale     = false;
            view->SetOnEvent([&](Event event, const VideoPlaybackStatus&) {
                if (event == Event::BUFFERING) {
                    view->Close();
                    cancelled = true;
                } else if (
                    event == Event::BUFFERED || event == Event::BUFFER_FAILED ||
                    event == Event::ERROR) {
                    stale = true;
                }
            });
            view->OpenUrl(argv[2]);
            Pump(*view, [&] { return cancelled; }, "A network wait could not be cancelled");
            std::this_thread::sleep_for(250ms);
            Require(
                !view->PollPlayback() && !stale && view->Status().state_ == State::EMPTY,
                "A retired HTTP session notified the next view");
            view->SetOnEvent({});
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--url-error") {
            CheckNetworkEvents(
                *view, argv[2], true, std::string_view(argv[2]).ends_with("slow-error.mp4"));
            using namespace XOS::AV;
            std::optional<Error::Code> reported;
            std::vector<VideoPlaybackEvent::Type> stages;
            auto                                  player = VideoPlayer::OpenSource(
                MediaSource::Url(argv[2], 100ms),
                {.on_event_ = [&](const VideoPlaybackEvent& event) {
                    stages.push_back(event.type_);
                    if (event.error_) {
                        reported = event.error_->code_;
                    }
                }});
            using Type = VideoPlaybackEvent::Type;
            Require(
                stages ==
                    std::vector{Type::OPENING, Type::BUFFERING, Type::BUFFER_FAILED, Type::ERROR},
                "AV range failure was not delivered once in order");
            Require(
                !player && player.GetError().code_ == Error::Code::NETWORK &&
                    reported == Error::Code::NETWORK,
                "HTTP failure did not reach the AV result and listener as a network error");
            return 0;
        }
        auto temp = XOS::Common::TemporaryDirectory::Create();
        Require(static_cast<bool>(temp), "Could not create fixture directory");
        const auto path = temp.GetValue().Path() / "video.mp4";
        MakeFixture(path);
#if defined(XOS_TEST_VIDEO_METAL)
        if (argc == 2 && std::string_view(argv[1]) == "--metal") {
            CheckMetalRetirement(path);
            using XOS::AV::Acceleration;
            for (const bool hardware : {false, true}) {
                view->SetPresentationPolicy(VideoPresentationPolicy::COMPATIBLE);
                view->SetHardwareAcceleration(
                    hardware ? Acceleration::REQUIRED : Acceleration::SOFTWARE);
                view->Open(XOS::AV::MediaSource::File(path));
                Pump(
                    *view,
                    [&] { return view->Status().state_ == State::PAUSED; },
                    "Metal open failed");
                Require(
                    hardware == !view->Status().hardware_device_.empty(),
                    "Decoder did not match policy");
                using Path          = VideoPlaybackStatus::Presentation;
                const auto expected = hardware ? Path::SHARED_TEXTURE : Path::YUV_UPLOAD;
                CheckMetalVideo(*view, false, expected);
                Require(view->Seek(1300ms), "Metal seek failed");
                Pump(
                    *view,
                    [&] { return view->Status().position_ >= 1300ms; },
                    "Metal seek stalled");
                CheckMetalVideo(*view, true, expected);
                CheckPicture(*view, true);
                CheckMetalVideo(*view, true, expected);
                if (hardware) {
                    // A GPU without a compatible importer must not reuse another device's texture.
                    CheckMetalVideo(*view, true, Path::RGBA, false);
                    Require(view->Seek(200ms), "Fallback seek failed");
                    Pump(
                        *view,
                        [&] { return view->Status().position_ == 200ms; },
                        "Fallback stalled");
                    CheckMetalVideo(*view, false, Path::YUV_UPLOAD, false);
                    CheckMetalVideo(*view, false, Path::SHARED_TEXTURE);
                    Require(view->Status().position_ == 200ms, "Device recovery moved playback");
                }
                std::cout << (hardware ? "VideoToolbox import" : "CPU YUV upload")
                          << " and raster fallback passed" << std::endl;
                view->Close();
            }
            view->SetPresentationPolicy(VideoPresentationPolicy::AUTO);
            bool switched = false;
            view->SetOnEvent([&](Event event, const VideoPlaybackStatus& status) {
                if (event == Event::DECODER_CHANGED) {
                    switched = status.hardware_device_.empty();
                }
            });
            view->Open(XOS::AV::MediaSource::File(path), {});
            Pump(
                *view,
                [&] { return view->Status().state_ == State::PAUSED; },
                "Automatic open failed");
            Require(
                !view->Status().hardware_device_.empty(), "Auto test expected a hardware decoder");
            Require(view->Seek(1300ms), "Automatic seek failed");
            Pump(
                *view,
                [&] { return view->Status().position_ == 1300ms; },
                "Automatic seek stalled");
            CheckMetalVideo(*view, true, VideoPlaybackStatus::Presentation::NONE, false);
            Pump(*view, [&] { return switched; }, "Missing importer did not switch to software");
            Require(
                view->Status().position_ == 1300ms && view->Status().state_ == State::PAUSED,
                "Decoder change lost the paused position");
            CheckMetalVideo(*view, true, VideoPlaybackStatus::Presentation::YUV_UPLOAD, false);
            view->SetOnEvent({});
            view->Close();
            std::atomic_bool packed{};
            view->Open(
                XOS::AV::MediaSource::File(path),
                {.decode_   = {.acceleration_ = Acceleration::REQUIRED},
                 .on_event_ = [&](const XOS::AV::VideoPlaybackEvent& event) {
                     if (event.frame_ && !event.frame_->pixels_.empty()) {
                         packed = true;
                     }
                 }});
            Pump(*view, [&] { return view->Status().state_ == State::PAUSED; }, "Auto open failed");
            CheckMetalVideo(*view, false, VideoPlaybackStatus::Presentation::SHARED_TEXTURE);
            CheckMetalVideo(*view, false, VideoPlaybackStatus::Presentation::NONE, false);
            Require(
                !packed && view->Status().error_ &&
                    view->Status().error_->code_ == XOS::AV::Error::Code::UNSUPPORTED,
                "Hardware auto mode staged a picture through CPU memory");
            view->Close();
            for (const auto policy :
                 {VideoPresentationPolicy::GPU, VideoPresentationPolicy::DIRECT}) {
                view->SetPresentationPolicy(policy);
                view->OpenFile(path);
                Pump(
                    *view,
                    [&] { return view->Status().state_ == State::PAUSED; },
                    "Strict playback did not open");
                CheckMetalVideo(*view, false, VideoPlaybackStatus::Presentation::SHARED_TEXTURE);
                auto raster = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(128, 96));
                Require(static_cast<bool>(raster), "Could not allocate strict test canvas");
                view->Paint(*raster->getCanvas());
                Require(
                    view->Status().state_ == State::FAILED && view->Status().error_ &&
                        view->Status().error_->code_ == XOS::AV::Error::Code::UNSUPPORTED &&
                        view->Status().presentation_ == VideoPlaybackStatus::Presentation::NONE,
                    "Strict playback degraded to CPU pixels");
                view->Close();
            }
            std::cout << "Strict GPU and direct policies rejected CPU readback\n";
            return 0;
        }
#endif
        CheckCloseDuringOpen();
        CheckEvents(path);
        CheckCompositing(path);
        CheckXmlAcceleration(path);
        view->OpenFile(path);
        CheckControls(*view);

        std::vector<std::byte> bytes(static_cast<std::size_t>(std::filesystem::file_size(path)));
        std::ifstream          input(path, std::ios::binary);
        input.read(
            reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Require(static_cast<bool>(input), "Could not read encoded fixture");
        const auto* storage = bytes.data();
        auto        source  = XOS::AV::MediaSource::Memory(std::move(bytes));
        Require(
            std::get<XOS::AV::MediaSource::SharedBytes>(source.Get())->data() == storage,
            "Owned memory source copied its byte allocation");
        view->OpenMemory(std::get<XOS::AV::MediaSource::SharedBytes>(source.Get()));
        CheckControls(*view);

        view->OpenFile(path.parent_path() / "missing.mp4");
        const auto deadline = std::chrono::steady_clock::now() + 6s;
        while (view->Status().state_ == State::LOADING &&
               std::chrono::steady_clock::now() < deadline) {
            view->PollPlayback();
            std::this_thread::sleep_for(8ms);
        }
        Require(
            view->Status().state_ == State::FAILED && view->Status().error_ &&
                view->Status().error_->code_ == XOS::AV::Error::Code::FILE_IO,
            "Missing source did not publish a typed error");
        view->OpenFile(path);
        Pump(
            *view,
            [&] { return view->Status().state_ == State::PAUSED; },
            "Could not reopen after failure");
        std::cout << "VideoView file, memory, paint and transport checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
