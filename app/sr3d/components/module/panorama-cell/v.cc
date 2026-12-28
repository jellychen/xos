/**
 * @file v.cc
 * @brief Display the shared IBL source without decoding textures on the UI thread.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../panorama-drag/v.h"
#include "../layout/v.h"
#include "app/sr3d/model/panorama.h"
#include "app/sr3d/event/light-preview.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkMatrix.h"
#include "common/format/format.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkShader.h"
#include "include/effects/SkDashPathEffect.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Paint the image well beneath its native text and hit target.
 */
class Thumbnail final : public UI::Element {
public:

    /**
     * @brief Share the worker's immutable RGBA buffer with Skia until its last draw.
     * @param image Empty for the initial selection target.
     */
    explicit Thumbnail(const std::shared_ptr<const Panorama>& image) {
        SetSize("100%", "100%");
        if (!image) {
            return;
        }
        SetAttribute("id", "ibl-pixels");
        aspect_         = float(image->source_width_) / std::max(1, image->source_height_);
        const auto info = SkImageInfo::Make(
            Panorama::preview_width_,
            Panorama::preview_height_,
            kRGBA_8888_SkColorType,
            kOpaque_SkAlphaType);
        if (image->preview_.size() != info.computeMinByteSize()) {
            return;
        }
        using Owner = std::shared_ptr<const Panorama>;
        image_      = SkImages::RasterFromPixmap(
            SkPixmap(info, image->preview_.data(), info.minRowBytes()),
            [](const void*, void* context) { delete static_cast<Owner*>(context); },
            new Owner(image));
    }

    /**
     * @brief Reflect temporary slider values without touching the source or document.
     * @param energy Relative brightness in percent.
     * @param rotation Horizontal turn in degrees.
     */
    void Preview(int energy, int rotation) {
        if (energy == energy_ && rotation == rotation_) {
            return;
        }
        energy_   = energy;
        rotation_ = rotation;
        Invalidate();
    }

private:

    /**
     * @brief Repeat longitude at the seam and keep arbitrary source aspect ratios intact.
     * @param canvas Inspector canvas.
     * @param bounds Available preview area.
     */
    void DrawPanorama(SkCanvas& canvas, const SkRect& bounds) const {
        if (bounds.isEmpty() || aspect_ <= 0) {
            return;
        }
        const float w = std::min(bounds.width(), bounds.height() * aspect_);
        const float h = w / aspect_;
        const auto  frame =
            SkRect::MakeXYWH(bounds.centerX() - w * .5f, bounds.centerY() - h * .5f, w, h);
        auto matrix = SkMatrix::Scale(w / image_->width(), h / image_->height());
        matrix.postTranslate(frame.left() - w * (rotation_ % 360) / 360.f, frame.top());
        SkPaint paint;
        paint.setShader(image_->makeShader(
            SkTileMode::kRepeat,
            SkTileMode::kClamp,
            SkSamplingOptions(SkFilterMode::kLinear),
            &matrix));
        if (energy_ != 100) {
            const float gain    = std::pow(energy_ * .01f, 1.f / 2.2f);
            const float scale[] = {gain, 0, 0,    0, 0, 0, gain, 0, 0, 0,
                                   0,    0, gain, 0, 0, 0, 0,    0, 1, 0};
            paint.setColorFilter(SkColorFilters::Matrix(scale));
        }
        canvas.drawRect(frame, paint);
    }

