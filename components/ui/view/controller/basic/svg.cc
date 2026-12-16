/**
 * @file svg.cc
 * @brief Parses and paints vector SVG assets with Skia SVG DOM.
 */

#include "svg.h"

#include "renderer/fit-rect.h"

#include "platform/system-fonts.h"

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
 * @brief Apply properties for this view.
 * @param name Declarative property.
 * @param value Value to parse.
 * @return True if recognized and valid.
 */
bool SvgView::SetAttribute(std::string_view name, std::string_view value) {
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
    SkMemoryStream stream(xml.data(), xml.size(), false);
    return Load(stream, {});
}

/**
 * @brief Load an SVG document and establish its relative resource directory.
 * @param path Local SVG path.
 * @return True when accepted.
 */
bool SvgView::LoadFile(std::string_view path) {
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
    constexpr std::size_t kMaxIcons = 128;
    using Asset = std::pair<sk_sp<SkSVGDOM>, SkSize>;
    static thread_local std::unordered_map<std::string, Asset> icons;
    std::string key(path);
    if (const auto it = icons.find(key); it != icons.end()) {
        document_ = it->second.first;
        natural_  = it->second.second;
        InvalidateMeasurement();
        return true;
    }
    if (!LoadFile(path)) {
        return false;
    }
    if (icons.size() < kMaxIcons && !natural_.isEmpty()) {
        icons.emplace(std::move(key), Asset{document_, natural_});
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
    const auto fonts = GetSystemFontManager();
    auto       resources =
        directory.empty()
                  ? nullptr
                  : skresources::FileResourceProvider::Make(SkString(directory.data(), directory.size()));
    SkSVGDOM::Builder builder;
    builder.setFontManager(fonts);
    builder.setResourceProvider(skresources::DataURIResourceProviderProxy::Make(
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
    }
    document_->render(&canvas);
}

}
