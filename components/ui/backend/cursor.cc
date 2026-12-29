/**
 * @file cursor.cc
 * @brief Resolves portable cursor keywords and local Skia cursor images.
 */

#include "cursor.h"

#include "../assets/assets.h"
#include "../assets/skia.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "modules/svg/include/SkSVGDOM.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Largest width or height of a custom pointer bitmap.
 */
constexpr int kMaxImageSize = 128;

/**
 * @brief CSS keyword names in the order of the public enum.
 */
constexpr std::string_view kKeywords[]{
    "auto",        "default",    "none",       "context-menu", "help",        "pointer",
    "progress",    "wait",       "cell",       "crosshair",    "text",        "vertical-text",
    "alias",       "copy",       "move",       "no-drop",      "not-allowed", "grab",
    "grabbing",    "e-resize",   "n-resize",   "ne-resize",    "nw-resize",   "s-resize",
    "se-resize",   "sw-resize",  "w-resize",   "ew-resize",    "ns-resize",   "nesw-resize",
    "nwse-resize", "col-resize", "row-resize", "all-scroll",   "zoom-in",     "zoom-out",
    "inherit",
};

/**
 * @brief Remove surrounding CSS whitespace.
 * @param value Borrowed token.
 * @return Trimmed token, possibly empty.
 */
std::string_view Trim(std::string_view value) {
    constexpr std::string_view kSpace = " \t\n\r\f";
    const auto                 first  = value.find_first_not_of(kSpace);
    return first == std::string_view::npos
               ? std::string_view{}
               : value.substr(first, value.find_last_not_of(kSpace) - first + 1);
}

/**
 * @brief Load a bounded local raster or static SVG for a cursor candidate.
 * @param url Local filename from the CSS value.
 * @param directory Base directory for a relative filename.
 * @return Raster image, or null if Skia cannot use the candidate.
 */
sk_sp<SkImage> LoadImage(std::string_view url, const std::filesystem::path& directory) {
    if (url.empty() || (!Assets::IsUrl(url) && url.find("://") != std::string_view::npos) ||
        url.find('\0') != std::string_view::npos) {
        return {};
    }
    const auto path = Assets::Resolve(directory, Assets::FromUtf8(url));
    auto       data = Assets::LoadData(Assets::ToUtf8(path));
    if (!data) {
        return {};
    }
    if (path.extension() == ".svg") {
        SkMemoryStream    stream(std::move(data));
        SkSVGDOM::Builder builder;
        builder.setResourceProvider(Assets::Resources(Assets::ToUtf8(Assets::Parent(path))));
        auto document = builder.make(stream);
        if (!document || !document->getRoot()) {
            return {};
        }
        auto size = document->containerSize();
        if (size.isEmpty()) {
            if (const auto& box = document->getRoot()->getViewBox(); box) {
                size = SkSize::Make(box->width(), box->height());
            }
        }
        if (!(size.width() > 0 && size.height() > 0 && size.width() <= kMaxImageSize &&
              size.height() <= kMaxImageSize)) {
            return {};
        }
        auto raster = SkSurfaces::Raster(
            SkImageInfo::MakeN32Premul(
                static_cast<int>(std::ceil(size.width())),
                static_cast<int>(std::ceil(size.height()))));
        if (!raster) {
            return {};
        }
        auto* canvas = raster->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        document->setContainerSize(size);
        document->render(canvas);
        return raster->makeImageSnapshot();
    }
    auto image = data ? SkImages::DeferredFromEncodedData(std::move(data)) : nullptr;
    if (!image || image->width() > kMaxImageSize || image->height() > kMaxImageSize) {
        return {};
    }
    return image->makeRasterImage();
}

/**
 * @brief Read an optional pair of cursor hotspot coordinates.
 * @param token Text following the URL.
 * @return Two finite numbers, zero defaults, or no value for invalid syntax.
 */
