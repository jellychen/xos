/**
 * @file preview-image.cc
 * @brief Decode ordinary images and rasterize self-contained SVG previews off the UI thread.
 */

#include "preview-image.h"
#include "../../platform/image.h"

#include <algorithm>
#include <cmath>
#include <components/ui/platform/system-fonts.h>
#include <components/ui/renderer/image-asset.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkStream.h>
#include <include/core/SkSurface.h>
#include <modules/svg/include/SkSVGDOM.h>

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Render vectors directly from memory without a filesystem or network resource provider.
 * @param bytes Complete SVG document.
 * @param edge Output bound independent of the declared document size.
 * @param dimensions Optional natural size, including documents with only a viewBox.
 * @return Transparent raster or null if the file cannot be previewed.
 */
sk_sp<SkImage> RenderVector(std::string_view bytes, int edge, SkISize* dimensions) {
    if (bytes.size() > 4 * 1024 * 1024 || bytes.find("<!ENTITY") != bytes.npos ||
        bytes.find("<svg") == bytes.npos) {
        return {};
    }
    SkMemoryStream stream(bytes.data(), bytes.size(), false);
    auto document = SkSVGDOM::Builder().setFontManager(UI::GetSystemFontManager()).make(stream);
    if (!document || !document->getRoot()) {
        return {};
    }
    auto viewport = document->containerSize();
    if (viewport.isEmpty()) {
        const auto& box = document->getRoot()->getViewBox();
        viewport        = box ? SkSize::Make(box->width(), box->height()) : SkSize::Make(300, 150);
    }
    if (viewport.isEmpty() || !std::isfinite(viewport.width()) ||
        !std::isfinite(viewport.height()) ||
        std::max(viewport.width(), viewport.height()) > 1000000) {
        return {};
    }
    const auto scale = static_cast<float>(edge) / std::max(viewport.width(), viewport.height());
    if (!std::isfinite(scale)) {
        return {};
    }
    const auto pixels  = [](float side) { return std::max(1, static_cast<int>(std::round(side))); };
    auto       surface = SkSurfaces::Raster(
        SkImageInfo::MakeN32Premul(
            pixels(viewport.width() * scale), pixels(viewport.height() * scale)));
    if (!surface) {
        return {};
    }
    document->setContainerSize(viewport);
    auto* canvas = surface->getCanvas();
    canvas->clear(SK_ColorTRANSPARENT);
    canvas->scale(scale, scale);
    document->render(canvas);
    if (dimensions) {
        *dimensions = SkISize::Make(pixels(viewport.width()), pixels(viewport.height()));
    }
    return surface->makeImageSnapshot();
}

}  // namespace

/**
 * @brief Recognize artwork by content so renamed images and historical files use the same path.
 * @param bytes Borrowed encoded input.
 * @param edge Maximum output side.
 * @param dimensions Optional original dimensions.
 * @return Immutable image independent of the input buffer.
 */
sk_sp<SkImage> DecodeArtwork(std::string_view bytes, int edge, SkISize* dimensions) {
    if (bytes.empty() || edge < 1 || edge > 2048) {
        return {};
    }
    if (bytes.starts_with("\xef\xbb\xbf")) {
        bytes.remove_prefix(3);
    }
    const auto first = bytes.find_first_not_of(" \t\r\n");
    if (first != bytes.npos && bytes[first] == '<') {
        return RenderVector(bytes.substr(first), edge, dimensions);
    }
#ifdef __APPLE__
    if (auto image = Platform::ImageThumbnail(bytes, edge, dimensions)) {
        return image;
    }
#endif
    return UI::Detail::DecodePreview(bytes, (edge > 160 ? 16 : 8) * 1024 * 1024, edge, dimensions);
}

/**
 * @brief Sample a bounded grid so small black vector icons remain legible in dark mode.
 * @param image Fully decoded raster. Pixel access never triggers a GPU readback.
 * @return Opaque backdrop for the view. The image itself retains its original alpha.
 */
SkColor ArtworkBackdrop(const SkImage& image) {
    constexpr SkColor charcoal = 0xff191919;
    SkPixmap          pixels;
    if (image.isOpaque() || !image.peekPixels(&pixels)) {
        return charcoal;
    }
    const auto dx    = std::max(1, pixels.width() / 24);
    const auto dy    = std::max(1, pixels.height() / 24);
    unsigned   count = 0, transparent = 0, ink = 0, dark = 0;
    for (int y = dy / 2; y < pixels.height(); y += dy) {
        for (int x = dx / 2; x < pixels.width(); x += dx) {
            const auto color = pixels.getColor(x, y);
            const auto alpha = SkColorGetA(color);
            ++count;
            transparent += alpha < 32;
            if (alpha >= 64) {
                ++ink;
                dark += SkColorGetR(color) * 3 + SkColorGetG(color) * 6 + SkColorGetB(color) < 1050;
            }
        }
    }
    return transparent * 8 >= count && dark * 2 > ink ? 0xffe6e8eb : charcoal;
}

}  // namespace XOS::PocketFolder
