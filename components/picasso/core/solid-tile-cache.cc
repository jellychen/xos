/**
 * @file solid-tile-cache.cc
 * @brief Builds and blits small solid tiles with their original coverage.
 */

#include "solid-tile-cache.h"

#include "composite.h"
#include "rasterizer.h"
#include "../opt/composite-opt.h"
#include "../opt/fill.h"
#include "../geometry/path-geometry.h"
#include "../geometry/binary-rasterizer.h"

#include <algorithm>
#include <utility>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Tests whether all translated path coordinates stay in the supported raster domain.
 * @param bounds Local control hull of the path.
 * @param xOffset Integer horizontal placement.
 * @param yOffset Integer vertical placement.
 * @return True when the placement fits the standard path limits.
 */
bool InPathDomain(RasterBounds bounds, int xOffset, int yOffset) noexcept {
    constexpr int kLimit = 1048576;
    return bounds.left_ + xOffset >= -kLimit && bounds.right_ + xOffset <= kLimit &&
           bounds.top_ + yOffset >= -kLimit && bounds.bottom_ + yOffset <= kLimit;
}

}

/**
 * @brief Resolves a ready tile and applies the current destination clip at blit time.
 * @param target Writable CPU raster.
 * @param clip Visible integer pixel bounds.
 * @param path Source path in original coordinates.
 * @param retained Optional immutable ownership of that path.
 * @param xOffset Integer horizontal placement.
 * @param yOffset Integer vertical placement.
 * @param color Premultiplied solid paint color.
 * @param rule Interior winding convention.
 * @param antialias Coverage mode.
 * @param tolerance Curve tolerance.
 * @param opacity Paint opacity.
 * @return True when handled without the general path renderer.
 */
