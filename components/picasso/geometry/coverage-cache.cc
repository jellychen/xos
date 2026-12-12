/**
 * @file coverage-cache.cc
 * @brief Exact coverage reuse for repeated device-space paths.
 */

#include "coverage-cache.h"

#include "path-geometry.h"

#include <algorithm>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Maximum retained callback count and path size per cache slot.
 */
constexpr std::size_t kMaxRuns     = 8192;
constexpr std::size_t kMaxCommands = 1024;

}

/**
 * @brief Replays or records coverage without retaining any destination pixels.
 * @param path Device-space input geometry.
 * @param clip Visible bounds.
 * @param rule Input fill rule.
 * @param antialias Coverage mode.
 * @param tolerance Curve approximation tolerance.
 * @param data Writer state for the current draw.
 * @param writer Function consuming covered rectangles.
 */
void CoverageCache::Rasterize(
    const Path&    path,
    RasterBounds   clip,
    FillRule       rule,
    Antialias      antialias,
    double         tolerance,
    void*          data,
    CoverageWriter writer) {
    const auto commands = path.Commands();
    /**
     * @brief Scans the original geometry through the current coverage writer.
     */
    const auto uncached = [&] {
        RasterizePath(path, clip, rule, antialias, tolerance, data, writer, nullptr, &workspace_);
    };
    if (commands.size() > kMaxCommands ||
        static_cast<std::int64_t>(clip.right_) - clip.left_ > 65535 ||
        static_cast<std::int64_t>(clip.bottom_) - clip.top_ > 65535) {
        uncached();
        return;
    }

    /*
     * A bounded two-entry cache avoids hashing path geometry and exploits
     * repeated and alternating draws. Compare actual geometry for safe reuse.
     */
    std::size_t destination = recent_ ^ 1u;
    bool        matched     = false;
    for (const std::size_t index : {recent_, recent_ ^ 1u}) {
        const auto& entry = entries_[index];
        if (!entry.valid_ || entry.rule_ != rule || entry.antialias_ != antialias ||
            entry.tolerance_ != tolerance || entry.clip_.left_ != clip.left_ ||
            entry.clip_.top_ != clip.top_ || entry.clip_.right_ != clip.right_ ||
            entry.clip_.bottom_ != clip.bottom_ || !std::ranges::equal(entry.commands_, commands)) {
            continue;
        }
        recent_ = index;
        if (!entry.recorded_) {
            destination = index;
            matched     = true;
            break;
        }
        if (entry.overflow_) {
            uncached();
        } else {
            for (const auto& run : entry.runs_) {
                writer(
                    data,
                    {clip.left_ + run.left_,
                     clip.top_ + run.top_,
                     clip.left_ + run.right_,
                     clip.top_ + run.bottom_},
                    run.coverage_);
            }
        }
        return;
    }

    auto& slot = entries_[destination];
    if (!matched) {
        /*
         * A first draw registers only its key. Streaming unrelated paths never allocate
         * or write a run list. Record coverage only once reuse has been demonstrated.
         */
        slot.valid_ = false;
        slot.commands_.assign(commands.begin(), commands.end());
        slot.clip_      = clip;
        slot.rule_      = rule;
        slot.antialias_ = antialias;
        slot.tolerance_ = tolerance;
        slot.recorded_  = false;
        slot.valid_     = true;
        recent_         = destination;
        uncached();
        return;
    }
    slot.runs_.clear();
    slot.overflow_          = false;
    const std::int64_t area = std::int64_t(clip.right_ - clip.left_) * (clip.bottom_ - clip.top_);
    /*
     * A binary contour usually contributes one interval per visible row.
     * Allow more complex masks to grow only when their runs are actually emitted.
     */
    const auto estimate =
        antialias == Antialias::NONE
            ? std::min<std::int64_t>(area, 2LL * (clip.bottom_ - clip.top_) + commands.size())
            : area;
    slot.runs_.reserve(static_cast<std::size_t>(std::min<std::int64_t>(kMaxRuns, estimate)));

    /**
     * @brief Records a covered region while forwarding the current draw.
     * @param region Disjoint pixel bounds.
     * @param coverage Analytic or binary coverage byte.
     */
    auto record = [&](RasterBounds region, unsigned coverage) {
        if (slot.runs_.size() < kMaxRuns && !slot.overflow_) {
            slot.runs_.push_back(
                {static_cast<std::uint16_t>(region.left_ - clip.left_),
                 static_cast<std::uint16_t>(region.top_ - clip.top_),
                 static_cast<std::uint16_t>(region.right_ - clip.left_),
                 static_cast<std::uint16_t>(region.bottom_ - clip.top_),
                 static_cast<std::uint8_t>(coverage)});
        } else {
            slot.overflow_ = true;
        }
        writer(data, region, coverage);
    };
    RasterizePath(
        path,
        clip,
        rule,
        antialias,
        tolerance,
        &record,
        [](void* state, RasterBounds region, unsigned coverage) {
            (*static_cast<decltype(record)*>(state))(region, coverage);
        },
        nullptr,
        &workspace_);
    slot.recorded_ = true;
}

