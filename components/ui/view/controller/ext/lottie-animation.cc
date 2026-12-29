/**
 * @file lottie-animation.cc
 * @brief Loads Lottie scenes and advances them from native frame updates.
 */

#include "lottie.h"

#include "../../../assets/assets.h"
#include "../../../assets/skia.h"

#include "../../../backend/system-fonts.h"
#include "../../../renderer/fit-rect.h"

#include "include/core/SkStream.h"
#include "modules/skottie/include/Skottie.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kFinishedEvent[] = "finished";

}

/**
 * @brief Construct an empty asset view.
 */
LottieView::LottieView() : Element(true, false) {
}

/**
 * @brief Dispose of the current Skia asset.
 */
LottieView::~LottieView() = default;

/**
 * @brief Parse animation text directly through Skottie.
 * @param json Complete Lottie JSON.
 * @return True for a valid animation.
 */
bool LottieView::SetAnimation(std::string_view json) {
    SkMemoryStream stream(json.data(), json.size(), false);
    return Load(stream, {});
}

/**
 * @brief Read Lottie JSON and establish its relative resource directory.
 * @param path Local JSON path.
 * @return True for a valid animation.
 */
bool LottieView::LoadFile(std::string_view path) {
    if (Assets::IsUrl(path)) {
        auto data = Assets::LoadData(path);
        if (!data) {
            return false;
        }
        SkMemoryStream stream(std::move(data));
        return Load(stream, Assets::ToUtf8(Assets::Parent(Assets::FromUtf8(path))));
    }
    const std::string filename(path);
    SkFILEStream      stream(filename.c_str());
    return stream.isValid() && Load(stream, std::filesystem::path(filename).parent_path().string());
}

/**
 * @brief Resume on a native frame after invalidating the view.
 */
void LottieView::Play() noexcept {
    if (!playing_ && CanStartAnimation()) {
        if (animation_ && seconds_ >= animation_->duration()) {
            Seek(0);
        }
        playing_ = true;
        SetFrameUpdatesEnabled(static_cast<bool>(animation_));
        last_frame_.reset();
        Invalidate();
    }
}

/**
 * @brief Stop requesting display frames while retaining position.
 */
void LottieView::Pause() noexcept {
    playing_ = false;
    SetFrameUpdatesEnabled(false);
    last_frame_.reset();
}

/**
 * @brief Seek the loaded animation in normalized time.
 * @param progress Finite fraction of total duration.
 */
void LottieView::Seek(float progress) noexcept {
    if (animation_ && std::isfinite(progress)) {
        seconds_ = std::clamp(progress, 0.f, 1.f) * animation_->duration();
        last_frame_.reset();
        animation_->seekFrameTime(seconds_);
        Invalidate();
    }
}

/**
 * @brief Choose whether to repeat the animation.
 * @param loop True for ongoing playback.
 */
void LottieView::SetLoop(bool loop) noexcept {
    loop_ = loop;
}

/**
 * @brief Replace the non-looping completion receiver.
 * @param callback Owned callback or empty.
 */
void LottieView::SetOnFinished(std::function<void()> callback) {
    finished_ = callback ? std::make_shared<std::function<void()>>(std::move(callback)) : nullptr;
}

/**
 * @brief Load the animation and resolve its first frame.
 * @param stream Borrowed animation bytes.
 * @param directory Optional base for relative assets.
 * @return True when Skottie builds a valid timed scene.
 */
bool LottieView::Load(SkStream& stream, std::string_view directory) {
    const auto                  fonts     = GetSystemFontManager();
    auto                        resources = Assets::Resources(directory);
    skottie::Animation::Builder builder;
    builder.setFontManager(fonts);
    builder.setResourceProvider(
        skresources::DataURIResourceProviderProxy::Make(
            std::move(resources), skresources::ImageDecodeStrategy::kLazyDecode, fonts));
    auto animation = builder.make(&stream);
    if (!animation || !std::isfinite(animation->duration()) || animation->duration() <= 0) {
        return false;
    }
    animation_ = std::move(animation);
    SetFrameUpdatesEnabled(playing_);
    Seek(0);
    InvalidateMeasurement();
    return true;
}

/**
 * @brief Advance the current Skottie state and handle the playback boundary.
 * @param timestamp Monotonic UI frame time.
 * @return True while another native frame is needed.
 */
bool LottieView::OnFrame(Window::Clock::time_point timestamp) {
    if (!animation_ || !playing_) {
        return false;
    }
    if (last_frame_) {
        seconds_ += std::chrono::duration<double>(timestamp - *last_frame_).count() * speed_;
    }
    last_frame_         = timestamp;
    const auto duration = animation_->duration();
    if (seconds_ >= duration) {
        if (loop_) {
            seconds_ = std::fmod(seconds_, duration);
        } else {
            seconds_ = duration;
            animation_->seekFrameTime(seconds_);
            Pause();
            if (auto finished = finished_; EmitEvent(kFinishedEvent) && finished) {
                (*finished)();
            }
            return playing_ && animation_;
        }
    }
    animation_->seekFrameTime(seconds_);
    return true;
}

/**
 * @brief Return the asset's natural size.
 * @return Logical width and height.
 */
SkSize LottieView::MeasureContent() const noexcept {
    return animation_ ? animation_->size() : SkSize::Make(0, 0);
}

/**
 * @brief Compose the asset in the available logical bounds.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Element-local clip.
 */
void LottieView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (animation_) {
        const auto target = Detail::FitRect(animation_->size(), bounds);
        animation_->render(&canvas, &target);
    }
}

}
