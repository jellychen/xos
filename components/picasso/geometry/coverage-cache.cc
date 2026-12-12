/**
 * @file coverage-cache.cc
 * @brief Exact coverage reuse for repeated device-space paths.
 */

#include "coverage-cache.h"

#include "path-geometry.h"

#include <algorithm>
#include <bit>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Maximum retained callback count and path size per cache slot.
 */
constexpr std::size_t kMaxRuns     = 8192;
constexpr std::size_t kMaxCommands = 1024;

/**
 * @brief Limit the long-lived working set to short outlines and small masks.
 */
constexpr std::size_t kHistoryCommands = 32;
constexpr std::size_t kHistoryRuns     = 512;

/**
 * @brief Select a history bucket from the command stream, ignoring padding and unused points.
 * @param commands Borrowed path commands in drawing order.
 * @return Nonzero admission hint. A hit still requires an exact key comparison.
 */
[[nodiscard]] std::uint64_t HashCommands(std::span<const PathCommand> commands) noexcept {
    /*
     * Rotate high coordinate bits into the low half so whole-pixel and
     * subpixel changes influence the result even on axis-aligned paths.
     */
    constexpr std::uint64_t kMix = 0x9e3779b97f4a7c15ULL;
    std::uint64_t           hash = commands.size();
    for (const auto& command : commands) {
        hash ^= static_cast<std::uint64_t>(command.verb_);
        for (std::size_t i = 0; i < command.PointCount(); ++i) {
            const auto& point = command.points_[i];
            hash              = std::rotl(hash ^ std::bit_cast<std::uint64_t>(point.x_), 23) * kMix;
            hash              = std::rotl(hash ^ std::bit_cast<std::uint64_t>(point.y_), 29) * kMix;
        }
    }
    return ((hash ^ (hash >> 32)) * kMix) | 1;
}

}

/**
 * @brief Admit small repeated paths without creating a tile on the first draw.
 * @param path Original geometry in device coordinates.
 * @param rule Resolved fill rule.
 * @param antialias Sampling mode.
 * @param tolerance Allowed curve deviation in pixels.
 * @return Whether to attempt tile reuse. The tile cache checks its own complete key.
 */