std::optional<std::array<float, 2>> ParseHotspot(std::string_view token) {
    std::array<float, 2> hotspot{};
    token = Trim(token);
    if (token.empty()) {
        return hotspot;
    }
    for (auto& coordinate : hotspot) {
        if (token.empty()) {
            return {};
        }
        const auto parsed = std::from_chars(token.data(), token.data() + token.size(), coordinate);
        if (parsed.ec != std::errc{} || !std::isfinite(coordinate)) {
            return {};
        }
        const auto remaining = std::string_view(parsed.ptr, token.data() + token.size());
        if (!remaining.empty() && Trim(remaining).size() == remaining.size()) {
            return {};
        }
        token = Trim(remaining);
    }
    return token.empty() ? std::optional{hotspot} : std::nullopt;
}

}

/**
 * @brief Resolve image candidates in order and retain the mandatory fallback shape.
 * @param style CSS cursor value.
 * @param directory Directory for relative filenames in url().
 * @return Parsed cursor or no value when the declaration is malformed.
 */
std::optional<Cursor> ParseCursorStyle(
    std::string_view             style,
    const std::filesystem::path& directory) {
    Cursor cursor;
    style = Trim(style);
    if (style == "inherit" || style == "unset") {
        cursor.shape_ = CursorKind::INHERIT;
        return cursor;
    }
    while (style.starts_with("url(")) {
        style = Trim(style.substr(4));
        const char quote =
            !style.empty() && (style.front() == '\'' || style.front() == '"') ? style.front() : ')';
        const auto close = style.find(quote, quote == ')' ? 0 : 1);
        if (close == std::string_view::npos) {
            return {};
        }
        const auto url = quote == ')' ? Trim(style.substr(0, close)) : style.substr(1, close - 1);
        style          = Trim(style.substr(close + (quote == ')' ? 0 : 1)));
        if (style.empty() || style.front() != ')') {
            return {};
        }
        style.remove_prefix(1);
        const auto comma = style.find(',');
        if (comma == std::string_view::npos) {
            return {};
        }
        const auto hotspot = ParseHotspot(style.substr(0, comma));
        if (!hotspot) {
            return {};
        }
        if (!cursor.image_) {
            cursor.image_ = LoadImage(url, directory);
            if (cursor.image_) {
                cursor.hot_x_ = static_cast<int>(
                    std::clamp((*hotspot)[0], 0.f, static_cast<float>(cursor.image_->width() - 1)));
                cursor.hot_y_ = static_cast<int>(std::clamp(
                    (*hotspot)[1], 0.f, static_cast<float>(cursor.image_->height() - 1)));
            }
        }
        style = Trim(style.substr(comma + 1));
    }
    if (style == "initial") {
        style = "auto";
    }
    const auto shape = std::ranges::find(kKeywords, style);
    if (shape == std::end(kKeywords) || *shape == "inherit") {
        return {};
    }
    cursor.shape_ = static_cast<CursorKind>(shape - std::begin(kKeywords));
    return cursor;
}

/**
 * @brief Use the canonical CSS keyword when looking up a native theme cursor.
 * @param shape Cursor shape.
 * @return Static keyword string, with the arrow as fallback.
 */
std::string_view GetCursorKeyword(CursorKind shape) noexcept {
    const auto index = static_cast<std::size_t>(shape);
    return index < std::size(kKeywords) ? kKeywords[index] : "default";
}

/**
 * @brief Convert the selected cursor image to the desktop backends' shared pixel format.
 * @param cursor Cursor with an optional CPU-backed image.
 * @param bitmap Owned destination.
 * @return True for a usable premultiplied BGRA bitmap.
 */
bool RasterizeCursor(const Cursor& cursor, SkBitmap& bitmap) {
    const auto& image = cursor.image_;
    if (!image || image->isTextureBacked() || image->width() > kMaxImageSize ||
        image->height() > kMaxImageSize) {
        return false;
    }
    const auto info = SkImageInfo::Make(
        image->width(), image->height(), kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    SkPixmap       source;
    sk_sp<SkImage> decoded;
    if (!image->peekPixels(&source)) {
        /*
         * Lazy CPU images can be decoded, while native cursors never download textures.
         */
        decoded = image->makeRasterImage();
        if (!decoded || !decoded->peekPixels(&source)) {
            return false;
        }
    }
    return bitmap.tryAllocPixels(info) && source.readPixels(bitmap.pixmap());
}

}
