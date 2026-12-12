/**
 * @file rasterizer.cc
 * @brief Applies coverage spans to a CPU image using constant or sampled paint.
 */

#include "rasterizer.h"

#include "composite.h"
#include "../opt/fill.h"
#include "../opt/raster-sme.h"
#include "../opt/fill-workers.h"
#include "../geometry/rasterize.h"
#if defined(XOS_PICASSO_SIMD)
#include "../geometry/path-geometry.h"
#endif

#if defined(XOS_PICASSO_COVERAGE_CACHE)
#include "../geometry/coverage-cache.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Holds the state for a solid-color coverage writer.
 */
struct SolidPaint {
    /**
     * @brief Binds the destination once for all coverage callbacks of this draw.
     * @param image Destination image.
     * @param color Premultiplied source pixel.
     * @param operation Compositing operator.
     * @param opacity Paint coverage multiplier.
     */
    SolidPaint(
        Image&        image,
        std::uint32_t color,
        BlendOperator operation,
        unsigned      opacity) noexcept
        : pixels_(image.Pixels()),
          stride_(image.StridePixels()),
          color_(color),
          operation_(operation),
          opacity_(opacity) {
    }

    /**
     * @brief Writable storage borrowed once for all spans of this draw.
     */
    std::span<std::uint32_t> pixels_;

    /**
     * @brief Distance between destination row starts, measured in pixels.
     */
    std::size_t stride_;

    /**
     * @brief Premultiplied solid source before applying geometric coverage.
     */
    std::uint32_t color_;

    /**
     * @brief Compositing rule applied to each covered span.
     */
    BlendOperator operation_;

    /**
     * @brief Drawing opacity multiplied into geometric coverage.
     */
    unsigned opacity_;
};

/**
 * @brief Visits each contiguous pixel span of a rectangular region.
 * @param paint Destination storage and stride for this draw.
 * @param region Pixel rectangle within the image.
 * @param apply Pixel processing operation.
 */
void VisitPixels(const SolidPaint& paint, RasterBounds region, const auto& apply) {
    const auto pixels = paint.pixels_;
    const auto stride = paint.stride_;
    const auto width  = static_cast<std::size_t>(region.right_ - region.left_);
    const auto start  = static_cast<std::size_t>(region.top_) * stride + region.left_;

    /*
     * Full image rows are contiguous and can enter the optimized compositor once.
     */
    if (region.left_ == 0 && width == stride) {
        apply(pixels.subspan(start, width * (region.bottom_ - region.top_)));
        return;
    }
    for (int y = region.top_; y < region.bottom_; ++y) {
        apply(pixels.subspan(static_cast<std::size_t>(y) * stride + region.left_, width));
    }
}

/**
 * @brief Sends the complete clipped rectangle to the strided fill kernel.
 * @param paint Destination storage and stride for this draw.
 * @param region Nonempty raster-local pixel bounds.
 * @param color Replacement pixel.
 */
void FillSolid(const SolidPaint& paint, PixelRect region, std::uint32_t color) noexcept {
    const auto stride = paint.stride_;
    FillPixelRows(
        paint.pixels_.subspan(static_cast<std::size_t>(region.top_) * stride + region.left_),
        stride,
        region.right_ - region.left_,
        region.bottom_ - region.top_,
        color);
}

/**
 * @brief Composites a solid region, specializing source-over, opaque source, and clear.
 * @param data Pointer to current solid paint.
 * @param region Pixel region of constant coverage.
 * @param coverage Coverage from 1 to 255.
 */
