/**
 * @file text-tile.cc
 * @brief Composes reusable subpixel glyph masks with exact winding fallback for overlapping ink.
 */

#include "text-tile.h"
#include "composite.h"
#include "rasterizer.h"
#include "../geometry/affine.h"
#include "../geometry/rasterize.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief One mask's conservative device bounds and component in the overlap graph.
 */
struct PlacedGlyph {
    /**
     * @brief Immutable A8 pixels and their baseline-relative metrics.
     */
    std::shared_ptr<const GlyphMask> mask_;

    /**
     * @brief Exact baseline including its fractional phase, in tile coordinates.
     */
    Point origin_;

    /**
     * @brief Conservative glyph bounds after integer placement.
     */
    PixelRect bounds_;

    /**
     * @brief Index joining glyphs whose conservative device bounds share pixels.
     */
    std::size_t group_;
};

/**
 * @brief Extends a nonempty rectangle around another nonempty rectangle.
 * @param a Accumulated bounds.
 * @param b Additional bounds.
 * @return Smallest rectangle containing both inputs.
 */
PixelRect Enclose(PixelRect a, PixelRect b) noexcept {
    return {
        std::min(a.left_, b.left_),
        std::min(a.top_, b.top_),
        std::max(a.right_, b.right_),
        std::max(a.bottom_, b.bottom_)};
}

}

/**
 * @brief Builds a bounded color tile without painting the destination on a fallback.
 * @param text UTF-8 bytes borrowed until the run is complete.
 * @param cache Font advances, outlines and positioned masks.
 * @param previous Prior tile with the same paint, subpixel phase and layout settings, or null.
 * @return True for a complete tile, including an empty label.
 */
