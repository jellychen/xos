/**
 * @file media-preview.cc
 * @brief Stream an exact workspace revision with transport controls shared by both preview sizes.
 */
#include "media-preview.h"
#include "file-icon.h"
#include "preview.h"
#include "../../platform/media.h"
#include "../../biz/settings/files.h"

#include <components/ui/view/controller/basic/slider.h>
#include <include/core/SkCanvas.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace XOS::PocketFolder {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Validate each live range against its original file before admitting a decoder read.
 */
Platform::MediaSource Source(
    Directory::Reader      reader,
    const std::string&     path,
    std::int64_t           version,
    const Strata::Version& info) {
    Platform::MediaSource source;
    source.video_     = FileIcon(path) == "files/film.svg";
    source.extension_ = path.substr(path.rfind('.') + 1);
    source.size_      = info.size_;
    source.read_ =
        [reader, path, version, size = info.size_, identity = info.identity_, time = info.time_](
            std::int64_t offset, std::span<unsigned char> bytes) {
            if (!reader || offset < 0 || offset > size ||
                bytes.size() > static_cast<std::uint64_t>(size - offset)) {
                return false;
            }
            std::size_t copied = 0;
            Status      status = Status::NOT_OPEN;
            return reader([&](Workspace& space) {
                       if (version) {
                           status = space.At(version).Read(path, bytes, copied, offset);
                           return;
                       }
                       Strata::Version current;
                       if (space.Stat(path, current) != Status::SUCCESS ||
                           current.identity_ != identity || current.size_ != size ||
                           current.time_ != time) {
                           return;
                       }
                       Strata::Dev::File file(space);
                       status = file.Open(path);
                       if (status == Status::SUCCESS) {
                           status = file.ReadAt(offset, bytes, copied);
                       }
                   }) &&
                   status == Status::SUCCESS && copied == bytes.size();
        };
    return source;
}

/** @brief Stable time labels for short clips and long recordings. */
std::string Elapsed(double seconds) {
    const auto value = static_cast<long long>(std::clamp(seconds, 0.0, 3599999.0));
    char       text[24]{};
    if (value >= 3600) {
        std::snprintf(
            text, sizeof(text), "%lld:%02lld:%02lld", value / 3600, value / 60 % 60, value % 60);
    } else {
        std::snprintf(text, sizeof(text), "%lld:%02lld", value / 60, value % 60);
    }
    return text;
}

/** @brief Replace pixels without invalidating the intrinsic dimensions of the layout. */
class VideoSurface final : public UI::Element {
public:

    VideoSurface() : UI::Element(false, false) {
    }

    /** @brief Retain only the last decoded frame. */
    void Present(sk_sp<SkImage> image) {
        image_ = std::move(image);
        Invalidate();
    }

private:

    /** @brief Fit the entire frame, preserving aspect ratio and the control bar. */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (!image_) {
            return;
        }
        const auto scale =
            std::min(bounds.width() / image_->width(), bounds.height() / image_->height());
        const auto w = scale * image_->width(), h = scale * image_->height();
        canvas.drawImageRect(
            image_,
            SkRect::MakeXYWH(bounds.centerX() - w / 2, bounds.centerY() - h / 2, w, h),
            SkSamplingOptions(SkFilterMode::kLinear),
            nullptr);
    }

    sk_sp<SkImage> image_;
};

}  // namespace

/** @brief A decoder belongs to one binding. Detached controls never retain the player. */
class MediaView final : public Group {
public:

    /** @brief Load a file without playing audio until explicitly requested. */
    MediaView(Platform::MediaSource source, bool modal, bool video)
        : Group(true), player_(std::move(source), modal ? 1440 : 512), video_(video) {
    }