void PaintSolid(void* data, RasterBounds region, unsigned coverage) {
    auto& paint = *static_cast<SolidPaint*>(data);
    coverage    = (coverage * paint.opacity_ + 127) / 255;
    if (paint.operation_ == BlendOperator::SOURCE_OVER) {
        const auto source = coverage == 255 ? paint.color_ : ScalePixel(paint.color_, coverage);
        if (source >> 24 == 0) {
            return;
        }
        if (region.bottom_ - region.top_ == 1) {
            auto row = paint.pixels_.subspan(
                static_cast<std::size_t>(region.top_) * paint.stride_ + region.left_,
                region.right_ - region.left_);
            /*
             * Opaque interior runs replace the destination. Avoid reading the
             * previous pixel or reclassifying alpha in the span compositor.
             */
            if ((source >> 24) == 255) {
                FillPixels(row, source);
            } else if (row.size() == 1) {
                row.front() = source + ScalePixel(row.front(), 255 - (source >> 24));
            } else {
                BlendSpan(row, source);
            }
            return;
        }
        if (source >> 24 == 255) {
            FillSolid(paint, region, source);
        } else {
            VisitPixels(paint, region, [source](auto pixels) { BlendSpan(pixels, source); });
        }
    } else if (
        coverage == 255 &&
        (paint.operation_ == BlendOperator::SOURCE || paint.operation_ == BlendOperator::CLEAR)) {
        const auto source = paint.operation_ == BlendOperator::SOURCE ? paint.color_ : 0;
        FillSolid(paint, region, source);
    } else {
        VisitPixels(paint, region, [&paint, coverage](auto pixels) {
            for (auto& pixel : pixels) {
                pixel = CompositePixel(pixel, paint.color_, coverage, paint.operation_);
            }
        });
    }
}

/**
 * @brief Composite a single antialiased edge sample with full paint opacity.
 * @param source Opaque ARGB paint before coverage.
 * @param destination Previously stored premultiplied pixel.
 * @param coverage Geometric weight in the range zero through 255.
 * @return Source-over pixel with independent nearest rounding on each contribution.
 */
[[nodiscard]] std::uint32_t
BlendEdge(std::uint32_t source, std::uint32_t destination, unsigned coverage) noexcept {
    /*
     * Complementary weights preserve identical colors exactly. The odd
     * denominator rules out half-integer ties in either rounded contribution.
     */
    if (source == destination) {
        return source;
    }
    return ScalePixel(source, coverage) + ScalePixel(destination, 255 - coverage);
}

/**
 * @brief Write an opaque source over disjoint runs without per-span paint dispatch.
 * @param data Borrowed opaque solid paint valid for this draw.
 * @param region Clipped, nonempty destination rectangle.
 * @param coverage Geometric coverage in the range one through 255.
 */
void PaintOpaque(void* data, RasterBounds region, unsigned coverage) {
    /*
     * Rectangles can cover several rows. Keep their strided fill and vector
     * blend kernels, leaving the common single-row case free of setup work.
     */
    const auto& paint = *static_cast<SolidPaint*>(data);
    if (region.bottom_ != region.top_ + 1) {
        if (coverage < 255 && region.right_ == region.left_ + 1) {
            /*
             * A fractional vertical rectangle edge has one source value
             * across many rows. Scale it once and walk the true image stride.
             */
            const auto source = ScalePixel(paint.color_, coverage);
            for (int y = region.top_; y < region.bottom_; ++y) {
                auto& pixel = paint.pixels_[y * paint.stride_ + region.left_];
                pixel       = source + ScalePixel(pixel, 255 - coverage);
            }
            return;
        }
        PaintSolid(data, region, coverage);
        return;
    }
    auto* const first = paint.pixels_.data() + region.top_ * paint.stride_ + region.left_;
    const auto  width = static_cast<std::size_t>(region.right_ - region.left_);
    if (coverage == 255) {
        FillRun(first, width, paint.color_);
    } else if (width == 1) {
        *first = BlendEdge(paint.color_, *first, coverage);
    } else {
        BlendSpan({first, width}, ScalePixel(paint.color_, coverage));
    }
}

#if defined(XOS_PICASSO_COVERAGE_CACHE)
/**
 * @brief Consume a complete opaque paint mask without indirect calls for each edge pixel.
 * @param data Borrowed opaque paint and destination storage.
 * @param clip Device bounds defining the origin of the stored runs.
 * @param edges Individual covered pixels in arbitrary order, borrowed during this call.
 * @param runs Remaining disjoint clip-relative coverage, valid only during this call.
 */
void ReplayOpaque(
    void*                        data,
    RasterBounds                 clip,
    std::span<const CoverageRun> edges,
    std::span<const CoverageRun> runs) {
    /*
     * All offsets are relative to the validated clip. Cache only source
     * coverage, reading the destination afresh for every fractional pixel.
     */
    const auto& paint = *static_cast<SolidPaint*>(data);
    auto* const base  = paint.pixels_.data() + clip.top_ * paint.stride_ + clip.left_;
    for (const auto& edge : edges) {
        auto& pixel = base[edge.top_ * paint.stride_ + edge.left_];
        pixel       = BlendEdge(paint.color_, pixel, edge.coverage_);
    }
    for (const auto& run : runs) {
        if (run.coverage_ == 255 && run.top_ + 1 == run.bottom_) {
            FillRun(
                base + run.top_ * paint.stride_ + run.left_, run.right_ - run.left_, paint.color_);
            continue;
        }
        PaintOpaque(
            data,
            {clip.left_ + run.left_,
             clip.top_ + run.top_,
             clip.left_ + run.right_,
             clip.top_ + run.bottom_},
            run.coverage_);
    }
}
#endif

