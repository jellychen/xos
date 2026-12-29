/**
 * @file nerion-view.cc
 * @brief Places the renderer's output in the ordinary clipped, tiled UI paint traversal.
 */

#include "nerion-view.h"
#include "../../../renderer/nerion-host.h"
#include "../../../renderer/paint-device-transform.h"
#include "../../../../nerion/isolated.h"
#include "../../../../../common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief A static scene requests no native animation ticks.
 */
NerionView::NerionView() : Element(true, false) {
}

/**
 * @brief Release cached images before the retained scene is destroyed.
 */
NerionView::~NerionView() {
    ReleaseBacking();
}

/**
 * @brief Route standalone scenes through the same compositor as layered content.
 * @param scene Scene to retain.
 * @param camera Camera used to project its geometry.
 * @throws std::invalid_argument If either handle is empty.
 */
void NerionView::SetScene(
    std::shared_ptr<const Nerion::Scene>  scene,
    std::shared_ptr<const Nerion::Camera> camera) {
    SetContent(std::make_shared<Nerion::SceneView>(scene, camera));
}

/**
 * @brief Replace the scene ownership atomically from the UI paint thread.
 * @param root Replacement composition root, or an empty handle to clear the view.
 */
void NerionView::SetContent(std::shared_ptr<const Nerion::View> root) {
    use_renderer_root_ = false;
    content_           = std::move(root);
    if (!content_ && !drawing_) {
        ReleaseBacking();
    }
    Invalidate();
}

/**
 * @brief Replace the replayable renderer setup and schedule a coalesced repaint.
 * @param setup Renderer settings to apply on the UI submission thread.
 */
void NerionView::ConfigureRenderer(std::function<void(Nerion::Isolated&)> setup) {
    setup_       = setup ? std::make_shared<const decltype(setup)>(std::move(setup)) : nullptr;
    setup_dirty_ = true;
    use_renderer_root_ = !content_ && bool(setup_);
    if (!content_ && !use_renderer_root_ && !drawing_) {
        ReleaseBacking();
    }
    Invalidate();
}

/**
 * @brief Borrow the live per-widget renderer without initializing a graphics device.
 * @return Renderer owned by the current window, or nullptr when unavailable.
 */
Nerion::Isolated* NerionView::GetRenderer() const noexcept {
    return renderer_.lock().get();
}

/**
 * @brief Downsample the completed frame on the GPU before releasing the renderer.
 * @param limit Bounding box in device pixels.
 * @return A standalone thumbnail, without a full-resolution texture lease.
 */
sk_sp<SkImage> NerionView::SuspendWithPreview(SkISize limit) {
    if (drawing_ || !image_ || limit.isEmpty()) {
        return {};
    }
    auto* host = Detail::NerionHost::Find(device_);
    if (!host || renderer_.expired()) {
        return {};
    }

    const float scale = std::min(
        {1.f, float(limit.width()) / image_->width(), float(limit.height()) / image_->height()});
    const auto size = SkISize::Make(
        std::max(1, int(std::round(image_->width() * scale))),
        std::max(1, int(std::round(image_->height() * scale))));
    auto           target = host->MakeSurface(size);
    sk_sp<SkImage> preview;
    if (target) {
        auto* canvas = target->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        canvas->drawImageRect(
            image_,
            SkRect::MakeIWH(size.width(), size.height()),
            SkSamplingOptions(SkCubicResampler::Mitchell()),
            nullptr);
        preview = target->makeImageSnapshot();
    }

    /*
     * Do not read back pixels or submit a second scene. A subsequent paint must
     * restore the peer, even when the window and logical size have not changed.
     */
    ReleaseBacking();
    setup_dirty_ = true;
    Invalidate();
    return preview;
}

/**
 * @brief Clear any prior failure and request repaint only within this element.
 */
void NerionView::OnContentInvalidated() noexcept {
    dirty_ = true;
    error_.clear();
}

/**
 * @brief Supply a default 16:9 logical viewport to Yoga.
 * @return Preferred size in logical layout points.
 */
SkSize NerionView::MeasureContent() const noexcept {
    return SkSize::Make(320, 180);
}

/**
 * @brief Old tile pictures keep their independent image references after a device change.
 */
void NerionView::ReleaseBacking() noexcept {
    if (auto* host = Detail::NerionHost::Find(device_)) {
        host->ReleaseRenderer(*this);
    }
    renderer_.reset();
    image_.reset();
    targets_          = {};
    waiting_for_host_ = false;
}