    /** @brief Build accessible controls with weak callbacks, including the modal entry point. */
    void Bind(const std::weak_ptr<MediaView>& self, std::function<void()> expand) {
        SetSize("100%", "100%");
        SetBackground(0xff101114);
        SetClipToOutline(true);
        SetCornerRadius(10);
        auto stage = Box(*this);
        Grow(*stage);
        Style(
            *stage,
            {
                {    "align-items", "center"},
                {"justify-content", "center"}
        });
        poster_ = Box(*stage);
        Art(*poster_, video_ ? "files/film.svg" : "files/audio.svg", expand ? 52 : 70);
        if (video_) {
            surface_ = std::make_shared<VideoSurface>();
            surface_->SetSize("100%", "100%");
            surface_->SetVisible(false);
            surface_->SetAttribute("id", "media-video");
            stage->AddChild(surface_);
        }
        auto bar = Box(*this, 5, true);
        Style(
            *bar,
            {
                {            "height", "36"},
                {"padding-horizontal",  "5"}
        });
        bar->SetBackground(0xff202125);
        toggle_ = Act(
            *bar,
            "",
            [self] {
                if (auto view = self.lock()) {
                    view->Play(!view->playing_);
                }
            },
            kSidebar,
            "Play");
        Style(
            *toggle_,
            {
                {                 "id",      "media-play"},
                {              "width",              "27"},
                {             "height",              "27"},
                {            "padding",               "4"},
                {"accessibility-label", Text("mediaPlay")}
        });
        toggle_->SetEnabled(false);
        slider_ = std::make_shared<UI::Slider>();
        Grow(*slider_);
        Style(
            *slider_,
            {
                {                 "id",  "media-position"},
                {             "height",              "25"},
                {       "track-height",               "3"},
                {     "progress-color",         "#69acff"},
                {        "track-color",         "#4b4e54"},
                {"accessibility-label", Text("mediaSeek")}
        });
        slider_->SetEnabled(false);
        slider_->SetOnValueChanged([self](float value) {
            if (auto view = self.lock(); view && !view->updating_ && view->duration_ > 0) {
                view->player_.Seek(value * view->duration_);
                view->ended_ = false;
                view->Wake();
            }
        });
        bar->AddChild(slider_);
        clock_ = Line(*bar, Text("mediaLoading"), 11, kInk);
        clock_->SetAttribute("id", "media-clock");
        if (expand) {
            auto open = Act(*bar, "", std::move(expand), kSidebar, "Expand");
            Style(
                *open,
                {
                    {                 "id",      "preview-file"},
                    {              "width",                "27"},
                    {             "height",                "27"},
                    {            "padding",                 "5"},
                    {"accessibility-label", Text("previewFile")}
            });
        }
        Wake();
    }

    /** @brief Interrupt playback before another inspector or modal can play. */
    void Play(bool play) {
        if (play == playing_) {
            return;
        }
        if (play && ended_) {
            player_.Seek(0);
            ended_ = false;
        }
        playing_ = play;
        player_.Play(play);
        toggle_->SetAttribute("accessibility-label", Text(play ? "mediaPause" : "mediaPlay"));
        toggle_->SetAttribute(
            "svg-icon-src",
            DisplayPath(Platform::Assets() / "icons" / (play ? "Pause.svg" : "Play.svg")));
        Wake();
    }

private:

    /** @brief Run the display clock only until a seek settles or transport stops. */
    void Wake() {
        wake_ = UI::Window::Clock::now();
        SetFrameUpdatesEnabled(true);
        Invalidate();
    }

    /** @brief Sample only the active player. Never seek in response to a clock update. */
    bool OnFrame(UI::Window::Clock::time_point now) override {
        auto state = player_.Poll();
        if (state.failed_ || (!state.duration_ && now - wake_ > 12s)) {
            Play(false);
            toggle_->SetVisible(false);
            slider_->SetVisible(false);
            clock_->SetText(Text("mediaFailed"));
            Grow(*clock_);
            SetFrameUpdatesEnabled(false);
            return false;
        }
        if (state.duration_ > 0) {
            if (!duration_) {
                toggle_->SetEnabled(true);
                slider_->SetEnabled(true);
            }
            duration_ = state.duration_;
            if (state.ended_) {
                ended_ = true;
                Play(false);
            }
            if (state.frame_ && surface_) {
                poster_->SetVisible(false);
                surface_->SetVisible(true);
                surface_->Present(std::move(state.frame_));
            }
            const auto elapsed = static_cast<long long>(state.position_);
            if (elapsed != elapsed_) {
                elapsed_ = elapsed;
                clock_->SetText(Elapsed(state.position_) + " / " + Elapsed(duration_));
            }
            updating_ = true;
            slider_->SetValue(static_cast<float>(state.position_ / duration_));
            updating_ = false;
        }
        const bool more = !duration_ || playing_ || now - wake_ < 650ms;
        SetFrameUpdatesEnabled(more);
        if (more) {
            InvalidateAt(now + (video_ && playing_ ? 15ms : 50ms));
        }
        return false;
    }

    Platform::MediaPlayer         player_;
    bool                          video_;
    bool                          playing_  = false;
    bool                          ended_    = false;
    bool                          updating_ = false;
    double                        duration_ = 0;
    long long                     elapsed_  = -1;
    UI::Window::Clock::time_point wake_{};
    Panel                         poster_;
    Button                        toggle_;
    Label                         clock_;
    std::shared_ptr<UI::Slider>   slider_;
    std::shared_ptr<VideoSurface> surface_;
};

void PreviewMedia(
    Desktop&               desktop,
    Group&                 host,
    const std::string&     path,
    std::int64_t           version,
    const Strata::Version& info,
    bool                   modal) {
    if (auto previous = desktop.media_.lock()) {
        previous->Play(false);
    }
    auto view = std::make_shared<MediaView>(
        Source(desktop.disk_->directory_.Borrow(), path, version, info),
        modal,
        FileIcon(path) == "files/film.svg");
    host.AddChild(view);
    std::function<void()> expand;
    if (!modal) {
        desktop.media_ = view;
        expand         = [&desktop, path, version] { PreviewFile(desktop, path, version); };
    }
    view->Bind(view, std::move(expand));
}

}  // namespace XOS::PocketFolder