/**
 * @brief Emits coverage with optional reuse of the original translated geometry.
 * @param path Source geometry.
 * @param bounds Clip in destination coordinates.
 * @param rule Interior winding convention.
 * @param antialias Coverage mode.
 * @param tolerance Curve approximation error.
 * @param data Coverage writer state.
 * @param writer Consumer of destination regions.
 * @param cache Optional canvas cache.
 * @param translation Integral offset from source to destination.
 */
void RasterizeDraw(
    const Path&    path,
    RasterBounds   bounds,
    FillRule       rule,
    Antialias      antialias,
    double         tolerance,
    void*          data,
    CoverageWriter writer,
    CoverageCache* cache,
    Point          translation) {
    if (translation.x_ != 0.0 || translation.y_ != 0.0) {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
        if (cache && cache->RasterizeTranslated(
                         path,
                         bounds,
                         static_cast<int>(translation.x_),
                         static_cast<int>(translation.y_),
                         rule,
                         antialias,
                         tolerance,
                         data,
                         writer)) {
            return;
        }
#endif
        const auto device = TransformPath(path, {.tx_ = translation.x_, .ty_ = translation.y_});
        RasterizePath(device, bounds, rule, antialias, tolerance, data, writer, cache);
        return;
    }
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /*
     * Only device-space replay can use clip-relative offsets directly.
     */
    const auto batch = writer == PaintOpaque ? ReplayOpaque : nullptr;
    RasterizePath(path, bounds, rule, antialias, tolerance, data, writer, cache, nullptr, batch);
#else
    RasterizePath(path, bounds, rule, antialias, tolerance, data, writer, cache);
#endif
}

#if defined(XOS_PICASSO_SIMD)
/**
 * @brief Shades a large solid path in scanline order with preweighted source pixels.
 * @param paint Full-opacity source replacement or opaque source-over paint.
 * @param path Device-space fill geometry.
 * @param bounds Destination clip.
 * @param rule Fill convention.
 * @param tolerance Permitted curve error.
 * @param cache Optional reusable geometry cache.
 * @param translation Integral placement in the destination.
 */
void RasterizeAntialiasedSolid(
    SolidPaint&    paint,
    const Path&    path,
    RasterBounds   bounds,
    FillRule       rule,
    double         tolerance,
    CoverageCache* cache,
    Point          translation) {
    std::array<std::uint32_t, 256> shades;
    for (unsigned i = 0; i < shades.size(); ++i) {
        shades[i] = ScalePixel(paint.color_, i);
    }

    /**
     * @brief Finishes the edge pixels and the interior of each scanline together.
     * @param rect Nonempty visible run.
     * @param mask Geometric coverage byte.
     */
    auto shade = [&](RasterBounds rect, unsigned mask) {
        if (rect.bottom_ - rect.top_ != 1) {
            PaintSolid(&paint, rect, mask);
            return;
        }
        auto row = paint.pixels_.subspan(
            static_cast<std::size_t>(rect.top_) * paint.stride_ + rect.left_,
            rect.right_ - rect.left_);
        if (mask == 255) {
            FillPixels(row, paint.color_);
            return;
        }
        const auto source = shades[mask];
        for (auto& pixel : row) {
            pixel = source + ScalePixel(pixel, 255 - mask);
        }
    };
    RasterizeDraw(
        path,
        bounds,
        rule,
        Antialias::GRAY,
        tolerance,
        &shade,
        [](void* ptr, RasterBounds rect, unsigned mask) {
            (*static_cast<decltype(shade)*>(ptr))(rect, mask);
        },
        cache,
        translation);
}
#endif

