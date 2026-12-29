/**
 * @file canvas-board.cc
 * @brief Records immediate submissions and paints them through Skia.
 */

#include "canvas-board.h"

#include "../../attr/attributes.h"
#include "common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPictureRecorder.h"

#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief XML attribute controlling the board's own offscreen layer.
 */
constexpr char kLayerCacheAttribute[] = "layer-cache";

}

/**
 * @brief Create a board with no periodic frame callback.
 */
CanvasBoard::CanvasBoard() : Element(true, false) {
}

/**
 * @brief Configure layer caching through the normal layout builder.
 * @param name Declarative property name.
 * @param value Borrowed property value.
 * @return True when accepted.
 */
bool CanvasBoard::SetAttribute(std::string_view name, std::string_view value) {
    if (name != kLayerCacheAttribute) {
        return Element::SetAttribute(name, value);
    }
    const auto enabled = Detail::ParseBoolean(value);
    if (!enabled) {
        return false;
    }
    SetLayerCachingEnabled(*enabled);
    return true;
}

/**
 * @brief Resolve physical drawing parameters before recording.
 * @return Current CanvasBoard dimensions and pixel ratios.
 */
CanvasMetrics CanvasBoard::GetCanvasMetrics() const noexcept {
    const auto bounds = GetBounds();
    return CanvasMetrics::Resolve(
        SkSize::Make(bounds.width(), bounds.height()), GetLocalToDeviceTransform());
}

/**
 * @brief Append a submission clipped to the laid-out viewport.
 * @param draw Immediate recording function.
 * @return True when the submission was committed.
 */
bool CanvasBoard::Draw(const DrawCallback& draw) {
    const auto bounds = GetBounds();
    return Draw(SkRect::MakeWH(bounds.width(), bounds.height()), draw);
}

/**
 * @brief Record an appended batch and invalidate only the affected area.
 * @param damage Recording clip and invalidated area in local logical pixels.
 * @param draw Immediate recording function.
 * @return True when the submission was committed.
 */
bool CanvasBoard::Draw(const SkRect& damage, const DrawCallback& draw) {
    return Record(damage, draw, false);
}

/**
 * @brief Replace the frame using the laid-out viewport.
 * @param draw Immediate recording function.
 * @return True when the new frame was committed.
 */
bool CanvasBoard::Replace(const DrawCallback& draw) {
    const auto bounds = GetBounds();
    return Replace(SkRect::MakeWH(bounds.width(), bounds.height()), draw);
}

/**
 * @brief Replace the frame using a caller-supplied logical recording clip.
 * @param bounds Local recording clip.
 * @param draw Immediate recording function.
 * @return True when the new frame was committed.
 */
bool CanvasBoard::Replace(const SkRect& bounds, const DrawCallback& draw) {
    return Record(bounds, draw, true);
}

/**
 * @brief Remove the picture sequence and cached pixels.
 * @return True when the content was cleared.
 */
bool CanvasBoard::Clear() noexcept {
    if (recording_ || painting_) {
        return false;
    }
    pictures_.clear();
    layer_.Reset();
    painted_count_ = 0;
    Invalidate();
    return true;
}

/**
 * @brief Toggle layer caching while preserving the recorded content.
 * @param enabled True to enable the cached layer.
 */
void CanvasBoard::SetLayerCachingEnabled(bool enabled) noexcept {
    if (cache_enabled_ != enabled) {
        cache_enabled_ = enabled;
        if (!enabled && !painting_) {
            layer_.Reset();
            painted_count_ = 0;
        }
        Invalidate();
    }
}

/**
 * @brief Report whether the board uses an independent cached layer.
 * @return True when layer caching is enabled.
 */
bool CanvasBoard::IsLayerCachingEnabled() const noexcept {
    return cache_enabled_;
}

/**
 * @brief Execute the draw now and publish only a completed immutable recording.
 * @param bounds Local logical clip.
 * @param draw Synchronous function receiving a temporary recording canvas.
 * @param replace True to replace all earlier commands.
 * @return True when paint has been invalidated for the committed batch.
 */
bool CanvasBoard::Record(const SkRect& bounds, const DrawCallback& draw, bool replace) {
    if (recording_ || painting_ || !draw || !bounds.isFinite() || bounds.isEmpty()) {
        return false;
    }
    recording_ = true;
    const Common::ScopeExit release([&]() noexcept { recording_ = false; });
    SkPictureRecorder       recorder;
    auto*                   canvas = recorder.beginRecording(bounds);
    canvas->clipRect(bounds);
    draw(canvas);
    auto picture = recorder.finishRecordingAsPicture();
    if (!picture) {
        return false;
    }
    if (replace) {
        std::vector<sk_sp<SkPicture>> next;
        next.push_back(std::move(picture));
        pictures_.swap(next);
        painted_count_ = 0;
        Invalidate();
    } else {
        pictures_.push_back(std::move(picture));
        InvalidatePaint(bounds);
    }
    return true;
}

/**
 * @brief Replay committed records only where needed by the selected cache mode.
 * @param canvas Scene destination.
 * @param bounds Logical layout bounds.
 */
void CanvasBoard::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (painting_ || pictures_.empty()) {
        return;
    }
    painting_ = true;
    const Common::ScopeExit release([&]() noexcept { painting_ = false; });
    if (!cache_enabled_) {
        layer_.Reset();
        painted_count_ = 0;
        Replay(canvas, 0);
        return;
    }
    const auto status = layer_.Prepare(canvas, bounds);
    if (status == Detail::CanvasLayer::Status::UNAVAILABLE) {
        painted_count_ = 0;
        Replay(canvas, 0);
        return;
    }
    if (status == Detail::CanvasLayer::Status::CREATED) {
        painted_count_ = 0;
    }
    if (painted_count_ < pictures_.size()) {
        auto&               offscreen = layer_.BeginUpdate();
        SkAutoCanvasRestore restore(&offscreen, true);
        if (painted_count_ == 0) {
            offscreen.clear(SK_ColorTRANSPARENT);
        }
        const auto ratio = layer_.GetMetrics().pixel_ratio_;
        offscreen.scale(ratio.width(), ratio.height());
        offscreen.clipRect(bounds);
        Replay(offscreen, painted_count_);
        painted_count_ = pictures_.size();
    }
    layer_.Paint(canvas, bounds);
}

/**
 * @brief Replay a suffix of the board while retaining Skia's clip and transform scoping.
 * @param canvas Logical drawing destination.
 * @param first Index of the first batch to apply.
 */
void CanvasBoard::Replay(SkCanvas& canvas, std::size_t first) const {
    for (auto index = first; index < pictures_.size(); ++index) {
        canvas.drawPicture(pictures_[index]);
    }
}

}