bool TextTile::Build(std::string_view text, GlyphCache& cache, const TextTile* previous) {
    std::vector<PlacedGlyph> glyphs;
    const auto               reserve = std::min<std::size_t>(text.size(), 128);
    glyphs.reserve(reserve);
    glyphs_.reserve(reserve);
    std::size_t shared = 0;
    const auto  fetch  = [&](std::uint16_t index, Point origin) {
        return cache.ResolveMask(
            index,
            options_.size_,
            {origin.x_ - std::floor(origin.x_), origin.y_ - std::floor(origin.y_)},
            antialias_,
            tolerance_,
            true);
    };
    bool fits  = true;
    auto place = [&](std::uint16_t index, Point origin) {
        if (!fits) {
            return;
        }
        origin.x_ += phase_.x_;
        origin.y_ += phase_.y_;
        if (!(std::abs(origin.x_) <= 1048576 && std::abs(origin.y_) <= 1048576)) {
            fits = false;
            return;
        }
        if (previous && shared == glyphs_.size() && shared < previous->glyphs_.size()) {
            const auto& old = previous->glyphs_[shared];
            if (old.index_ == index && old.origin_.x_ == origin.x_ && old.origin_.y_ == origin.y_) {
                bounds_ = shared ? Enclose(bounds_, old.bounds_) : old.bounds_;
                glyphs_.push_back(old);
                ++shared;
                return;
            }
        }
        const int x    = static_cast<int>(std::floor(origin.x_));
        const int y    = static_cast<int>(std::floor(origin.y_));
        auto      mask = fetch(index, origin);
        if (!mask) {
            fits = false;
            return;
        }
        auto r = mask->Info().bounds_;
        if (r.IsEmpty()) {
            return;
        }
        r                 = {r.left_ + x, r.top_ + y, r.right_ + x, r.bottom_ + y};
        bounds_           = glyphs_.empty() ? r : Enclose(bounds_, r);
        const auto width  = static_cast<std::size_t>(bounds_.right_ - bounds_.left_);
        const auto height = static_cast<std::size_t>(bounds_.bottom_ - bounds_.top_);
        fits              = width <= cache.mask_limit_ / height;
        glyphs_.push_back({index, origin, r});
        glyphs.push_back({std::move(mask), origin, r, 0});
    };
    TextLayout::VisitGlyphs(
        text, cache, options_, &place, [](void* data, std::uint16_t index, Point origin) {
            (*static_cast<decltype(place)*>(data))(index, origin);
        });
    if (!fits || glyphs_.empty()) {
        return fits;
    }
    /*
     * A single rectangular glyph uses standalone box coverage. The combined
     * path entry point can distinguish it from a run with multiple contours.
     */
    if (glyphs_.size() == 1) {
        return false;
    }

    image_ =
        std::make_unique<Image>(bounds_.right_ - bounds_.left_, bounds_.bottom_ - bounds_.top_);
    if (shared) {
        /*
         * Copy complete unchanged glyphs to the left of both the old and new suffix.
         * Move the boundary past any crossing ink, including transitive overlaps. This
         * also handles overhangs, a shortened label and line breaks moving after an edit.
         */
        int cut = bounds_.right_;
        for (const auto& run :
             {std::span<const TextTileGlyph>(previous->glyphs_),
              std::span<const TextTileGlyph>(glyphs_)}) {
            for (const auto& g : run.subspan(shared)) {
                cut = std::min(cut, g.bounds_.left_);
            }
        }
        const auto prefix = std::span(glyphs_).first(shared);
        int        before;
        do {
            before = cut;
            for (auto it = prefix.rbegin(); it != prefix.rend(); ++it) {
                if (it->bounds_.left_ < cut && it->bounds_.right_ > cut) {
                    cut = it->bounds_.left_;
                }
            }
        } while (cut < before);
        auto copied   = bounds_.Intersect(previous->bounds_);
        copied.right_ = std::min(copied.right_, cut);
        if (!copied.IsEmpty()) {
            for (int y = copied.top_; y < copied.bottom_; ++y) {
                const auto src = previous->image_->Row(y - previous->bounds_.top_);
                auto       dst = image_->Row(y - bounds_.top_);
                std::copy_n(
                    src.data() + (copied.left_ - previous->bounds_.left_),
                    copied.right_ - copied.left_,
                    dst.data() + (copied.left_ - bounds_.left_));
            }
        }
        for (const auto& g : prefix) {
            if (g.bounds_.right_ > cut) {
                glyphs.push_back({fetch(g.index_, g.origin_), g.origin_, g.bounds_, 0});
            }
        }
    }
    if (glyphs.empty()) {
        return true;
    }

    /*
     * Masks can be blitted independently when their conservative pixel boxes are disjoint.
     * Join transitive overlaps before rasterization so counters, bearings and close line
     * spacing preserve the coverage of the original combined winding path.
     */
    std::ranges::sort(glyphs, {}, [](const PlacedGlyph& g) { return g.bounds_.left_; });
    const auto root = [&](std::size_t i) {
        while (glyphs[i].group_ != i) {
            i = glyphs[i].group_;
        }
        return i;
    };
    bool intersects = false;
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        glyphs[i].group_ = i;
    }
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        for (auto j = i + 1;
             j < glyphs.size() && glyphs[j].bounds_.left_ < glyphs[i].bounds_.right_;
             ++j) {
            if (!glyphs[i].bounds_.Intersect(glyphs[j].bounds_).IsEmpty()) {
                glyphs[root(j)].group_ = root(i);
                intersects             = true;
            }
        }
    }
    if (intersects) {
        for (std::size_t i = 0; i < glyphs.size(); ++i) {
            glyphs[i].group_ = root(i);
        }
        std::ranges::sort(glyphs, {}, &PlacedGlyph::group_);
    }

    std::array<std::uint32_t, 256> palette{};
    for (unsigned coverage = 0; coverage < palette.size(); ++coverage) {
        palette[coverage] = ScalePixel(color_, (coverage * opacity_ + 127) / 255);
    }
    auto paint = [&](PixelRect r, unsigned coverage) {
        for (int y = r.top_; y < r.bottom_; ++y) {
            std::fill_n(
                image_->Row(y - bounds_.top_).data() + (r.left_ - bounds_.left_),
                r.right_ - r.left_,
                palette[coverage]);
        }
    };
    for (std::size_t start = 0; start < glyphs.size();) {
        auto end = start + 1;
        while (end < glyphs.size() && glyphs[end].group_ == glyphs[start].group_) {
            ++end;
        }
        const auto& g = glyphs[start];
        if (end == start + 1) {
            for (int y = 0; y < g.mask_->Height(); ++y) {
                auto* dst = image_->Row(g.bounds_.top_ - bounds_.top_ + y).data() +
                            (g.bounds_.left_ - bounds_.left_);
                for (const auto alpha : g.mask_->Row(y)) {
                    *dst++ = palette[alpha];
                }
            }
        } else {
            Path      outline;
            PixelRect bounds = g.bounds_;
            for (auto i = start; i < end; ++i) {
                const auto& item = glyphs[i];
                bounds           = Enclose(bounds, item.bounds_);
                outline.Append(TransformPath(
                    *cache.Outline(item.mask_->Info().glyph_, options_.size_),
                    {.tx_ = item.origin_.x_, .ty_ = item.origin_.y_}));
            }
            RasterizePath(
                outline,
                bounds,
                FillRule::WINDING,
                antialias_,
                tolerance_,
                &paint,
                [](void* data, PixelRect r, unsigned coverage) {
                    (*static_cast<decltype(paint)*>(data))(r, coverage);
                });
        }
        start = end;
    }
    return true;
}