#if defined(XOS_PICASSO_CAN_RASTER_SME)
/**
 * @brief Buffers wide replacement spans to amortize the switch into streaming mode.
 * @param paint Pixel address, pitch and final replacement color.
 * @param path Device-space fill geometry.
 * @param bounds Destination clip.
 * @param rule Fill convention.
 * @param tolerance Permitted curve error in device pixels.
 * @param cache Optional reusable geometry cache.
 * @param translation Integer placement in the destination.
 */
void RasterizeBinarySolid(
    SolidPaint&    paint,
    const Path&    path,
    RasterBounds   bounds,
    FillRule       rule,
    double         tolerance,
    CoverageCache* cache,
    Point          translation) {
    std::array<RasterBounds, 64> runs;
    std::size_t                  used = 0;

    /**
     * @brief Writes narrow runs directly and batches disjoint wide replacements.
     * @param rect Nonempty covered pixel region.
     * @param mask Geometric coverage byte.
     */
    auto collect = [&](RasterBounds rect, unsigned mask) {
        if (rect.right_ - rect.left_ < 64) {
            PaintSolid(&paint, rect, mask);
            return;
        }
        runs[used++] = rect;
        if (used == runs.size()) {
            FillRunsSme(paint.pixels_.data(), paint.stride_, runs, paint.color_);
            used = 0;
        }
    };
    RasterizeDraw(
        path,
        bounds,
        rule,
        Antialias::NONE,
        tolerance,
        &collect,
        [](void* ptr, RasterBounds region, unsigned mask) {
            (*static_cast<decltype(collect)*>(ptr))(region, mask);
        },
        cache,
        translation);
    if (used) {
        FillRunsSme(paint.pixels_.data(), paint.stride_, std::span(runs).first(used), paint.color_);
    }
}
#endif

/**
 * @brief Runs a sampled source through the shared geometry writer without virtual dispatch.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Geometry in device coordinates.
 * @param source Color sampler at a device position.
 * @param rule Path fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param tolerance Curve approximation in device pixels.
 * @param opacity Coverage multiplier from 0 to 255.
 * @param origin Offset from raster-local sample coordinates to root device space.
 */
void RasterSample(
    Image&        image,
    RasterBounds  bounds,
    const Path&   path,
    const auto&   source,
    FillRule      rule,
    BlendOperator operation,
    Antialias     antialias,
    double        tolerance,
    unsigned      opacity,
    Point         origin) {
    /**
     * @brief Samples a transformed image and composites it over one covered region.
     * @param region Raster-local pixel rectangle.
     * @param mask Uniform geometric coverage.
     */
    auto paint = [&image, &source, operation, opacity, origin](RasterBounds region, unsigned mask) {
        const auto coverage = (mask * opacity + 127) / 255;
        const auto pixels   = image.Pixels();
        const auto stride   = image.StridePixels();
        for (int y = region.top_; y < region.bottom_; ++y) {
            for (int x = region.left_; x < region.right_; ++x) {
                auto& pixel = pixels[static_cast<std::size_t>(y) * stride + x];
                pixel       = CompositePixel(
                    pixel,
                    source.Sample({x + 0.5 + origin.x_, y + 0.5 + origin.y_}),
                    coverage,
                    operation);
            }
        }
    };
    RasterizePath(
        path,
        bounds,
        rule,
        antialias,
        tolerance,
        &paint,
        [](void* data, RasterBounds region, unsigned mask) {
            (*static_cast<decltype(paint)*>(data))(region, mask);
        });
}

}

/**
 * @brief Shades covered gradient spans in small contiguous blocks.
 */
class GradientRaster {
public:

    /**
     * @brief Retains raster state for one gradient draw.
     * @param target Destination using raster-local coordinates.
     * @param gradient Source using root device coordinates.
     * @param operation Compositing operation.
     * @param opacity Coverage multiplier.
     * @param origin Raster origin in root device coordinates.
     * @param gradientMap Coordinates of an affine source, or null for device sampling.
     */
    GradientRaster(
        Image&          target,
        const Gradient& gradient,
        BlendOperator   operation,
        unsigned        opacity,
        Point           origin,
        const Affine*   gradientMap) noexcept
        : target_(target),
          gradient_(gradient),
          operation_(operation),
          opacity_(opacity),
          origin_(origin),
          gradient_map_(gradientMap) {
        /*
         * Opaque linear samples are equivalent under SOURCE and SOURCE_OVER,
         * including at partially covered geometry edges. Use the direct copy path.
         */
        if (operation_ == BlendOperator::SOURCE_OVER && gradient_.kind_ == Gradient::Kind::LINEAR &&
            gradient_.extend_ != GradientExtend::NONE && !gradient_.stops_.empty() &&
            std::ranges::all_of(gradient_.stops_, [](const ColorStop& stop) {
                return (stop.color_ >> 24) == 255;
            })) {
            operation_ = BlendOperator::SOURCE;
        }
    }