bool CoverageCache::Repeated(const Path& path, FillRule rule, Antialias antialias, double tolerance)
    const noexcept {
    const auto& entry = entries_[recent_];
    if (!entry.valid_ || !entry.recorded_ || entry.overflow_ || entry.runs_.size() < 32 ||
        entry.rule_ != rule || entry.antialias_ != antialias || entry.tolerance_ != tolerance ||
        !std::ranges::equal(entry.commands_, path.Commands())) {
        return false;
    }
    const auto bounds = PathControlHull(path);
    return std::int64_t(bounds.right_ - bounds.left_) * (bounds.bottom_ - bounds.top_) <= 8192;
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
 * @param batch Optional consumer of the entire mask during replay.
 * @throws std::bad_alloc If recording or scanning needs more storage.
 */
void CoverageCache::Rasterize(
    const Path&    path,
    RasterBounds   clip,
    FillRule       rule,
    Antialias      antialias,
    double         tolerance,
    void*          data,
    CoverageWriter writer,
    CoverageBatch  batch) {
    const auto commands = path.Commands();

    /**
     * @brief Scans the original geometry through the current coverage writer.
     */
    const auto uncached = [&] {
        ScanPath(path, clip, rule, antialias, tolerance, data, writer, &workspace_);
    };
    if (commands.size() > kMaxCommands ||
        static_cast<std::int64_t>(clip.right_) - clip.left_ > 65535 ||
        static_cast<std::int64_t>(clip.bottom_) - clip.top_ > 65535) {
        uncached();
        return;
    }

    /**
     * @brief Check all raster inputs independently of object lifetime and fingerprint.
     * @param entry Candidate owned by this canvas.
     * @return True when replay produces identical disjoint regions.
     */
    const auto matches = [&](const CoverageCacheEntry& entry) {
        return entry.valid_ && entry.rule_ == rule && entry.antialias_ == antialias &&
               entry.tolerance_ == tolerance && entry.clip_ == clip &&
               std::ranges::equal(entry.commands_, commands);
    };

    /**
     * @brief Apply the current paint to previously recorded coverage.
     * @param entry Complete mask with a validated geometry and clip key.
     */
    const auto replay = [&](const CoverageCacheEntry& entry) {
        if (batch) {
            const auto regions = std::span(entry.runs_);
            batch(data, clip, regions.first(entry.edge_count_), regions.subspan(entry.edge_count_));
            return;
        }
        for (const auto& run : entry.runs_) {
            writer(
                data,
                {clip.left_ + run.left_,
                 clip.top_ + run.top_,
                 clip.left_ + run.right_,
                 clip.top_ + run.bottom_},
                run.coverage_);
        }
    };

    /*
     * Repeated and alternating draws stay on the two-slot path without hashing.
     * A missing destination means neither recent key matched.
     */
    CoverageCacheEntry* destination = nullptr;
    for (const std::size_t index : {recent_, recent_ ^ 1u}) {
        auto& entry = entries_[index];
        if (!matches(entry)) {
            continue;
        }
        recent_ = index;
        if (!entry.recorded_) {
            destination = &entry;
            break;
        }
        if (entry.overflow_) {
            uncached();
        } else {
            replay(entry);
        }
        return;
    }

    /*
     * Only a second sighting can request a longer-lived mask. A collision
     * may trigger extra work, but can never substitute another path's pixels.
     */
    CoverageCacheEntry* promoted = nullptr;
    if (!destination && commands.size() <= kHistoryCommands && entries_[recent_ ^ 1u].valid_) {
        /*
         * The first two distinct paths fit in the recent slots. Delay even
         * the fingerprint table until a draw would displace one of them.
         */
        if (!history_) {
            history_ = std::make_unique<History>();
        }
        const auto hash   = HashCommands(commands);
        const auto tag    = static_cast<std::uint32_t>(hash);
        auto&      bucket = (*history_)[(hash >> 32) % history_->size()];
        const auto found  = std::ranges::find(bucket.tags_, tag);
        if (found == bucket.tags_.end()) {
            const auto index    = bucket.next_;
            bucket.next_        = (index + 1) % bucket.tags_.size();
            bucket.tags_[index] = tag;
            if (bucket.masks_) {
                (*bucket.masks_)[index].valid_ = false;
            }
        } else {
            if (!bucket.masks_) {
                bucket.masks_ = std::make_unique<Bucket::Masks>();
            }
            promoted = &(*bucket.masks_)[found - bucket.tags_.begin()];
            if (matches(*promoted) && promoted->recorded_ &&
                (batch || promoted->edge_count_ == 0)) {
                if (promoted->overflow_) {
                    uncached();
                    return;
                }
                replay(*promoted);
                return;
            }
        }
    }

    if (!destination) {
        if (promoted) {
            destination = promoted;
        } else {
            recent_ ^= 1u;
            destination = &entries_[recent_];
        }
        destination->valid_ = false;
        destination->commands_.assign(commands.begin(), commands.end());
        destination->clip_      = clip;
        destination->rule_      = rule;
        destination->antialias_ = antialias;
        destination->tolerance_ = tolerance;
        destination->recorded_  = false;
        destination->valid_     = true;
        if (!promoted) {
            uncached();
            return;
        }
    }
    /*
     * Record directly into the selected slot. Keep the larger budget for
     * consecutive draws and avoid copying masks after committing pixels.
     */
    const auto limit = promoted ? kHistoryRuns : kMaxRuns;
    auto&      slot  = *destination;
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
    slot.runs_.reserve(static_cast<std::size_t>(std::min<std::int64_t>(limit, estimate)));

    /**
     * @brief Records a covered region while forwarding the current draw.
     * @param region Disjoint pixel bounds.
     * @param coverage Analytic or binary coverage byte.
     */
    auto record = [&](RasterBounds region, unsigned coverage) {
        if (slot.runs_.size() < limit && !slot.overflow_) {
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
    ScanPath(
        path,
        clip,
        rule,
        antialias,
        tolerance,
        &record,
        [](void* state, RasterBounds region, unsigned coverage) {
            (*static_cast<decltype(record)*>(state))(region, coverage);
        },
        &workspace_);
    /*
     * Group isolated edge samples only for consumers allowing reordered
     * output. Ordered writers rebuild once on a switch back to scan order.
     */
    slot.edge_count_ = 0;
    if (batch && promoted && !slot.overflow_ && antialias == Antialias::GRAY) {
        /**
         * @brief Identify rows that can be composited with a single pixel operation.
         * @param run Disjoint clip-relative rectangle.
         * @return Whether the rectangle contains exactly one pixel.
         */
        const auto single = [](const CoverageRun& run) {
            return run.right_ == run.left_ + 1 && run.bottom_ == run.top_ + 1;
        };
        const auto remaining = std::ranges::partition(slot.runs_, single);
        slot.edge_count_     = static_cast<std::size_t>(remaining.begin() - slot.runs_.begin());
    }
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
    RasterizePath(
        path,
        hull,
        rule,
        antialias,
        tolerance,
        &place,
        [](void* state, RasterBounds local, unsigned coverage) {
            (*static_cast<decltype(place)*>(state))(local, coverage);
        },
        this);
    return true;
}

}
