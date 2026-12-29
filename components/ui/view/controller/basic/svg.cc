/**
 * @file svg.cc
 * @brief Parses and paints vector SVG assets with Skia SVG DOM.
 */

#include "svg.h"

#include "../../../assets/assets.h"
#include "../../../assets/skia.h"

#include "../../../renderer/fit-rect.h"
#include "../../../renderer/canvas-layer.h"
#include "../../attr/attributes.h"

#include "../../../backend/system-fonts.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "modules/svg/include/SkSVGDOM.h"

#include <filesystem>
#include <unordered_map>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kSvgAttribute[]        = "svg";
constexpr char kContentFitAttribute[] = "content-fit";
constexpr char kSrcAttribute[]        = "src";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kContain[] = "contain";
constexpr char kStretch[] = "stretch";

}

/**
 * @brief Construct an empty asset view.
 */
SvgView::SvgView() : Element(true, false) {
}

/**
 * @brief Dispose of the current Skia asset.
 */
SvgView::~SvgView() = default;

/**
 * @brief Invalidate the cached drawing after an asset or scale change.
 * @param candidate Candidate.
 */
void SvgView::ResetLayer(bool candidate) noexcept {
    if (layer_) {
        layer_->Reset();
    }
    painted_         = false;
    cache_candidate_ = candidate;
}

/**
 * @brief By default the renderer promotes repeatedly painted complex SVGs to device layers.
 * @param enabled Layer caching enabled to apply.
 */
void SvgView::SetLayerCachingEnabled(std::optional<bool> enabled) {
    if (enabled == cache_override_) {
        return;
    }
    cache_override_ = enabled;
    ResetLayer(cache_candidate_);
    Invalidate();
}

/**
 * @brief Apply properties for this view.
 * @param name Declarative property.
 * @param value Value to parse.
 * @return True if recognized and valid.
 */
bool SvgView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "layer-cache") {
        if (value == "auto") {
            SetLayerCachingEnabled();
            return true;
        }
        const auto enabled = Detail::ParseBoolean(value);
        if (enabled) {
            SetLayerCachingEnabled(*enabled);
        }
        return enabled.has_value();
    }
    if (name == kSvgAttribute) {
        return SetSvg(value);
    }
    if (name == kContentFitAttribute) {
        if (value != kContain && value != kStretch) {
            return false;
        }
        const bool stretch = value == kStretch;
        if (stretch_ != stretch) {
            stretch_ = stretch;
            Invalidate();
        }
        return true;
    }
    return name == kSrcAttribute ? LoadFile(value) : Element::SetAttribute(name, value);
}

/**
 * @brief Parse SVG text without requiring a source file.
 * @param xml Complete SVG text.
 * @return True when accepted.
 */
bool SvgView::SetSvg(std::string_view xml) {
    if (xml.size() <= 2048 && xml.find("href") == xml.npos && xml.find("url(") == xml.npos) {
        return LoadIcon(xml, false);
    }
    SkMemoryStream stream(xml.data(), xml.size(), false);
    return Load(stream, {});
}

/**
 * @brief Load an SVG document and establish its relative resource directory.
 * @param path Local SVG path.
 * @return True when accepted.
 */