    /**
     * @brief Dispatches one covered region from geometry to the span painter.
     * @param data Pointer to the current gradient raster state.
     * @param region Disjoint region of uniform geometric coverage.
     * @param mask Coverage within the region.
     */
    static void Write(void* data, RasterBounds region, unsigned mask) {
        static_cast<GradientRaster*>(data)->Paint(region, mask);
    }

private:

    /**
     * @brief Chooses per-row, per-column or sampled raster painting.
     * @param region Received rectangle of covered pixels.
     * @param mask Geometric coverage from 0 to 255.
     */
    void Paint(RasterBounds region, unsigned mask) {
        const auto coverage = (mask * opacity_ + 127) / 255;
        if (coverage == 0 || operation_ == BlendOperator::DESTINATION) {
            return;
        }

        /*
         * A vertical linear gradient is constant along each scanline and
         * can use the same compositor as solid paint.
         */
        const bool linear = gradient_map_ == nullptr && gradient_.kind_ == Gradient::Kind::LINEAR;
        if (linear && gradient_.from_.x_ == gradient_.to_.x_) {
            for (int y = region.top_; y < region.bottom_; ++y) {
                const auto color =
                    gradient_.Sample({region.left_ + 0.5 + origin_.x_, y + 0.5 + origin_.y_});
                SolidPaint paint{target_, color, operation_, opacity_};
                PaintSolid(&paint, {region.left_, y, region.right_, y + 1}, mask);
            }
            return;
        }

        const auto pixels      = target_.Pixels();
        const auto stride      = target_.StridePixels();
        const bool repeatedRow = linear && gradient_.from_.y_ == gradient_.to_.y_;

        /*
         * Large non-axis-aligned spans amortize the table setup. Tiny or
         * one-dimensional fills keep using direct interpolation.
         */
        constexpr int         kMinimumTablePixels = 65536;
        constexpr std::size_t kTableSize          = 8192;
        const auto            height              = region.bottom_ - region.top_;
        const auto            width               = region.right_ - region.left_;
        if (repeatedRow && !gradient_.horizontal_row_.empty()) {
            const double offset = region.left_ + origin_.x_ - gradient_.horizontal_left_;
            if (offset >= 0 && offset == std::floor(offset) &&
                offset + width <= gradient_.horizontal_row_.size()) {
                const auto row =
                    std::span(gradient_.horizontal_row_)
                        .subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(width));
                const bool replace =
                    coverage == 255 &&
                    (operation_ == BlendOperator::SOURCE ||
                     (operation_ == BlendOperator::SOURCE_OVER && gradient_.horizontal_opaque_));
                if (replace) {
                    RepeatPixelRow(
                        pixels.subspan(
                            static_cast<std::size_t>(region.top_) * stride + region.left_),
                        stride,
                        row,
                        height);
                } else {
                    for (int y = region.top_; y < region.bottom_; ++y) {
                        auto dest = pixels.subspan(
                            static_cast<std::size_t>(y) * stride + region.left_, row.size());
                        CompositeImageSpan(dest, row, coverage, operation_);
                    }
                }
                return;
            }
        }
        if (!repeatedRow && !gradient_.color_runs_ && table_.empty() &&
            gradient_.interpolation_ == GradientInterpolation::PREMULTIPLIED &&
            static_cast<std::int64_t>(width) * height >= kMinimumTablePixels) {
            table_.resize(kTableSize);
            gradient_.BuildColorTable(table_);
        }
        if (!repeatedRow && coverage == 255 && operation_ == BlendOperator::SOURCE) {
            /*
             * Write final samples directly to their native row. The immutable color table can
             * be read by all bands, including on pitched targets with an active layer origin.
             */
            /*
             * For integral axis deltas, translation by (dy/g, -dx/g) preserves the
             * dot product exactly. Limit coordinates to the 1/256 grid so both products
             * and their sum fit in the 53 significant bits of a double.
             */
            int period = height, shift = 0;
            if (linear && gradient_.color_runs_ && height > 1) {
                const auto   a = gradient_.from_, b = gradient_.to_;
                const double x = b.x_ - a.x_, y = b.y_ - a.y_;
                const double bound = std::max(
                    {std::abs(region.left_ + origin_.x_),
                     std::abs(region.right_ + origin_.x_),
                     std::abs(region.top_ + origin_.y_),
                     std::abs(region.bottom_ + origin_.y_)});
                if (a.x_ * 256 == std::floor(a.x_ * 256) && a.y_ * 256 == std::floor(a.y_ * 256) &&
                    x == std::floor(x) && y == std::floor(y) && bound <= 1048576) {
                    const int ix = static_cast<int>(x), iy = static_cast<int>(y);
                    const int divisor = std::gcd(ix, iy);
                    period            = std::abs(ix) / divisor;
                    shift             = (ix < 0 ? -iy : iy) / divisor;
                }
            }
            const double reflection = 2 * (gradient_.from_.y_ - origin_.y_) - 1;
            const bool   mirror     = gradient_.color_runs_ &&
                                gradient_.kind_ == Gradient::Kind::RADIAL && !gradient_map_ &&
                                reflection == std::floor(reflection);
            ForPixelRows(width, height, [&](std::size_t first, std::size_t end) noexcept {
                for (auto row = first; row < end; ++row) {
                    const auto y = region.top_ + static_cast<int>(row);
                    if (mirror) {
                        /*
                         * Reuse only rows completed by this worker within this coverage region.
                         * Equal absolute distances from the center produce identical samples.
                         */
                        const double previous = reflection - y;
                        if (previous >= region.top_ + static_cast<int>(first) && previous < y) {
                            std::copy_n(
                                pixels.data() + static_cast<std::size_t>(previous) * stride +
                                    region.left_,
                                width,
                                pixels.data() + static_cast<std::size_t>(y) * stride +
                                    region.left_);
                            continue;
                        }
                    }
                    auto dest =
                        pixels.subspan(static_cast<std::size_t>(y) * stride + region.left_, width);
                    int exposed = 0;
                    if (row - first >= static_cast<std::size_t>(period) &&
                        std::abs(shift) < width) {
                        const auto previous = pixels.subspan(
                            static_cast<std::size_t>(y - period) * stride + region.left_, width);
                        const int count = width - std::abs(shift);
                        std::copy_n(
                            previous.data() + std::max(0, shift),
                            count,
                            dest.data() + std::max(0, -shift));
                        exposed = shift > 0 ? count : 0;
                        dest    = dest.subspan(exposed, std::abs(shift));
                    }
                    gradient_.SampleRow(
                        {region.left_ + exposed + 0.5 + origin_.x_, y + 0.5 + origin_.y_},
                        dest,
                        table_,
                        gradient_map_);
                }
            });
            return;
        }
        for (int left = region.left_; left < region.right_;) {
            /*
             * Keep one block hot across rows. Horizontal gradients reuse the
             * exact same source pixels, including repeating and reflected stops.
             */
            const auto count =
                std::min(colors_.size(), static_cast<std::size_t>(region.right_ - left));
            const auto colors = std::span(colors_).first(count);
            if (repeatedRow) {
                gradient_.SampleRow(
                    {left + 0.5 + origin_.x_, region.top_ + 0.5 + origin_.y_},
                    colors,
                    table_,
                    gradient_map_);
            }
            /*
             * A horizontal source is identical on every row. Once full replacement is
             * established for a block, its destination never needs to be loaded or blended.
             */
            const bool overwrite = repeatedRow && coverage == 255 &&
                                   (operation_ == BlendOperator::SOURCE ||
                                    (operation_ == BlendOperator::SOURCE_OVER &&
                                     std::ranges::all_of(colors, [](std::uint32_t pixel) {
                                         return pixel >> 24 == 255;
                                     })));
            for (int y = region.top_; y < region.bottom_; ++y) {
                if (!repeatedRow) {
                    gradient_.SampleRow(
                        {left + 0.5 + origin_.x_, y + 0.5 + origin_.y_},
                        colors,
                        table_,
                        gradient_map_);
                }
                const auto dest =
                    pixels.subspan(static_cast<std::size_t>(y) * stride + left, count);
                if (overwrite) {
                    std::ranges::copy(colors, dest.begin());
                } else {
                    CompositeImageSpan(dest, colors, coverage, operation_);
                }
            }
            left += static_cast<int>(count);
        }
    }

    /**
     * @brief Writable raster receiving the sampled gradient.
     */
    Image& target_;

    /**
     * @brief Gradient in root device coordinates, borrowed for this draw.
     */
    const Gradient& gradient_;

    /**
     * @brief Compositing rule applied to each covered span.
     */
    BlendOperator operation_;

    /**
     * @brief Drawing opacity multiplied into geometric coverage.
     */
    unsigned opacity_;

    /**
     * @brief Root-space offset of the active raster.
     */
    Point origin_;

    /**
     * @brief Borrowed inverse gradient map, or null for root device coordinates.
     */
    const Affine* gradient_map_;

    /**
     * @brief Scratch pixels for one contiguous gradient span.
     */
    std::array<std::uint32_t, 256> colors_{};

    /**
     * @brief Lazily built color intervals for large two-dimensional gradient fills.
     */
    std::vector<std::uint32_t> table_;
};