/**
 * @brief Rasterizes integer-translated paths in their original coordinates.
 * @param path Untranslated geometry.
 * @param device Visible target rectangle.
 * @param xOffset Integer translation on the horizontal axis.
 * @param yOffset Integer translation on the vertical axis.
 * @param rule Fill convention.
 * @param antialias Coverage mode.
 * @param tolerance Permitted curve approximation error.
 * @param data Coverage writer state.
 * @param writer Consumer of disjoint device rectangles.
 * @return True if handled.
 */
bool CoverageCache::RasterizeTranslated(
    const Path&    path,
    RasterBounds   device,
    int            xOffset,
    int            yOffset,
    FillRule       rule,
    Antialias      antialias,
    double         tolerance,
    void*          data,
    CoverageWriter writer) {
    /*
     * Bound the cost of examining command snapshots before translated coverage reuse.
     */
    constexpr std::size_t kMaxBinaryCommands = 512;
    if (path.Commands().size() >
        (antialias == Antialias::NONE ? kMaxBinaryCommands : kMaxCommands)) {
        return false;
    }

    auto hull = PathControlHull(path);
    if (hull.IsEmpty()) {
        return true;
    }

    /*
     * Large local masks could cost more to build than the visible draw.
     * Preserve the standard geometry domain when applying the translation.
     */
    constexpr int kPathLimit = 1048576;
    RasterBounds  movedHull{
        hull.left_ + xOffset, hull.top_ + yOffset, hull.right_ + xOffset, hull.bottom_ + yOffset};
    if (movedHull.left_ < -kPathLimit || movedHull.right_ > kPathLimit ||
        movedHull.top_ < -kPathLimit || movedHull.bottom_ > kPathLimit) {
        return false;
    }
    if (antialias == Antialias::NONE) {
        /*
         * The device boundary participates in binary gap merging. Include
         * a cut through the control hull in the local key, so an unclipped
         * mask cannot be reused at a clipped placement.
         */
        movedHull = movedHull.Intersect(device);
        hull      = {
            movedHull.left_ - xOffset,
            movedHull.top_ - yOffset,
            movedHull.right_ - xOffset,
            movedHull.bottom_ - yOffset};
    }
    const auto visibleHull = movedHull.Intersect(device);
    const auto width       = hull.right_ - hull.left_;
    const auto height      = hull.bottom_ - hull.top_;
    const bool contained   = visibleHull == movedHull;
    if (width > 65535 || height > 65535 ||
        (!contained && antialias != Antialias::NONE &&
         static_cast<std::int64_t>(width) * height > 256 * 256)) {
        return false;
    }

    if (visibleHull.IsEmpty()) {
        return true;
    }

    /**
     * @brief Translates the coverage and trims each run to the actual pixel clip.
     * @param local Covered rectangle in coordinates before translation.
     * @param coverage Quantized coverage of the original geometry.
     */
    auto place = [&](RasterBounds local, unsigned coverage) {
        const RasterBounds moved{
            local.left_ + xOffset,
            local.top_ + yOffset,
            local.right_ + xOffset,
            local.bottom_ + yOffset};
        if (contained) {
            writer(data, moved, coverage);
            return;
        }
        const auto visible = moved.Intersect(device);
        if (!visible.IsEmpty()) {
            writer(data, visible, coverage);
        }
    };
    Rasterize(
        path,
        hull,
        rule,
        antialias,
        tolerance,
        &place,
        [](void* state, RasterBounds local, unsigned coverage) {
            (*static_cast<decltype(place)*>(state))(local, coverage);
        });
    return true;
}

}
