/**
 * @file v.cc
 * @brief Keep reference image controls separate from lighting and printable surfaces.
 */
#include "v.h"
#include "../section/v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/event/reference-preview.h"
#include "components/nerion/scene/texture.h"
#include "components/ui/view/controller/basic/image.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Downsample once per active guide. Never retain the source after its document closes.
 * @param source Display texture with straight RGBA.
 * @return Small premultiplied thumbnail preserving the original proportions.
 */
sk_sp<SkImage> Thumbnail(const std::shared_ptr<const Nerion::Texture>& source) {
    static thread_local std::weak_ptr<const Nerion::Texture> last;
    static thread_local sk_sp<SkImage>                       cached;
    if (last.lock() == source && cached) {
        return cached;
    }
    const auto& bitmap  = source->GetImage();
    const auto [w, h]   = bitmap.size_;
    const auto     info = SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
    const SkPixmap pixels(info, bitmap.pixels_.data(), info.minRowBytes());
    const float    scale = std::min(1.f, 168.f / std::max(w, h));
    SkBitmap       result;
    if (!result.tryAllocPixels(SkImageInfo::MakeN32Premul(
            std::max(1, int(std::round(w * scale))), std::max(1, int(std::round(h * scale))))) ||
        !pixels.scalePixels(result.pixmap(), SkSamplingOptions(SkFilterMode::kLinear))) {
        return {};
    }
    result.setImmutable();
    last   = source;
    cached = result.asImage();
    return cached;
}
}

/**
 * @brief Make the preview itself a shortcut to frame the selected image.
 * @param state Snapshot with exactly one reference selected.
 * @param send Window-local action publisher.
 * @return Image inspector with one reversible opacity gesture.
 */
Node ReferenceInfo(const State& state, const Dispatch& send) {
    const auto& item   = state.objects_[state.active_];
    const auto  size   = item.reference_->GetImage().size_;
    const auto  pixels = std::to_string(size.width_) + " × " + std::to_string(size.height_) + " px";
    const bool  ready  = state.ViewportReady() && state.Movable(state.active_);
    auto        focus  = Glyph("focus", "@frameSelection", Bind(send, Command::VIEW_FRAME))
                     .Id("reference-focus")
                     .IconSize(14)
                     .Width(25)
                     .Height(25)
                     .Enabled(state.ViewportReady());
    return Section(
               "@referenceImage",
               "pbr-image",
               Build::Column().Children(
                   Row(11).Height(58).Children(
                       Build::Column()
                           .Width(82)
                           .Height(58)
                           .Radius(6)
                           .Attr("clip-to-outline", true)
                           .Background(Tone("#141416", "#ffffff"))
                           .Children(
                               Build::View("ImageView")
                                   .Width("100%")
                                   .Height("100%")
                                   .OnCreate<UI::ImageView>(
                                       [image = Thumbnail(item.reference_)](UI::ImageView& view) {
                                           view.SetFit(UI::ImageView::Fit::CONTAIN);
                                           view.SetImage(image);
                                       }),
                               ActionLayer("@frameSelection", Bind(send, Command::VIEW_FRAME))
                                   .Id("reference-frame")
                                   .Enabled(state.ViewportReady())),
                       Build::Column()
                           .Grow(1)
                           .Attr("flex-basis", 0)
                           .Gap(2)
                           .Children(
                               Build::Text(item.name_)
                                   .Height(18)
                                   .Color(kText)
                                   .FontSize(kBodySize)
                                   .Attr("text-overflow", "ellipsis")
                                   .Attr("wrap", false),
                               Label(pixels, kCaptionSize, kMuted),
                               Label("@guideOnly", kCaptionSize, kMuted)
                                   .Attr("wrap", false)
                                   .Attr("text-overflow", "ellipsis"))),
                   Build::Column()
                       .Attr("padding-top", 10)
                       .Children(Row(6).Height(28).Children(
                           Label("@guideOpacity", kBodySize, kMuted),
                           Build::Column()
                               .Height(28)
                               .Grow(1)
                               .Attr("flex-basis", 0)
                               .OnCreate<UI::ElementGroup>([value = item.reference_opacity_,
                                                            ready,
                                                            send](UI::ElementGroup& host) {
                                   auto field = std::make_shared<TransformField>(
                                       "reference-opacity", Translate("@guideOpacity"));
                                   host.AddChild(field);
                                   field->BindInteger(value, 0, 100, " %", [send](float next) {
                                       send(Command::REFERENCE_OPACITY, int(next));
                                   });
                                   field->SetEnabled(ready);
                               }),
                           Glyph(
                               "rotate-ccw", "@reset", Bind(send, Command::REFERENCE_OPACITY, 100))
                               .Id("reference-reset")
                               .Width(24)
                               .Height(26)
                               .IconSize(14)
                               .Enabled(ready && item.reference_opacity_ != 100)))),
               std::move(focus))
        .Id("reference-info");
}

/**
 * @brief Restore the committed opacity on Escape and keep the scene tree stationary on drag.
 * @param root Newly mounted view hierarchy.
 * @param state Source row for this gesture.
 * @param events Document publisher, retained weakly.
 */
void BindReference(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events) {
    const auto field =
        std::dynamic_pointer_cast<TransformField>(root.FindViewById("reference-opacity"));
    if (field && field->IsEnabled()) {
        field->SetScalarPreview([index = state.active_,
                                 base  = field->CommittedInteger(),
                                 weak  = std::weak_ptr(events)](std::optional<int> value) {
            if (const auto bus = weak.lock()) {
                bus->Publish(ReferencePreview{index, value.value_or(base)});
            }
        });
    }
}
}