/**
 * @brief Renders an axis-aligned rectangle using analytic or center-sampled coverage.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param rectangle Device-space rectangle.
 * @param color Premultiplied solid source.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFillRectangle(
    Image&        image,
    RasterBounds  bounds,
    Rect          rectangle,
    std::uint32_t color,
    BlendOperator operation,
    Antialias     antialias,
    unsigned      opacity) {
    SolidPaint paint{image, color, operation, opacity};
    RasterizeRectangle(rectangle, bounds, antialias, &paint, PaintSolid);
}

/**
 * @brief Paints rectangle coverage directly with a device-space gradient.
 * @param image Destination raster.
 * @param bounds Visible clip in raster pixels.
 * @param rectangle Rectangle in raster coordinates.
 * @param gradient Unmapped gradient sampled in root device coordinates.
 * @param operation Blend operator.
 * @param antialias Coverage sampling mode.
 * @param opacity Paint coverage multiplier.
 * @param origin Root coordinates of the raster's first pixel.
 */
void RasterFillRectangle(
    Image&          image,
    RasterBounds    bounds,
    Rect            rectangle,
    const Gradient& gradient,
    BlendOperator   operation,
    Antialias       antialias,
    unsigned        opacity,
    Point           origin) {
    GradientRaster raster(image, gradient, operation, opacity, origin, nullptr);
    RasterizeRectangle(rectangle, bounds, antialias, &raster, GradientRaster::Write);
}

