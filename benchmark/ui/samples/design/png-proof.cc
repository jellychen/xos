/**
 * @file png-proof.cc
 * @brief Draws an XML-built view tree and reports pixel differences against a PNG export.
 */

#include "png-proof.h"

#include "ui/view/base/element.h"
#include "ui/view/base/element-host.h"

#include "include/codec/SkPngDecoder.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Write a fully encoded PNG using a Unicode-capable output filename.
 * @param path Destination supplied by the caller.
 * @param pixels Pixels and color space to encode.
 * @return True when the PNG was written successfully.
 */
bool WritePng(const std::filesystem::path& path, const SkPixmap& pixels) {
    const auto    filename = path.u8string();
    SkFILEWStream stream(reinterpret_cast<const char*>(filename.c_str()));
    if (!stream.isValid() || !SkPngEncoder::Encode(&stream, pixels, {})) {
        std::cerr << "Could not write PNG " << path << '\n';
        return false;
    }
    return true;
}

/**
 * @brief Load the reference at the actual output size and in the same sRGB representation.
 * @param path Reference PNG path.
 * @param info Expected image dimensions and pixel representation.
 * @param bitmap Receives usable reference pixels on success.
 * @return True when the reference was decoded without resizing.
 */
bool ReadReference(const std::filesystem::path& path, const SkImageInfo& info, SkBitmap& bitmap) {
    const auto filename = path.u8string();
    auto       stream   = SkFILEStream::Make(reinterpret_cast<const char*>(filename.c_str()));
    auto       codec    = stream ? SkPngDecoder::Decode(std::move(stream), nullptr) : nullptr;
    if (!codec) {
        std::cerr << "Could not read reference PNG " << path << '\n';
        return false;
    }
    if (codec->dimensions() != info.dimensions()) {
        std::cerr << "Reference is " << codec->dimensions().width() << 'x'
                  << codec->dimensions().height() << ", expected " << info.width() << 'x'
                  << info.height() << " physical pixels.\n";
        return false;
    }
    if (!bitmap.tryAllocPixels(info) || codec->getPixels(bitmap.pixmap()) != SkCodec::kSuccess) {
        std::cerr << "Could not decode reference pixels.\n";
        return false;
    }
    return true;
}

/**
 * @brief Compare canonical RGBA bytes, marking significant differences in magenta.
 * @param actual Rasterized frame in premultiplied 8-bit sRGB.
 * @param reference Equally sized frame in the same representation.
 * @param heatmap Writable equally sized opaque output.
 * @param tolerance Per-channel delta treated as insignificant.
 * @return True when all pixels are within tolerance.
 */
bool ComparePixels(
    const SkPixmap& actual,
    const SkPixmap& reference,
    const SkPixmap& heatmap,
    int             tolerance,
    bool            changesOnly) {
    // A single scan counts differences and derives their pixel bounds.
    std::size_t changed  = 0;
    int         maxDelta = 0;
    SkIRect     bounds   = SkIRect::MakeEmpty();
    for (int y = 0; y < actual.height(); ++y) {
        const auto* frame    = static_cast<const std::uint8_t*>(actual.addr(0, y));
        const auto* expected = static_cast<const std::uint8_t*>(reference.addr(0, y));
        auto*       mark     = static_cast<std::uint8_t*>(heatmap.writable_addr(0, y));
        for (int x = 0; x < actual.width(); ++x, frame += 4, expected += 4, mark += 4) {
            int delta = 0;
            for (int channel = 0; channel < 4; ++channel) {
                delta = std::max(delta, std::abs(int(frame[channel]) - int(expected[channel])));
            }
            maxDelta = std::max(maxDelta, delta);
            if (delta > tolerance) {
                ++changed;
                bounds.join(SkIRect::MakeXYWH(x, y, 1, 1));
                mark[0] = 255;
                mark[1] = 35;
                mark[2] = 150;
            } else {
                // A dimmed neutral frame keeps small differences easy to locate.
                mark[0] = mark[1] = mark[2] = (frame[0] + frame[1] + frame[2]) / 12 + 20;
            }
            mark[3] = 255;
        }
    }
    if (changesOnly && !changed) return true;
    std::cout << "Compared " << actual.width() << 'x' << actual.height() << ": " << changed
              << " differing pixels, maximum channel delta " << maxDelta << "/255, tolerance "
              << tolerance << '\n';
    if (changed) {
        std::cout << "Difference bounds: x=" << bounds.x() << " y=" << bounds.y()
                  << " width=" << bounds.width() << " height=" << bounds.height() << '\n';
    }
    return changed == 0;
}

}

/**
 * @brief Produce the screenshot and optionally compare the reference in the same pixel space.
 * @param root View tree whose logical layout is evaluated before rasterizing.
 * @param width Logical width in pixels.
 * @param height Logical height in pixels.
 * @param scale Output pixels per logical pixel.
 * @param output PNG destination for the actual image.
 * @param reference Optional path to the reference PNG.
 * @param difference PNG destination for the heat map when comparing.
 * @param tolerance Allowed per-channel delta from 0 through 255.
 * @param host Optional in-memory host for drawing open overlays.
 * @param changesOnly Skip matching outputs and diagnostics in batch comparisons.
 * @return Zero on match or export, one for invalid images or failed output, two for differences.
 */
int WriteProof(
    Element&                     root,
    int                          width,
    int                          height,
    float                        scale,
    const std::filesystem::path& output,
    const std::filesystem::path& reference,
    const std::filesystem::path& difference,
    int                          tolerance,
    ElementHost*                 host,
    bool                         changesOnly) {
    const int  pixelWidth  = static_cast<int>(std::lround(width * scale));
    const int  pixelHeight = static_cast<int>(std::lround(height * scale));
    const auto info        = SkImageInfo::Make(
        pixelWidth,
        pixelHeight,
        kRGBA_8888_SkColorType,
        kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB());
    auto surface = SkSurfaces::Raster(info);
    if (!surface) {
        std::cerr << "Could not allocate screenshot raster.\n";
        return 1;
    }
    auto& canvas = *surface->getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(scale, scale);
    if (host) {
        host->Draw(canvas, {pixelWidth, pixelHeight, scale, 0});
    } else {
        root.Layout(SkSize::Make(width, height));
        root.Paint(canvas);
    }
    SkPixmap actual;
    if (!surface->peekPixels(&actual)) {
        return 1;
    }
    if (reference.empty()) {
        return WritePng(output, actual) ? 0 : 1;
    }

    SkBitmap expected;
    SkBitmap heatmap;
    if (!ReadReference(reference, info, expected)) {
        return 1;
    }
    if (!heatmap.tryAllocPixels(info)) {
        std::cerr << "Could not allocate difference raster.\n";
        return 1;
    }
    const bool matches = ComparePixels(actual, expected.pixmap(), heatmap.pixmap(), tolerance, changesOnly);
    if (matches && changesOnly) return 0;
    if (!WritePng(output, actual) || !WritePng(difference, heatmap.pixmap())) {
        return 1;
    }
    return matches ? 0 : 2;
}

}