bool SvgView::LoadFile(std::string_view path) {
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
 * @brief Share parsed packaged assets without sharing a mutable SVG viewport between UI threads.
 * @param path Absolute resource path, stable for the lifetime of the application.
 * @return True when the icon was loaded or reused.
 */
bool SvgView::LoadBundledFile(std::string_view path) {
    return Assets::IsUrl(path) ? LoadFile(path) : LoadIcon(path, true);
}

/**
 * @brief Parse an SVG and record its intrinsic viewport.
 * @param stream Borrowed SVG bytes.
 * @param directory Root for relative assets or empty for embedded assets.
 * @param source Source of the operation.
 * @param bundled Bundled.
 * @return True when the SVG was accepted.
 */
bool SvgView::LoadIcon(std::string_view source, bool bundled) {
    constexpr std::size_t kMaxIcons = 128;

    /**
     * @brief Parsed SVG document and dimensions used for cache selection.
     */
    struct Asset {
        /**
         * @brief Parsed document retained for subsequent painting.
         */
        sk_sp<SkSVGDOM> document_;

        /**
         * @brief Intrinsic dimensions of the source image.
         */
        SkSize size_;

        /**
         * @brief Whether this image qualifies for retained drawing.
         */
        bool candidate_;
    };

    static thread_local std::unordered_map<std::string, Asset> icons;
    static thread_local std::unordered_map<std::string, Asset> inlineIcons;
    auto&       cache = bundled ? icons : inlineIcons;
    std::string key(source);
    if (const auto it = cache.find(key); it != cache.end()) {
        ResetLayer(it->second.candidate_);
        document_ = it->second.document_;
        natural_  = it->second.size_;
        InvalidateMeasurement();
        return true;
    }
    SkMemoryStream stream(source.data(), source.size(), false);
    if (!(bundled ? LoadFile(source) : Load(stream, {}))) {
        return false;
    }
    if (!natural_.isEmpty() && (!bundled || cache.size() < kMaxIcons)) {
        if (cache.size() >= kMaxIcons) {
            cache.erase(cache.begin());
        }
        cache.emplace(std::move(key), Asset{document_, natural_, cache_candidate_});
    }
    return true;
}

/**
 * @brief Parse vector data and determine its natural Yoga size.
 * @param stream Borrowed SVG bytes.
 * @param directory Optional relative asset directory.
 * @return True when the parser produces an SVG DOM.
 */
bool SvgView::Load(SkStream& stream, std::string_view directory) {
    const auto        fonts     = GetSystemFontManager();
    auto              resources = Assets::Resources(directory);
    SkSVGDOM::Builder builder;
    builder.setFontManager(fonts);
    builder.setResourceProvider(
        skresources::DataURIResourceProviderProxy::Make(
            std::move(resources), skresources::ImageDecodeStrategy::kLazyDecode, fonts));
    auto document = builder.make(stream);
    if (!document || !document->getRoot()) {
        return false;
    }
    natural_ = document->containerSize();
    if (natural_.isEmpty()) {
        if (const auto& box = document->getRoot()->getViewBox(); box) {
            natural_ = SkSize::Make(box->width(), box->height());
        }
    }

    /*
     * Source size is a cheap first filter. Avoid a second parse or profiling timer on every icon.
     */
    constexpr std::size_t kMinVectorBytes = 8 * 1024;
    ResetLayer(!natural_.isEmpty() && stream.getLength() >= kMinVectorBytes);
    document_ = std::move(document);
    InvalidateMeasurement();
    return true;
}

/**
 * @brief Return the asset's natural size.
 * @return Logical width and height.
 */
SkSize SvgView::MeasureContent() const noexcept {
    return natural_;
}

/**
 * @brief Compose the asset in the available logical bounds.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Element-local clip.
 */
void SvgView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (!document_ || bounds.isEmpty()) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    if (natural_.isEmpty()) {
        document_->setContainerSize(SkSize::Make(bounds.width(), bounds.height()));
    } else {
        const auto target = stretch_ ? bounds : Detail::FitRect(natural_, bounds);
        canvas.translate(target.left(), target.top());
        canvas.scale(target.width() / natural_.width(), target.height() / natural_.height());
        document_->setContainerSize(natural_);
        if (IsLayerCachingEnabled()) {
            /*
             * Assets replaced every frame and one-shot exports never acquire an automatic layer.
             */
            if ((std::exchange(painted_, true) || cache_override_ == true) && PaintLayer(canvas)) {
                return;
            }
        }
    }
    document_->render(&canvas);
}

/**
 * @brief Draw the requested layer into the current canvas.
 * @param canvas Canvas borrowed for the drawing operation.
 * @return True if the operation succeeds.
 */
bool SvgView::PaintLayer(SkCanvas& canvas) {
    using Status = Detail::CanvasLayer::Status;
    if (!layer_) {
        layer_ = std::make_unique<Detail::CanvasLayer>();
    }
    const auto status = layer_->PrepareScaled(canvas, natural_);
    if (status == Status::UNAVAILABLE) {
        return false;
    }
    if (status == Status::CREATED) {
        auto&               target = layer_->BeginUpdate();
        SkAutoCanvasRestore guard(&target, true);
        const auto          density = layer_->GetMetrics().pixel_ratio_;
        target.clear(SK_ColorTRANSPARENT);
        target.scale(density.width(), density.height());
        document_->render(&target);
    }
    layer_->Paint(canvas, SkRect::MakeSize(natural_));
    return true;
}

}