/**
 * @brief Refresh at device resolution, then let Skia handle clipping, transforms and blending.
 * @param canvas Destination of the current UI traversal.
 * @param bounds Element rectangle in logical coordinates.
 */
void NerionView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    /*
     * Pin the scene across user callbacks that may replace or clear this element.
     */
    const auto root         = content_;
    const bool rendererRoot = use_renderer_root_;
    if ((!root && !rendererRoot) || drawing_) {
        return;
    }
    auto&      destination = Detail::PaintDeviceTransform::GetTarget(canvas);
    auto*      context     = GrAsDirectContext(destination.recordingContext());
    const auto device  = context ? context->directContextID() : GrDirectContext::DirectContextID{};
    const auto metrics = CanvasMetrics::Resolve(
        SkSize::Make(bounds.width(), bounds.height()), Detail::PaintDeviceTransform::Get(canvas));

    /*
     * Native textures belong to one GPU context. A size-only change can retain the context.
     */
    if (device != device_) {
        ReleaseBacking();
        dirty_ = true;
    } else if (metrics.physical_size_ != metrics_.physical_size_) {
        targets_ = {};
        dirty_   = true;
    }

    /*
     * A window may recreate its producer on the same Ganesh context. Its old logical
     * renderer has been retired, so the next paint must replay this widget's setup.
     */
    if (image_ && renderer_.expired()) {
        ReleaseBacking();
        dirty_ = true;
    }
    dirty_ |= metrics.pixel_ratio_ != metrics_.pixel_ratio_ ||
              metrics.logical_size_ != metrics_.logical_size_;
    device_  = device;
    metrics_ = metrics;
    if (metrics.physical_size_.isEmpty()) {
        return;
    }

    /*
     * The surface may precede the host registration by one or more paint traversals.
     * Look up only dirty or deferred views. A cached frame needs no registry access,
     * and waiting for a host must not schedule a busy loop or allocate a render target.
     */
    auto* host = dirty_ || waiting_for_host_ ? Detail::NerionHost::Find(device_) : nullptr;
    if (dirty_ || (waiting_for_host_ && host)) {
        dirty_            = false;
        waiting_for_host_ = context && !host;
        if (!host) {
            error_ = "NerionView requires a GPU window with a shared Nerion backend";
            if (!waiting_for_host_) {
                SetAnimationLoop({});
            }
            return;
        }
        drawing_ = true;

        /*
         * Keep invalidation during a paint visible to the next native frame.
         */
        const Common::ScopeExit finish([&]() noexcept {
            drawing_ = false;
            if (content_ != root || rendererRoot != use_renderer_root_) {
                image_.reset();
                if (!content_ && !use_renderer_root_) {
                    ReleaseBacking();
                }
            }
        });

        /*
         * Keep the previous texture leased until the replacement has been submitted and
         * published. A rejected submission leaves the last successful image available.
         */
        auto previous = std::move(image_);
        try {
            const auto ratio = metrics.pixel_ratio_.width();

            /*
             * BorrowTextureFrom pins the surface until the last queued/UI consumer
             * releases it. An unrelated repaint only samples image_ and skips this path.
             */
            auto entry = std::find_if(targets_.begin(), targets_.end(), [](const auto& target) {
                return !target || target->unique();
            });
            if (entry == targets_.end()) {
                /*
                 * A long-lived picture can outlive any number of frames. Drop only the
                 * cache reference, leaving that picture's lease intact.
                 */
                entry = targets_.begin();
                entry->reset();
            }
            if (!*entry) {
                *entry = host->MakeSurface(metrics.physical_size_);
            }
            if (!*entry) {
                throw std::runtime_error("Could not allocate the NerionView output texture");
            }

            /*
             * Keep the active callable alive if it installs a successor while executing.
             * Only acknowledge this setup after the host has successfully published it.
             */
            const auto setup = setup_;
            image_    = host->Draw(*this, root.get(), **entry, ratio, setup.get(), setup_dirty_);
            renderer_ = host->GetRenderer(*this);
            if (setup == setup_) {
                setup_dirty_ = false;
            }
            error_.clear();
        } catch (const std::exception& error) {
            if (content_ == root && rendererRoot == use_renderer_root_) {
                image_ = std::move(previous);
                error_ = error.what();
                SetAnimationLoop({});
            }
        }
        if (content_ != root || rendererRoot != use_renderer_root_) {
            return;
        }
    }

    /*
     * UI-only repaints reuse this completed image without submitting the scene again.
     */
    if (image_) {
        canvas.drawImageRect(image_, bounds, SkSamplingOptions(SkFilterMode::kLinear), nullptr);
    }
}

}