    /**
     * @brief Fade only the lower caption area, leaving the panorama unobscured above.
     * @param canvas Host canvas.
     * @param bounds Logical pixel rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        SkPaint paint;
        paint.setAntiAlias(true);
        if (!image_) {
            constexpr int kSquare = 8;
            paint.setColor(0xff313134);
            paint.setAntiAlias(false);
            for (int y = 0; y < bounds.height(); y += kSquare) {
                const int offset = (y / kSquare) % 2 * kSquare;
                for (int x = offset; x < bounds.width(); x += 2 * kSquare) {
                    canvas.drawRect(SkRect::MakeXYWH(x, y, kSquare, kSquare), paint);
                }
            }
            paint.setAntiAlias(true);
            constexpr float   kDash[] = {3, 2};
            static const auto dash    = SkDashPathEffect::Make({kDash, 2}, 0);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1);
            paint.setPathEffect(dash);
            paint.setColor(0xff58585f);
            canvas.drawRoundRect(bounds.makeInset(.5f, .5f), 5.5f, 5.5f, paint);
            return;
        }
        DrawPanorama(canvas, bounds);
        const SkPoint stops[] = {
            {0, bounds.bottom() - 42},
            {0,      bounds.bottom()}
        };
        constexpr std::array<SkColor, 3> colors{0x000b0c12, 0x580b0c12, 0xc007080b};
#if __has_include("include/effects/SkGradient.h")
        std::array<SkColor4f, 3> linear;
        std::ranges::transform(colors, linear.begin(), SkColor4f::FromColor);
        const SkGradient gradient(SkGradient::Colors(linear, SkTileMode::kClamp), {});
        paint.setShader(SkShaders::LinearGradient(stops, gradient));
#else
        paint.setShader(
            SkGradientShader::MakeLinear(stops, colors.data(), nullptr, 3, SkTileMode::kClamp));
#endif
        paint.setDither(true);
        canvas.drawRect(bounds, paint);
    }

    /**
     * @brief A retained raster image, empty before import.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Original width-to-height ratio and transient light controls.
     */
    float aspect_   = 2.f;
    int   energy_   = 100;
    int   rotation_ = 0;
};

/**
 * @brief Leave space for the original dimensions even with a long or localized basename.
 * @param image Selected file, without directory information.
 * @return Bottom-aligned caption with ellipsis for the name alone.
 */
Node Caption(const Panorama& image) {
    return Row(7)
        .Attr("position", "absolute")
        .Attr("left", 10)
        .Attr("right", 10)
        .Attr("bottom", 8)
        .Children(
            Icon("folder-open", 16, SK_ColorWHITE),
            Build::Text(image.name_)
                .Height(20)
                .FontSize(kBodySize)
                .Color("#ffffff")
                .Grow(1)
                .Attr("flex-basis", 0)
                .Attr("text-overflow", "ellipsis")
                .Attr("wrap", false)
                .Attr("text-vertical-align", "ink-center"),
            Label(
                Common::Format("{} × {}", image.source_width_, image.source_height_),
                kCaptionSize,
                "#f4f4f7")
                .Attr("text-vertical-align", "ink-center"));
}

}

/**
 * @brief Make the entire 2:1 well keyboard and pointer accessible.
 * @param state Document snapshot.
 * @param send Window action publisher.
 * @return One responsive file chooser with an optional replacement preview.
 */
