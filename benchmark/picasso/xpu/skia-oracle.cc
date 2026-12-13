/**
 * @file skia-oracle.cc
 * @brief Reject incomplete runs and report the worst pixel of each comparison.
 */
#include "skia-oracle.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <include/gpu/graphite/Image.h>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Inspect every pixel, including transparent pixels and the area outside the clip.
 * @param scene Current scenario key.
 * @param backend Name of the reference backend.
 * @param base Pixels before the draw for detecting skipped operations.
 * @param image Actual premultiplied Picasso output.
 * @param expected Native Skia pixels in the same channel order.
 * @param alternate Same scene drawn by the other Skia backend.
 * @param limit Maximum permitted per-channel error.
 * @return True for a pixel violation, missing draw or unexpected destination change.
 */
bool Mismatch(
    const SkiaScene& scene,
    const char*      backend,
    const Image&     base,
    const Image&     image,
    const SkPixmap&  expected,
    const SkPixmap&  alternate,
    unsigned         limit) {
    Require(image.Width() == expected.width() && image.Height() == expected.height());
    Require(image.Width() == alternate.width() && image.Height() == alternate.height());
    unsigned      rendered = 0, drawn = 0;
    unsigned      different = 0, over = 0, peak = 0;
    unsigned      conflicts = 0, compatibleErrors = 0;
    int           column = -1, line = -1;
    std::uint32_t actual = 0, reference = 0;
    for (int y = 0; y < image.Height(); ++y) {
        const auto  before = base.Row(y);
        const auto  row    = image.Row(y);
        const auto* data   = static_cast<const std::byte*>(expected.addr(0, y));
        const auto* other  = static_cast<const std::byte*>(alternate.addr(0, y));
        for (int x = 0; x < image.Width(); ++x) {
            std::uint32_t word, second;
            std::memcpy(&word, data + 4 * x, sizeof(word));
            std::memcpy(&second, other + 4 * x, sizeof(second));
            /*
             * A common byte can be within the tolerance of both references
             * only if the two intervals intersect. Keep all conflicts in
             * the original pass criterion, even when Picasso matches one.
             */
            bool conflict = false;
            if (word != second) {
                for (int shift = 0; shift < 32; shift += 8) {
                    const int a = (word >> shift) & 255, b = (second >> shift) & 255;
                    conflict |= unsigned(std::abs(a - b)) > 2 * limit;
                }
            }
            conflicts += conflict;
            drawn += row[x] != before[x];
            rendered += word != before[x];
            if (row[x] == word) {
                continue;
            }
            ++different;
            unsigned delta = 0;
            for (int shift = 0; shift < 32; shift += 8) {
                const int a = (row[x] >> shift) & 255, b = (word >> shift) & 255;
                delta = std::max(delta, unsigned(std::abs(a - b)));
            }
            over += delta > limit;
            compatibleErrors += !conflict && delta > limit;
            if (delta > peak) {
                peak      = delta;
                column    = x;
                line      = y;
                actual    = row[x];
                reference = word;
            }
        }
    }
    const bool preserve = scene.family_ == "blend" && scene.variant_ == "destination";
    const bool failed   = over || (drawn == 0) != preserve || (rendered == 0) != preserve;
    std::printf(
        "%.*s,%.*s,%.*s,%u,%s,%u,%u,%u,%d,%d,%08x,%08x,%u,%u,%u,%s,%u,%u\n",
        int(scene.family_.size()),
        scene.family_.data(),
        int(scene.variant_.size()),
        scene.variant_.data(),
        int(scene.operation_.size()),
        scene.operation_.data(),
        scene.mode_,
        backend,
        different,
        over,
        peak,
        column,
        line,
        actual,
        reference,
        drawn,
        rendered,
        limit,
        failed ? "fail" : "pass",
        conflicts,
        compatibleErrors);
    return failed;
}
}

/**
 * @brief Create a premultiplied raster surface and a device surface.
 * @param width Target width.
 * @param height Target height.
 */
SkiaOracle::SkiaOracle(int width, int height)
    : cpu_(SkSurfaces::Raster(
          SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType))),
      gpu_(width, height) {
    Require(bool(cpu_));
}

/**
 * @brief Drive both Skia targets using the test tile as their only image input.
 * @param scene Recipe identifier.
 * @param tile Original source pixels.
 * @param base Initial target for detecting unintentional empty draws.
 * @param cpu Picasso raster output.
 * @param gpu Picasso device output.
 * @param limit Maximum allowed difference in any channel.
 */
void SkiaOracle::Compare(
    const SkiaScene& scene,
    const Image&     tile,
    const Image&     base,
    const Image&     cpu,
    const Image&     gpu,
    unsigned         limit) {
    const auto info = cpu_->imageInfo().makeWH(tile.Width(), tile.Height());
    const auto bitmap =
        SkImages::RasterFromPixmapCopy(SkPixmap(info, tile.Pixels().data(), tile.RowBytes()));
    Require(bool(bitmap));
    DrawSkiaScene(*cpu_, scene, *bitmap);
    /*
     * The default Graphite recorder has no client ImageProvider. Raster images
     * would be silently skipped by drawImage and shaders on this recorder.
     */
    const auto texture = SkImages::TextureFromImage(gpu_.Surface().recorder(), bitmap.get());
    Require(bool(texture));
    DrawSkiaScene(gpu_.Surface(), scene, *texture);
    gpu_.Flush();
    const auto result = gpu_.Read();
    SkPixmap   pixels;
    Require(cpu_->peekPixels(&pixels));
    const SkPixmap graphite(cpu_->imageInfo(), result->data(0), result->rowBytes(0));
    cpu_failed_ += Mismatch(scene, "cpu", base, cpu, pixels, graphite, limit);
    gpu_failed_ += Mismatch(scene, "metal", base, gpu, graphite, pixels, limit);
    if (!seen_.emplace(scene.family_, scene.variant_, scene.operation_, scene.mode_).second) {
        throw std::runtime_error("Duplicate Skia case");
    }
}

/**
 * @brief Require every pair from the declared matrix, independent of pixel pass rate.
 * @return Whether the run was complete and accurate.
 */
bool SkiaOracle::Complete() const {
    constexpr unsigned kCases =
        29 * 10 * 2 + 5 * 2 * 4 + 3 * 3 * 4 + 4 * 3 * 2 + 1 + 25 * 6 * 2 + 11 * 4;
    std::fprintf(
        stderr,
        "skia_cases=%zu expected=%u cpu_failed=%u metal_failed=%u\n",
        seen_.size(),
        kCases,
        cpu_failed_,
        gpu_failed_);
    return seen_.size() == kCases && !cpu_failed_ && !gpu_failed_;
}
}