/**
 * @brief Reuses the complete label or builds it from per-glyph masks, then applies the active clip.
 * @param target Current writable raster.
 * @param clip Rectangular raster-local clip.
 * @param text UTF-8 label contents.
 * @param cache Font and bounded caches.
 * @param options All text layout settings.
 * @param baseline Raster-local first baseline.
 * @param antialias Glyph coverage mode.
 * @param tolerance Curve approximation tolerance.
 * @param color Premultiplied paint color.
 * @param opacity Uniform opacity.
 * @return Whether this entry point completely handled the draw.
 */
bool TextTile::Draw(
    Image&             target,
    PixelRect          clip,
    std::string_view   text,
    GlyphCache&        cache,
    const TextOptions& options,
    Point              baseline,
    Antialias          antialias,
    double             tolerance,
    std::uint32_t      color,
    unsigned           opacity) {
    if (text.size() <= 1 || text.size() > cache.max_layout_bytes_ || cache.mask_slots_.empty() ||
        !(std::abs(baseline.x_) <= 1048576 && std::abs(baseline.y_) <= 1048576)) {
        return false;
    }
    const int   x = static_cast<int>(std::floor(baseline.x_));
    const int   y = static_cast<int>(std::floor(baseline.y_));
    const Point phase{baseline.x_ - x, baseline.y_ - y};
    auto&       saved      = cache.text_tile_;
    const bool  compatible = saved && saved->options_ == options && saved->phase_.x_ == phase.x_ &&
                            saved->phase_.y_ == phase.y_ && saved->color_ == color &&
                            saved->opacity_ == opacity && saved->antialias_ == antialias &&
                            saved->tolerance_ == tolerance;
    if (!compatible || saved->text_ != text) {
        auto tile        = std::make_shared<TextTile>();
        tile->options_   = options;
        tile->phase_     = phase;
        tile->antialias_ = antialias;
        tile->tolerance_ = tolerance;
        tile->color_     = color;
        tile->opacity_   = opacity;
        if (!tile->Build(text, cache, compatible ? saved.get() : nullptr)) {
            return false;
        }
        tile->text_.assign(text);
        saved = std::move(tile);
    }
    if (saved->image_) {
        const auto r = saved->bounds_;
        if (r.left_ + x < -1048576 || r.right_ + x > 1048576 || r.top_ + y < -1048576 ||
            r.bottom_ + y > 1048576) {
            return false;
        }
        RasterBlit(
            target, clip, *saved->image_, r.left_ + x, r.top_ + y, BlendOperator::SOURCE_OVER);
    }
    return true;
}

}