Node PanoramaCell(const State& state, const Dispatch& send) {
    const auto& image   = state.lighting_.panorama_;
    const bool  loading = state.file_status_ == "@hdrLoading";
    const auto  action  = image ? "@hdrReplace" : "@hdrOpen";
    return Build::Column()
        .Id("ibl-preview")
        .Width("100%")
        .Attr("aspect-ratio", 2.f)
        .Radius(6)
        .Background("#29292c")
        .Attr("clip-to-outline", true)
        .Children(
            Build::Column()
                .Width("100%")
                .Height("100%")
                .Attr("position", "absolute")
                .Attr("left", 0)
                .Attr("top", 0)
                .OnCreate<UI::ElementGroup>(
                    [image,
                     energy   = state.lighting_.ibl_energy_,
                     rotation = state.lighting_.rotation_](UI::ElementGroup& host) {
                        const auto pixels = std::make_shared<Thumbnail>(image);
                        pixels->Preview(energy, rotation);
                        host.AddChild(pixels);
                    }),
            Build::If(bool(image), [&] { return Caption(*image); }),
            Build::If(
                !image || loading,
                [&] {
                    return Build::Column()
                        .Width("100%")
                        .Height("100%")
                        .Background(image ? "#a0101012" : "transparent")
                        .Attr("justify-content", "center")
                        .Attr("align-items", "center")
                        .Children(
                            Icon("ibl-add", 28, SK_ColorWHITE),
                            Build::Column()
                                .Attr("padding-top", 9)
                                .Children(Label(
                                    loading ? "@hdrLoading" : "@hdrOpen",
                                    kBodySize,
                                    "#ededee",
                                    "center")),
                            Label("HDR · JPG · PNG", kCaptionSize, "#b4b5bc", "center"));
                }),
            Build::If(
                image && !loading,
                [&] {
                    return Row(4)
                        .Id("ibl-gesture")
                        .Attr("position", "absolute")
                        .Attr("left", 8)
                        .Attr("top", 8)
                        .Height(23)
                        .PaddingHorizontal(7)
                        .Radius(6)
                        .Background("#c0151619")
                        .Opacity(0)
                        .Children(
                            Icon("pbr-drag", 14, SK_ColorWHITE),
                            Label("@panoramaDrag", kCaptionSize, "#ffffff")
                                .Id("ibl-gesture-caption"));
                }),
            Build::If(
                !image,
                [&] {
                    return ActionLayer(action, Bind(send, Command::IBL_LOAD))
                        .Id("hdr-open")
                        .Attr("border-width", 1)
                        .Attr("hover-border-color", "#6caaff")
                        .Attr("hover-background", Tone("#102973d6", "#124175b5"))
                        .Attr("focus-ring-color", "#83bbff")
                        .Attr("focus-ring-width", 1)
                        .Enabled(state.LightsReady());
                }),
            Build::If(
                image && !loading,
                [&] {
                    return Build::Column()
                        .Attr("position", "absolute")
                        .Attr("top", 0)
                        .Attr("left", 0)
                        .Width("100%")
                        .Height("100%")
                        .OnCreate<UI::ElementGroup>(
                            [rig = state.lighting_,
                             send,
                             animate = state.animate_,
                             ready   = state.LightsReady()](UI::ElementGroup& host) {
                                auto pad = std::make_shared<PanoramaDrag>(rig, send, animate);
                                host.AddChild(pad);
                                pad->SetEnabled(ready);
                            });
                }),
            Build::If(image && !loading, [&] {
                return Glyph("close", "@hdrClear", Bind(send, Command::IBL_CLEAR))
                    .Id("hdr-clear")
                    .Attr("svg-icon", LoadIconSource("close", SK_ColorWHITE))
                    .Attr("icon-color", "#ffffff")
                    .Attr("position", "absolute")
                    .Attr("right", 8)
                    .Attr("top", 8)
                    .Attr("button-color", "#ac0b0c0f")
                    .Attr("border-color", Tone("#2bffffff", "#20243d5a"))
                    .Attr("hover-background", "#ec3c3c40")
                    .Attr("focus-background", "#ec3c3c40")
                    .Attr("pressed-background", "#e418181a")
                    .Width(23)
                    .Height(23)
                    .PaddingHorizontal(0)
                    .Radius(12)
                    .IconSize(11)
                    .Enabled(state.LightsReady());
            }));
}

/**
 * @brief Keep the live preview in sync with the same draft delivered to the dashboard.
 * @param root Active native inspector tree.
 * @param events Document-local event bus.
 * @return An empty subscription when no image is visible.
 */
Subscriber::Subscription BindPanorama(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events) {
    const auto image = std::dynamic_pointer_cast<Thumbnail>(root.FindViewById("ibl-pixels"));
    if (!image) {
        return {};
    }
    if (auto pad = std::dynamic_pointer_cast<PanoramaDrag>(root.FindViewById("hdr-open"))) {
        pad->Connect(root, events);
    }
    return events->Subscribe<LightPreview>(
        [weak = std::weak_ptr(image)](const LightPreview& draft) {
            if (const auto preview = weak.lock()) {
                preview->Preview(draft.lighting_.ibl_energy_, draft.lighting_.rotation_);
            }
        });
}
}