bool SolidTileCache::Draw(
    Image&                             target,
    RasterBounds                       clip,
    const Path&                        path,
    const std::shared_ptr<const Path>& retained,
    int                                xOffset,
    int                                yOffset,
    std::uint32_t                      color,
    FillRule                           rule,
    Antialias                          antialias,
    double                             tolerance,
    unsigned                           opacity) {
    /*
     * Binary edges truncate device coordinates towards zero. Translating an
     * already quantized local tile across the origin can move a crossing.
     */
    const bool translated = antialias == Antialias::NONE && (xOffset || yOffset);
    if (translated && (std::abs(xOffset) > 32768 || std::abs(yOffset) > 32768)) {
        return false;
    }
    /**
     * @brief Places a ready tile with clipping and blends it over the current destination.
     * @details The entry owns the source and its original bounds. A false result
     * requests a fresh scan of the path at the current placement.
     */
    const auto blit = [&](const Entry& entry) {
        if (!InPathDomain(entry.bounds_, xOffset, yOffset)) {
            return false;
        }
        if (antialias == Antialias::NONE && (entry.bounds_.left_ + xOffset < clip.left_ ||
                                             entry.bounds_.right_ + xOffset > clip.right_ ||
                                             entry.bounds_.top_ + yOffset < clip.top_ ||
                                             entry.bounds_.bottom_ + yOffset > clip.bottom_)) {
            return false;
        }

        /*
         * Binary tiles reach this point only after the full hull passes the clip test.
         * Opaque spans replace the destination without loading either bitmap.
         */
        if (!entry.opaque_.empty()) {
            const auto  stride = target.StridePixels();
            auto* const base   = target.Pixels().data();
            for (const auto& run : entry.opaque_) {
                for (int y = run.top_ + yOffset; y < run.bottom_ + yOffset; ++y) {
                    FillRun(
                        base + y * stride + (run.left_ + xOffset), run.right_ - run.left_, color);
                }
            }
            return true;
        }
        const auto visible = clip.Intersect(
            {entry.content_.left_ + xOffset,
             entry.content_.top_ + yOffset,
             entry.content_.right_ + xOffset,
             entry.content_.bottom_ + yOffset});
        if (!entry.rows_.empty()) {
            if (visible.IsEmpty()) {
                return true;
            }
            const int  tileX = entry.bounds_.left_ + xOffset;
            const int  tileY = entry.bounds_.top_ + yOffset;
            const auto src   = std::as_const(*entry.image_).Pixels();
            const auto dst   = target.Pixels();
#if defined(XOS_PICASSO_SIMD)
            static const auto blend = SelectImageBlendKernel();
#else
            constexpr auto blend = &BlendImageScalar;
#endif
            for (int y = visible.top_; y < visible.bottom_; ++y) {
                const auto row = entry.rows_[y - tileY];

                /**
                 * @brief Blends a preclassified source interval after clipping its two ends.
                 * @details The half-open range from begin to end is relative to the tile.
                 */
                const auto span = [&](int begin, int end) {
                    const int left  = std::max(begin, visible.left_ - tileX);
                    const int right = std::min(end, visible.right_ - tileX);
                    if (left < right) {
                        blend(
                            dst.subspan(
                                static_cast<std::size_t>(y) * target.StridePixels() + left + tileX,
                                right - left),
                            src.subspan(
                                static_cast<std::size_t>(y - tileY) * entry.image_->StridePixels() +
                                    left,
                                right - left));
                    }
                };
                span(row.left_, row.gap_left_);
                if (row.gap_right_ < row.right_) {
                    span(row.gap_right_, row.right_);
                }
            }
            return true;
        }
        RasterBlit(
            target,
            visible,
            *entry.image_,
            entry.bounds_.left_ + xOffset,
            entry.bounds_.top_ + yOffset,
            BlendOperator::SOURCE_OVER);
        return true;
    };

    for (const std::size_t index : {recent_, recent_ ^ 1u}) {
        const auto& entry = entries_[index];
        if (!entry.image_ || entry.color_ != color || entry.rule_ != rule ||
            entry.antialias_ != antialias || entry.tolerance_ != tolerance ||
            entry.opacity_ != opacity) {
            continue;
        }
        const bool samePath = entry.retained_
                                  ? entry.retained_.get() == &path
                                  : std::ranges::equal(entry.commands_, path.Commands());
        if (samePath) {
            recent_ = index;
            return (!translated || entry.translatable_) && blit(entry);
        }
    }

    /*
     * Keep the tiles small and retain only bounded command snapshots. Large
     * and rarely reused geometry still uses the regular span compositor.
     */
    constexpr std::size_t  kMaxCommands         = 512;
    constexpr std::int64_t kMaxPixels           = 8192;
    constexpr std::size_t  kMaxRetainedCommands = 2048;
    if (path.Commands().size() > (retained ? kMaxRetainedCommands : kMaxCommands)) {
        return false;
    }
    const auto bounds = PathControlHull(path);
    if (!InPathDomain(bounds, xOffset, yOffset)) {
        return false;
    }

    /*
     * Binary curves split at the physical clip edges before subdivision.
     * A tile rasterized before that projection is reusable only when fully visible.
     */
    if (antialias == Antialias::NONE &&
        (bounds.left_ + xOffset < clip.left_ || bounds.right_ + xOffset > clip.right_ ||
         bounds.top_ + yOffset < clip.top_ || bounds.bottom_ + yOffset > clip.bottom_)) {
        return false;
    }
    if (bounds.IsEmpty() ||
        RasterBounds{
            bounds.left_ + xOffset,
            bounds.top_ + yOffset,
            bounds.right_ + xOffset,
            bounds.bottom_ + yOffset}
            .Intersect(clip)
            .IsEmpty()) {
        return true;
    }
    const auto width  = bounds.right_ - bounds.left_;
    const auto height = bounds.bottom_ - bounds.top_;
    if (static_cast<std::int64_t>(width) * height > kMaxPixels) {
        return false;
    }

    Entry tile;
    tile.translatable_ = antialias == Antialias::NONE && CanTranslateBinary(path, tolerance);
    if (translated && !tile.translatable_) {
        return false;
    }
    if (!retained) {
        tile.commands_.assign(path.Commands().begin(), path.Commands().end());
    }
    tile.retained_  = retained;
    tile.bounds_    = bounds;
    tile.content_   = {bounds.right_, bounds.bottom_, bounds.left_, bounds.top_};
    tile.image_     = std::make_unique<Image>(width, height);
    tile.color_     = color;
    tile.rule_      = rule;
    tile.antialias_ = antialias;
    tile.tolerance_ = tolerance;
    tile.opacity_   = opacity;

    /*
     * Bound interval metadata independently from the bitmap. Complex masks
     * continue to use the existing dense or sparse tile blitter.
     */
    bool opaque         = antialias == Antialias::NONE && opacity == 255 && (color >> 24) == 255;
    int  nontransparent = 0;

    /**
     * @brief Stores the premultiplied source values corresponding to exact geometric coverage.
     * @details The region spans source-local pixels with identical coverage
     * before opacity and blending.
     */
    auto shade = [&](RasterBounds region, unsigned coverage) {
        const auto weight = (coverage * opacity + 127) / 255;
        const auto masked = weight == 255 ? color : ScalePixel(color, weight);
        if (masked == 0) {
            return;
        }
        if (opaque) {
            if (coverage == 255 && tile.opaque_.size() < 256) {
                tile.opaque_.push_back(region);
            } else {
                opaque = false;
                tile.opaque_.clear();
            }
        }
        nontransparent += (region.right_ - region.left_) * (region.bottom_ - region.top_);
        tile.content_.left_   = std::min(tile.content_.left_, region.left_);
        tile.content_.top_    = std::min(tile.content_.top_, region.top_);
        tile.content_.right_  = std::max(tile.content_.right_, region.right_);
        tile.content_.bottom_ = std::max(tile.content_.bottom_, region.bottom_);
        RasterFillRectangle(
            *tile.image_,
            {0, 0, width, height},
            region.left_ - bounds.left_,
            region.top_ - bounds.top_,
            region.right_ - region.left_,
            region.bottom_ - region.top_,
            masked,
            BlendOperator::SOURCE);
    };
    RasterizePath(
        path,
        bounds,
        rule,
        antialias,
        tolerance,
        &shade,
        [](void* data, RasterBounds region, unsigned coverage) {
            (*static_cast<decltype(shade)*>(data))(region, coverage);
        });

    /*
     * Analyze small reusable masks once. Sparse strokes often cover a few
     * edge pixels with a wide empty interior. Keep the ordinary rectangle
     * blitter for dense tiles to avoid additional calls on each scanline.
     */
    const int contentArea = tile.content_.IsEmpty()
                                ? 0
                                : (tile.content_.right_ - tile.content_.left_) *
                                      (tile.content_.bottom_ - tile.content_.top_);
    if (!opaque && width >= 16 && contentArea >= 256 && 2 * nontransparent < contentArea) {
        std::vector<SolidTileRow> rows(static_cast<std::size_t>(height));
        int                       covered = 0;
        for (int y = 0; y < height; ++y) {
            const auto pixels = std::as_const(*tile.image_).Row(y);
            int        left   = 0;
            int        right  = width;
            while (left < right && pixels[left] == 0) {
                ++left;
            }
            while (left < right && pixels[right - 1] == 0) {
                --right;
            }
            SolidTileRow row{left, right, right, right};
            int          run = 0;
            for (int x = left; x < right; ++x) {
                if (pixels[x] == 0) {
                    ++run;
                } else {
                    if (run >= 12 && run > row.gap_right_ - row.gap_left_) {
                        row.gap_left_  = x - run;
                        row.gap_right_ = x;
                    }
                    run = 0;
                }
            }
            rows[y] = row;
            covered += right - left - (row.gap_right_ - row.gap_left_);
        }
        if (2 * covered < contentArea) {
            tile.rows_ = std::move(rows);
        }
    }
    recent_ ^= 1u;
    entries_[recent_] = std::move(tile);
    return blit(entries_[recent_]);
}

}
