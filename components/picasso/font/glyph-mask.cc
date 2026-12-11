/**
 * @file glyph-mask.cc
 * @brief Baseline-relative glyph rasterization and bounded four-way bitmap reuse.
 */

#include "glyph-cache.h"
#include "../core/failure.h"
#include "../geometry/affine.h"
#include "../geometry/coverage.h"
#include "../geometry/path-geometry.h"
#include "../geometry/rasterize.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Looks up the exact raster phase before decoding or scan-converting an outline.
 * @param glyph Font glyph index.
 * @param size Positive em size in user units.
 * @param phase Exact fractional baseline coordinates in [0, 1).
 * @param antialias Binary or area coverage.
 * @param tolerance Maximum curve deviation in pixels.
 * @return Immutable A8 mask, or null for oversized glyphs handled through vector geometry.
 */
std::shared_ptr<const GlyphMask> GlyphCache::Mask(
    std::uint16_t glyph,
    double        size,
    Point         phase,
    Antialias     antialias,
    double        tolerance) {
    return ResolveMask(glyph, size, phase, antialias, tolerance, false);
}

/**
 * @brief Resolves exact coverage, including the rectangle convention of the receiving path.
 * @param glyph Font glyph index.
 * @param size Positive em size.
 * @param phase Fractional baseline coordinates.
 * @param antialias Coverage mode.
 * @param tolerance Outline flattening tolerance.
 * @param compound Whether the glyph is included in a larger winding path.
 * @return Retainable A8 mask or null when it exceeds the raster limit.
 */
std::shared_ptr<const GlyphMask> GlyphCache::ResolveMask(
    std::uint16_t glyph,
    double        size,
    Point         phase,
    Antialias     antialias,
    double        tolerance,
    bool          compound) {
    if (!(phase.x_ >= 0 && phase.x_ < 1 && phase.y_ >= 0 && phase.y_ < 1 &&
          std::isfinite(tolerance) && tolerance >= 1.0 / 65536)) {
        Detail::Fail<std::invalid_argument>("Picasso invalid glyph bitmap phase or tolerance");
    }
    auto bucket = std::span(mask_slots_);
    if (!bucket.empty()) {
        /*
         * Mix size and subpixel mantissas before mapping into a four-way set.
         */
        const auto  bits = std::hash<double>{};
        std::size_t hash = glyph;
        for (const auto value : {size, phase.x_, phase.y_, tolerance}) {
            hash ^= bits(value) + std::size_t(0x9e3779b9) + (hash << 6) + (hash >> 2);
            hash ^= hash >> (sizeof(hash) * 4);
        }
        hash ^= static_cast<std::size_t>(antialias);
        constexpr std::size_t ways  = 4;
        const auto            first = (hash % (1 + (bucket.size() - 1) / ways)) * ways;
        bucket                      = bucket.subspan(first, std::min(ways, bucket.size() - first));
        for (auto& [mask, stamp] : bucket) {
            if (mask) {
                const auto& key = mask->Info();
                if (key.glyph_ == glyph && key.size_ == size && key.phase_.x_ == phase.x_ &&
                    key.phase_.y_ == phase.y_ && key.antialias_ == antialias &&
                    key.tolerance_ == tolerance &&
                    (!mask->rectangular_ || mask->compound_ == compound)) {
                    ++mask_stats_.mask_hits_;
                    stamp = ++mask_clock_;
                    return mask;
                }
            }
        }
    }
    ++mask_stats_.mask_misses_;
    const auto  path = Outline(glyph, size);
    Path        shifted;
    const Path* shape = path.get();
    if (phase.x_ != 0 || phase.y_ != 0) {
        shifted = TransformPath(*path, {.tx_ = phase.x_, .ty_ = phase.y_});
        shape   = &shifted;
    }
    auto bounds = Detail::PathControlHull(*shape);
    if (bounds.IsEmpty()) {
        bounds = {};
    }
    const auto width  = static_cast<std::size_t>(bounds.right_ - bounds.left_);
    const auto height = static_cast<std::size_t>(bounds.bottom_ - bounds.top_);
    if (height && width > mask_limit_ / height) {
        return {};
    }
    auto mask   = std::make_shared<GlyphMask>();
    mask->info_ = {
        glyph, size, phase, antialias, tolerance, font_.HorizontalAdvance(glyph, size), bounds};
    const auto bytes = width * height;
    mask->pixels_.resize(bytes);
    if (bytes) {
        const auto write = [](void* data, PixelRect span, unsigned coverage) {
            auto&      output = *static_cast<GlyphMask*>(data);
            const auto origin = output.info_.bounds_;
            for (int y = span.top_; y < span.bottom_; ++y) {
                const auto offset = static_cast<std::size_t>(y - origin.top_) * output.RowBytes() +
                                    static_cast<std::size_t>(span.left_ - origin.left_);
                std::fill_n(
                    output.pixels_.begin() + offset,
                    span.right_ - span.left_,
                    static_cast<std::uint8_t>(coverage));
            }
        };
        const auto box     = Detail::FindPathRectangle(*shape);
        mask->rectangular_ = box.has_value();
        mask->compound_    = compound;
        if (compound && box && antialias == Antialias::GRAY) {
            for (int y = bounds.top_; y < bounds.bottom_; ++y) {
                Detail::EmitTrapezoidRow(*box, y, bounds.left_, bounds.right_, mask.get(), write);
            }
        } else {
            Detail::RasterizePath(
                *shape, bounds, FillRule::WINDING, antialias, tolerance, mask.get(), write);
        }
    }
    if (bucket.empty() || bytes > mask_budget_) {
        return mask;
    }

    /*
     * Each set evicts its oldest bitmap. Enforce the independent total pixel budget as well.
     */
    auto victim =
        std::ranges::min_element(bucket, {}, [](const auto& slot) { return slot.second; });
    const auto evict = [&](auto& slot) {
        if (slot.first) {
            mask_stats_.mask_bytes_ -= slot.first->pixels_.size();
            --mask_stats_.mask_entries_;
            ++mask_stats_.mask_evictions_;
            slot = {};
        }
    };
    evict(*victim);
    while (mask_stats_.mask_bytes_ > mask_budget_ - bytes) {
        auto oldest = std::ranges::min_element(mask_slots_, {}, [](const auto& slot) {
            return slot.first ? slot.second : std::numeric_limits<std::uint64_t>::max();
        });
        evict(*oldest);
    }
    *victim = {mask, ++mask_clock_};
    mask_stats_.mask_bytes_ += bytes;
    ++mask_stats_.mask_entries_;
    return mask;
}

}