/**
 * @brief Sends clipped integer geometry directly to the solid compositor.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param x Left coordinate.
 * @param y Top coordinate.
 * @param width Width in pixels.
 * @param height Height in pixels.
 * @param color Premultiplied ARGB source.
 * @param operation Compositing operator.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFillRectangle(
    Image&        image,
    RasterBounds  bounds,
    int           x,
    int           y,
    int           width,
    int           height,
    std::uint32_t color,
    BlendOperator operation,
    unsigned      opacity) {
    const auto region =
        ClipRectangle(x, y, width, height, image.Width(), image.Height()).Intersect(bounds);
    if (!region.IsEmpty()) {
        SolidPaint paint{image, color, operation, opacity};
        PaintSolid(&paint, region, 255);
    }
}

/**
 * @brief Renders path coverage using the solid compositor.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Device-space geometry.
 * @param color Premultiplied solid source.
 * @param rule Path fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param tolerance Curve approximation in device units.
 * @param opacity Coverage multiplier from 0 to 255.
 * @param cache Optional cache for this canvas.
 * @param translation Integral offset for geometry in its original coordinates.
 */
void RasterFill(
    Image&         image,
    RasterBounds   bounds,
    const Path&    path,
    std::uint32_t  color,
    FillRule       rule,
    BlendOperator  operation,
    Antialias      antialias,
    double         tolerance,
    unsigned       opacity,
    CoverageCache* cache,
    Point          translation) {
    SolidPaint paint{image, color, operation, opacity};
#if defined(XOS_PICASSO_SIMD)
    if (opacity == 255 &&
        (operation == BlendOperator::SOURCE ||
         (operation == BlendOperator::SOURCE_OVER && color >> 24 == 255)) &&
        bounds.right_ - bounds.left_ >= 256 && bounds.bottom_ - bounds.top_ >= 128 &&
        path.Commands().size() <= 32) {
        const auto hull = PathControlHull(path);
        const int  x = static_cast<int>(translation.x_), y = static_cast<int>(translation.y_);
        const auto visible =
            bounds.Intersect({hull.left_ + x, hull.top_ + y, hull.right_ + x, hull.bottom_ + y});
        if (visible.right_ - visible.left_ >= 192 && visible.bottom_ - visible.top_ >= 96) {
            if (antialias == Antialias::GRAY) {
                RasterizeAntialiasedSolid(paint, path, bounds, rule, tolerance, cache, translation);
                return;
            }
#if defined(XOS_PICASSO_CAN_RASTER_SME)
            if (SupportsRasterSme()) {
                RasterizeBinarySolid(paint, path, bounds, rule, tolerance, cache, translation);
                return;
            }
#endif
        }
    }
#endif
    /*
     * Classify the paint once, before either replaying a mask or scanning edges.
     */
    const auto writer =
        opacity == 255 && (color >> 24) == 255 && operation == BlendOperator::SOURCE_OVER
            ? PaintOpaque
            : PaintSolid;
    RasterizeDraw(path, bounds, rule, antialias, tolerance, &paint, writer, cache, translation);
}

