/**
 * @file v.cc
 * @brief Replace a stale trace with interactive shading while the user edits the scene.
 */
#include "v.h"
#include "../base/base.h"
#include "../base/frame.h"
#include "app/sr3d/event/render-request.h"
#include "app/sr3d/event/trace-session.h"
#include "app/sr3d/event/viewport-preview.h"
#include "app/sr3d/model/trace-options.h"
#include "app/sr3d/model/trace-policy.h"
#include "components/nerion/tracer/tracer.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Limit interactive GPU memory independently of the final image resolution.
 * @param size Viewport size in logical pixels.
 * @return Same framing with at most 1280 pixels on the longer side.
 */
Nerion::PixelSize PreviewSize(Nerion::PixelSize size) {
    const auto scale = std::min(1.f, 1280.f / std::max(size.width_, size.height_));
    return {
        std::max(1, int(std::lround(size.width_ * scale))),
        std::max(1, int(std::lround(size.height_ * scale)))};
}

}

/**
 * @brief Subscribe on the window thread and keep all hit testing on the dashboard beneath.
 * @param events Single document event stream.
 */
TraceView::TraceView(const std::shared_ptr<WindowEvents>& events) : events_(events) {
    image_ = std::make_shared<UI::ImageView>();
    image_->SetSize("100%", "100%");
    image_->SetFit(UI::ImageView::Fit::FILL);
    image_->SetAttribute("position", "absolute");
    image_->SetAttribute("corner-radius", std::to_string(kPanelRadius));
    image_->SetAttribute("clip-to-outline", "true");
    SetAttribute("id", "trace-frame");
    SetSize("100%", "100%");
    SetAttribute("position", "absolute");
    SetAttribute("wrap", "false");
    SetTextColor(0xfff7f7f8);
    SetFontSize(kCaptionSize);
    output_ = events->Subscribe<TraceOutput>([this](const TraceOutput& output) {
        if (hidden_ || !settings_.output_samples_) {
            return;
        }
        if (stage_ == TraceStage::READY) {
            output.image_    = still_;
            output.denoised_ = denoised_;
            return;
        }
        Stage(stage_ == TraceStage::RENDERING ? TraceStage::PREVIEW : TraceStage::RENDERING);
        Restart();
    });
    dirty_  = events->Subscribe<TraceViewport>([this](const TraceViewport& settings) {
        const auto budget   = Samples();
        const auto previous = std::exchange(settings_, settings);
        if (settings.controls_only_ && budget == Samples() &&
            previous.denoise_ == settings.denoise_ && previous.bounces_ == settings.bounces_ &&
            previous.full_hd_ == settings.full_hd_) {
            return;
        }
        Restart();
    });
    hide_   = events->Subscribe<ViewportHidden>([this](const ViewportHidden&) {
        hidden_ = true;
        if (stage_ != TraceStage::READY) {
            Restart();
        }
    });
    show_   = events->Subscribe<ViewportVisible>([this](const ViewportVisible&) {
        if (hidden_) {
            hidden_ = false;
            if (stage_ != TraceStage::READY) {
                Restart();
            }
        }
    });
}

/** @brief Never wait for a driver on the window thread. */
TraceView::~TraceView() {
    delay_.Cancel();
    if (job_) {
        job_->request_stop();
    }
}

/**
 * @brief Notify the render footer only when its action changes.
 * @param stage Current display and export intent.
 */
void TraceView::Stage(TraceStage stage) {
    if (stage_ != stage) {
        stage_ = stage;
        if (const auto bus = events_.lock()) {
            bus->Publish(stage_);
        }
    }
}

/** @brief Return the per-pixel budget for the current render. */
int TraceView::Samples() const noexcept {
    return stage_ == TraceStage::PREVIEW ? settings_.samples_ : settings_.output_samples_;
}

/** @brief Prevent a frame from another scene revision from reaching the canvas. */
void TraceView::Restart() {
    ++revision_;
    if (!settings_.output_samples_ || stage_ == TraceStage::READY) {
        Stage(TraceStage::PREVIEW);
    }
    still_.reset();
    queued_    = false;
    progress_  = 0.f;
    filtering_ = false;
    denoised_  = false;
    image_->StopAnimations();
    image_->SetOpacity(1);
    delay_.Cancel();
    waiting_ = false;
    if (job_) {
        job_->request_stop();
    }
    image_->SetImage({});
    has_frame_     = false;
    const auto bus = events_.lock();
    if (!bus || !Samples() || hidden_) {
        Status({});
        return;
    }
    // Keep the readout anchored through a continuous drag, even during the debounce window.
    queued_ = true;
    Progress(0, false);
    TraceSession session;
    bus->Publish(session);
    const auto weak = std::weak_ptr(std::static_pointer_cast<TraceView>(shared_from_this()));
    delay_          = session.runner_.TryPostCancelableAt(
        Common::TaskQueue::Task([weak, revision = revision_] {
            if (auto self = weak.lock(); self && self->revision_ == revision) {
                self->Start();
            }
        }),
        Common::Deadline::Clock::now() + std::chrono::milliseconds(140));
    if (!delay_) {
        queued_ = false;
        Stage(TraceStage::PREVIEW);
        Status(Translate("@renderFailed"));
    }
}

