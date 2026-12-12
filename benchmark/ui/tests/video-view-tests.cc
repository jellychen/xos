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
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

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
    SkPixmap pixmap;
    Require(surface->peekPixels(&pixmap), "Could not inspect the video viewport");
    const auto pixel = pixmap.getColor(64, 48);
    Require(
        blue ? SkColorGetB(pixel) > 130 && SkColorGetR(pixel) < 70
             : SkColorGetR(pixel) > 130 && SkColorGetB(pixel) < 70,
        "VideoView painted the wrong frame");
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
    auto software = std::dynamic_pointer_cast<VideoView>(BuildLayoutXml(
        R"xml(<VideoView src="video.mp4" hardware-acceleration="false"/>)xml",
        {.directory_ = path.parent_path()}, error));
    Require(static_cast<bool>(software), "Invalid software acceleration XML");
    Require(!software->SetAttribute("hardware-acceleration", "invalid"), "Invalid policy accepted");
    Pump(
        *software,
        [&] { return software->Status().state_ == State::PAUSED; },
        "Software decoder did not prepare the video");
    Require(
        software->Status().hardware_device_.empty(), "Forced software policy selected hardware");
    CheckPicture(*software, false);
    software->Close();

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
        if (argc == 3 && std::string_view(argv[1]) == "--url") {
            view->OpenUrl(argv[2]);
            CheckControls(*view);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--url-error") {
            using namespace XOS::AV;
            std::optional<Error::Code> reported;
            auto                       player = VideoPlayer::OpenSource(
                MediaSource::Url(argv[2], 100ms),
                {.on_event_ = [&](const VideoPlaybackEvent& event) {
                    if (event.error_) {
                        reported = event.error_->code_;
                    }
                }});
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
        view->Open(std::move(source));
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