/**
 * @brief Renders path coverage using a device-space gradient.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Device-space geometry.
 * @param gradient Source sampled at pixel centers.
 * @param rule Path fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param tolerance Curve approximation in device units.
 * @param opacity Coverage multiplier from 0 to 255.
 * @param origin Offset from raster-local sample coordinates to root device space.
 * @param cache Optional cache for this canvas.
 * @param translation Integral offset for geometry in its original coordinates.
 * @param gradientMap Inverse mapping to gradient coordinates, or null.
 */
void RasterFill(
    Image&          image,
    RasterBounds    bounds,
    const Path&     path,
    const Gradient& gradient,
    FillRule        rule,
    BlendOperator   operation,
    Antialias       antialias,
    double          tolerance,
    unsigned        opacity,
    Point           origin,
    CoverageCache*  cache,
    Point           translation,
    const Affine*   gradientMap) {
    GradientRaster raster(image, gradient, operation, opacity, origin, gradientMap);
    RasterizeDraw(
        path,
        bounds,
        rule,
        antialias,
        tolerance,
        &raster,
        GradientRaster::Write,
        cache,
        translation);
}

/**
 * @brief Samples texture pixels under the path coverage.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Geometry in device coordinates.
 * @param sampler Affine image sampler.
 * @param rule Path fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param tolerance Curve approximation in device pixels.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFill(
    Image&              image,
    RasterBounds        bounds,
    const Path&         path,
    const ImageSampler& sampler,
    FillRule            rule,
    BlendOperator       operation,
    Antialias           antialias,
    double              tolerance,
    unsigned            opacity) {
    RasterSample(image, bounds, path, sampler, rule, operation, antialias, tolerance, opacity, {});
}

/**
 * @brief Composites clipped rows from a native-size image.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param source Source with distinct storage.
 * @param x Left coordinate.
 * @param y Top coordinate.
 * @param operation Compositing operator.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterBlit(
    Image&        image,
    RasterBounds  bounds,
    const Image&  source,
    int           x,
    int           y,
    BlendOperator operation,
    unsigned      opacity) {
    bounds = ClipRectangle(x, y, source.Width(), source.Height(), image.Width(), image.Height())
                 .Intersect(bounds);
    if (bounds.IsEmpty()) {
        return;
    }
    const auto input        = source.Pixels();
    const auto output       = image.Pixels();
    const auto count        = static_cast<std::size_t>(bounds.right_ - bounds.left_);
    const auto inputStride  = source.StridePixels();
    const auto outputStride = image.StridePixels();
    const auto sourceStart =
        static_cast<std::size_t>(bounds.top_ - y) * inputStride + bounds.left_ - x;
    const auto destinationStart =
        static_cast<std::size_t>(bounds.top_) * outputStride + bounds.left_;
    CompositeImageRows(
        output.subspan(destinationStart),
        outputStride,
        input.subspan(sourceStart),
        inputStride,
        count,
        static_cast<std::size_t>(bounds.bottom_ - bounds.top_),
        opacity,
        operation);
}

}