/** @brief Submit at most one snapshot at a time, coalescing camera motion and slider edits. */
void TraceView::Start() {
    if (job_) {
        waiting_ = true;
        return;
    }
    const auto bus = events_.lock();
    if (!bus) {
        return;
    }
    TraceSession session;
    bus->Publish(session);
    queued_             = false;
    const auto runner   = session.runner_;
    const auto weak     = std::weak_ptr(std::static_pointer_cast<TraceView>(shared_from_this()));
    const auto revision = revision_;
    const auto pending  = std::make_shared<std::atomic_bool>(false);
    Nerion::TraceCallbacks callbacks;
    callbacks.progress_ = [weak, runner, revision, pending](const Nerion::TraceProgress& progress) {
        if (weak.expired() || progress.image_.pixels_.empty() || pending->exchange(true)) {
            return;
        }
        // Never retain more than one unpresented sample batch on a busy UI sequence.
        auto frame = std::make_shared<Nerion::Image>(progress.image_);
        if (!runner.TryPost(Common::TaskQueue::Task(
                [weak, revision, pending, frame, spp = progress.completed_samples_] {
                    pending->store(false);
                    if (auto self = weak.lock();
                        self && self->revision_ == revision && self->job_ && !self->filtering_) {
                        self->Present(frame, spp);
                        self->Progress(spp, false);
                    }
                }))) {
            pending->store(false);
        }
    };
    callbacks.denoising_ = [weak, runner, revision](unsigned spp) {
        // A one-sample trace may reach the filter without producing any intermediate images.
        static_cast<void>(runner.TryPost(Common::TaskQueue::Task([weak, revision, spp] {
            if (auto self = weak.lock(); self && self->revision_ == revision && self->job_) {
                self->Progress(spp, true);
            }
        })));
    };
    callbacks.complete_ = [weak, runner, revision](Nerion::TraceResult result) {
        // Cancellation also releases the worker slot so that the latest request can proceed.
        std::vector<Nerion::Color>().swap(result.linear_pixels_);
        const auto frame = std::make_shared<Nerion::TraceResult>(std::move(result));
        while (!weak.expired()) {
            if (runner.TryPost(Common::TaskQueue::Task([weak, revision, frame] {
                    if (auto self = weak.lock()) {
                        self->Complete(revision, *frame);
                    }
                }))) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    };
    try {
        bus->Publish(RenderRequest{[&](const Nerion::Scene&  scene,
                                       const Nerion::Camera& camera,
                                       Nerion::PixelSize     size) {
            if (job_ || size.width_ < 1 || size.height_ < 1) {
                return;
            }
            if (stage_ == TraceStage::PREVIEW) {
                size = PreviewSize(size);
            } else if (settings_.full_hd_) {
                size = {1920, 1080};
            }
            const auto options = TraceOptionsFor(
                size, Samples(), settings_.bounces_, settings_.denoise_, std::move(session.cache_));
            job_ = Nerion::Tracer::RenderAsync(scene, camera, options, callbacks);
        }});
    } catch (const std::exception&) {
        Stage(TraceStage::PREVIEW);
        Status(Translate("@renderFailed"));
        return;
    }
    if (!job_) {
        Stage(TraceStage::PREVIEW);
        Status(Translate("@renderFailed"));
    }
}

/**
 * @brief Commit a successful GPU frame only when the document still needs it.
 * @param revision Generation associated with the finished job.
 * @param result Completed frame, cancellation or device error.
 */
void TraceView::Complete(std::uint64_t revision, Nerion::TraceResult& result) {
    job_.reset();
    if (revision != revision_) {
        if (waiting_) {
            waiting_ = false;
            Start();
        }
        return;
    }
    filtering_ = false;
    if (!result || !result.gpu_integration_ || (result.denoised_ && !result.gpu_denoise_)) {
        image_->SetImage({});
        has_frame_ = false;
        Stage(TraceStage::PREVIEW);
        Status(Translate(TraceFailureStatus(result.error_code_, result.device_.has_value())));
        return;
    }
    const auto frame     = std::make_shared<Nerion::Image>(std::move(result.image_));
    const auto completed = result.sampling_.max_spp_;
    Present(frame, completed);
    denoised_ = result.denoised_;
    if (stage_ == TraceStage::RENDERING) {
        still_ = frame;
        Stage(TraceStage::READY);
    }
    const auto phase  = stage_ == TraceStage::READY ? "@renderDone" : "@previewSamples";
    const auto filter = !settings_.denoise_ ? "@filterOff"
                        : denoised_         ? "@filterDone"
                                            : "@renderRaw";
    Status(
        Translate(phase) + "   ·   GPU  " + std::to_string(completed) + " spp   ·   " +
        Translate(filter));
}

/**
 * @brief Keep the numeric budget visible until the active GPU job returns.
 * @param samples Completed integration passes per pixel.
 * @param filtering True once the worker has entered final denoising.
 */
void TraceView::Progress(unsigned samples, bool filtering) {
    filtering_        = filtering;
    progress_         = std::clamp(float(samples) / float(Samples()), 0.f, 1.f);
    const auto filter = !settings_.denoise_ ? "@filterOff"
                        : filtering         ? "@filterActive"
                                            : "@filterPending";
    const auto phase  = stage_ == TraceStage::RENDERING ? "@renderBusy" : "@previewSamples";
    Status(
        Translate(phase) + "   ·   " + std::to_string(samples) + " / " + std::to_string(Samples()) +
        " spp   ·   " + Translate(filter));
}

/**
 * @brief Ease the first sample over raster shading, then update only the current frame.
 * @param frame New display image with the same projection as the dashboard.
 * @param completed Samples represented by the new image.
 */
void TraceView::Present(const std::shared_ptr<const Nerion::Image>& frame, unsigned completed) {
    const bool first  = !has_frame_;
    auto       pixels = DisplayFrame(frame);
    has_frame_        = bool(pixels);
    image_->SetImage(std::move(pixels));
    progress_ = std::clamp(float(completed) / float(Samples()), 0.f, 1.f);
    if (first && settings_.animate_) {
        image_->SetOpacity(.22f);
        if (!image_->Animate().Opacity(1).Duration(125).Ease(UI::Easing::EaseOut()).Play()) {
            image_->SetOpacity(1);
        }
    }
}

/**
 * @brief Update native text only on a changed readout.
 * @param text New status.
 */
void TraceView::Status(std::string text) {
    if (GetText() != text) {
        SetText(text);
    }
    Invalidate();
}

/**
 * @brief Paint the status above the lamp controls without fading it on a new sample.
 * @param canvas Dashboard surface.
 * @param bounds Current logical viewport.
 */
void TraceView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (GetText().empty() || bounds.width() < 100 || bounds.height() < 48) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    const auto          area = SkRect::MakeWH(bounds.width(), bounds.height());
    canvas.clipRRect(SkRRect::MakeRectXY(area, kPanelRadius, kPanelRadius), true);
    // Mirror the mesh readout across the projection dock. In small windows reserve the
    // upper strip between the tool rail and the orientation widget instead.
    const float room      = (area.width() - kNavigationWidth) * .5f - kCanvasInset - 8.f;
    const float measured  = std::ceil(MeasureContent().width()) + 38.f;
    const bool  dock      = room >= std::max(280.f, measured) && area.height() > 300.f;
    const float left      = dock ? kCanvasInset : kCanvasInset + 48.f;
    const float available = dock ? room : area.width() - left - kCanvasInset - kGizmoSize;
    if (available < 72.f) {
        return;
    }
    const float top =
        dock ? area.height() - kCanvasInset - kToolbarHeight * .5f - 14.f : kCanvasInset;
    const auto badge = SkRect::MakeXYWH(left, top, std::min(available, measured), 28.f);
    SkPaint    paint;
    paint.setAntiAlias(true);
    paint.setColor(0xe617171a);
    canvas.drawRoundRect(badge, 8.f, 8.f, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.f);
    paint.setColor(0x20ffffff);
    canvas.drawRoundRect(badge.makeInset(.5f, .5f), 7.5f, 7.5f, paint);

    // The ring reports integration only. Never invent an OIDN completion percentage.
    const auto ring = SkRect::MakeXYWH(left + 10.f, badge.centerY() - 5.f, 10.f, 10.f);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeWidth(2.f);
    paint.setColor(0x38ffffff);
    canvas.drawOval(ring, paint);
    if (job_ || queued_) {
        paint.setColor(filtering_ ? 0xffb9a4ff : 0xff61aaff);
        canvas.drawArc(ring, -90.f, std::max(12.f, 360.f * progress_), false, paint);
    } else {
        paint.setStyle(SkPaint::kFill_Style);
        const bool success = has_frame_ && (!settings_.denoise_ || denoised_);
        paint.setColor(success ? 0xff67dcae : 0xffffba63);
        canvas.drawCircle(ring.centerX(), ring.centerY(), 3.f, paint);
    }
    const auto caption =
        SkRect::MakeLTRB(left + 27.f, badge.top(), badge.right() - 9.f, badge.bottom());
    canvas.clipRect(caption);
    DrawText(canvas, caption, true);
}

}
