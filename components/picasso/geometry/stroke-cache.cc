/**
 * @file stroke-cache.cc
 * @brief Reuses transformed symbols' original stroke geometry.
 */

#include "stroke-cache.h"

#include "path-geometry.h"
#include "stroke.h"

#include <algorithm>
#include <utility>

namespace XOS::Picasso::Detail {

/**
 * @brief Compares geometry settings first and retains bounded outlines on a miss.
 * @param input Original centerline.
 * @param style Stroke geometry and dash lengths.
 * @param tolerance Maximum curve approximation error.
 * @param fill Whether to include the path interior.
 * @param rule Interior rule when the fill is included.
 * @param mergeMiters Whether analytic fill may cancel the interior joins between strips.
 * @param scratch Storage for an uncached result.
 * @return Winding geometry to rasterize.
 */
const Path& StrokeCache::Resolve(
    const Path&        input,
    const StrokeStyle& style,
    double             tolerance,
    bool               fill,
    FillRule           rule,
    bool               mergeMiters,
    Path&              scratch) {
    if (valid_ && merge_miters_ == mergeMiters && fill_ == fill && (!fill || rule_ == rule) &&
        tolerance_ == tolerance && style_.width_ == style.width_ &&
        style_.miter_limit_ == style.miter_limit_ && style_.cap_ == style.cap_ &&
        style_.join_ == style.join_ && style_.dash_offset_ == style.dash_offset_ &&
        std::ranges::equal(dashes_, style.dashes_) &&
        std::ranges::equal(commands_, input.Commands())) {
        return *outline_;
    }

    scratch = BuildStrokeOutline(input, style, tolerance, mergeMiters);
    if (fill) {
        scratch = ResolveDrawPath(
            input, scratch, PathOperation::UNION, rule, FillRule::WINDING, tolerance);
    }

    /*
     * Leave the previous entry intact when an unusually large path is drawn.
     */
    constexpr std::size_t kMaxKeyCommands     = 128;
    constexpr std::size_t kMaxDashLengths     = 64;
    constexpr std::size_t kMaxOutlineCommands = 1024;
    if (input.Commands().size() > kMaxKeyCommands || style.dashes_.size() > kMaxDashLengths ||
        scratch.Commands().size() > kMaxOutlineCommands) {
        return scratch;
    }

    valid_ = false;
    commands_.assign(input.Commands().begin(), input.Commands().end());
    dashes_.assign(style.dashes_.begin(), style.dashes_.end());
    merge_miters_  = mergeMiters;
    style_         = style;
    style_.dashes_ = {};
    tolerance_     = tolerance;
    fill_          = fill;
    rule_          = rule;
    outline_       = std::make_shared<const Path>(std::move(scratch));
    valid_         = true;
    return *outline_;
}

/**
 * @brief Pins the current immutable outline for reuse by the tile cache.
 * @param candidate Path returned by geometry resolution.
 * @return Ownership of the matching outline, if available.
 */
std::shared_ptr<const Path> StrokeCache::Retain(const Path& candidate) const noexcept {
    return outline_.get() == &candidate ? outline_ : nullptr;
}

}
