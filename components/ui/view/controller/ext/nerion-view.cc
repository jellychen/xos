/**
 * @file nerion-view.cc
 * @brief Places the renderer's output in the ordinary clipped, tiled UI paint traversal.
 */

#include "nerion-view.h"
#include "../../../renderer/nerion-host.h"
#include "../../../renderer/paint-device-transform.h"
#include "../../../../nerion/isolated.h"
#include "../../../../../common/functional/scope-exit.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"

#include <algorithm>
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
NerionView::~NerionView() = default;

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
    content_ = std::move(root);
    if (!content_ && !drawing_) {
        ReleaseBacking();
    }
    Invalidate();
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
    image_.reset();
    targets_ = {};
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
    const auto root = content_;
    if (!root || drawing_) {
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
    dirty_ |= metrics.pixel_ratio_ != metrics_.pixel_ratio_ ||
              metrics.logical_size_ != metrics_.logical_size_;
    device_  = device;
    metrics_ = metrics;
    if (metrics.physical_size_.isEmpty()) {
        return;
    }
    if (std::exchange(dirty_, false)) {
        drawing_ = true;

        /*
         * Keep invalidation during a paint visible to the next native frame.
         */
        const Common::ScopeExit finish([&]() noexcept {
            drawing_ = false;
            if (content_ != root) {
                image_.reset();
                if (!content_) {
                    ReleaseBacking();
                }
            }
        });
        try {
            auto* host = Detail::NerionHost::Find(context);
            image_.reset();
            const auto ratio = metrics.pixel_ratio_.width();
            if (!host) {
                throw std::runtime_error(
                    "NerionView requires a shared Metal, GLES 3 or Vulkan GPU window");
            }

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
            image_ = host->Draw(*root, **entry, ratio);
            if (!image_) {
                throw std::runtime_error("Could not sample the NerionView output");
            }
            error_.clear();
        } catch (const std::exception& error) {
            if (content_ == root) {
                error_ = error.what();
                SetAnimationLoop({});
            }
        }
        if (content_ != root) {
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
