/**
 * @file region.cc
 * @brief Canonical band storage, exact integer set operations and raster boundary conversion.
 */

#include "region.h"
#include "path-geometry.h"
#include "rasterize.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace XOS::Picasso {
namespace {

/**
 * @brief Borrows the first nonempty horizontal band of a sorted rectangle sequence.
 * @param rects Remaining rectangles.
 * @return First band with equal top coordinates.
 */
std::span<const PixelRect> FirstBand(std::span<const PixelRect> rects) noexcept {
    if (rects.empty()) {
        return {};
    }
    std::size_t count = 1;
    while (count < rects.size() && rects[count].top_ == rects.front().top_) {
        if (count == 4) {
            const auto end = std::upper_bound(
                rects.begin() + count, rects.end(), rects.front().top_, [](int y, PixelRect r) {
                    return y < r.top_;
                });
            return rects.first(static_cast<std::size_t>(end - rects.begin()));
        }
        ++count;
    }
    return rects.first(count);
}

/**
 * @brief Advances through a region without materializing rows of equal scanlines.
 */
struct BandCursor {
    /**
     * @brief Bands whose upper edge has not yet been reached.
     */
    std::span<const PixelRect> remaining_;

    /**
     * @brief Intervals covering the current sweep ordinate.
     */
    std::span<const PixelRect> active_{};

    /**
     * @brief Selects the active intervals at a band boundary.
     * @param y Sweep ordinate.
     */
    void Seek(int y) noexcept {
        if (!active_.empty() && active_.front().bottom_ == y) {
            active_ = {};
        }
        if (!remaining_.empty() && remaining_.front().top_ == y) {
            active_    = FirstBand(remaining_);
            remaining_ = remaining_.subspan(active_.size());
        }
    }

    /**
     * @brief Finds the next membership change in this operand.
     * @return Next ordinate or the largest integer at the end.
     */
    int Next() const noexcept {
        if (!active_.empty()) {
            return active_.front().bottom_;
        }
        return remaining_.empty() ? std::numeric_limits<int>::max() : remaining_.front().top_;
    }
};

/**
 * @brief Coalesces adjacent horizontal runs and vertically identical scan bands.
 */
class BandWriter {
public:

    /**
     * @brief Reserves expected output once before starting a binary region sweep.
     * @param expected Estimated number of output rectangles.
     */
    explicit BandWriter(std::size_t expected = 0) {
        result_.reserve(expected);
    }

    /**
     * @brief Accepts a nonempty span in increasing band and column order.
     * @param rect Filled interval.
     */
    void Append(PixelRect rect) {
        if (current_ < result_.size() && rect.top_ != result_.back().top_) {
            Flush();
        }
        if (current_ < result_.size() && rect.left_ <= result_.back().right_) {
            result_.back().right_ = std::max(result_.back().right_, rect.right_);
        } else {
            result_.push_back(rect);
        }
    }

    /**
     * @brief Appends a run already separated from every other run in this band.
     * @param rect Pixel interval in canonical order.
     */
    void AppendRun(PixelRect rect) {
        result_.push_back(rect);
    }

    /**
     * @brief Completes the final band and transfers the canonical rectangles.
     * @return Normalized region storage.
     */
    std::vector<PixelRect> Finish() {
        Flush();
        return std::move(result_);
    }

    /**
     * @brief Extends the preceding band when its complete run list matches.
     */
    void Flush() {
        if (current_ == result_.size()) {
            return;
        }
        auto all  = std::span(result_);
        auto last = all.subspan(previous_, current_ - previous_);
        auto row  = all.subspan(current_);
        if (last.size() == row.size() && last.front().bottom_ == row.front().top_ &&
            std::ranges::equal(last, row, [](PixelRect a, PixelRect b) {
                return a.left_ == b.left_ && a.right_ == b.right_;
            })) {
            for (auto& rect : last) {
                rect.bottom_ = row.front().bottom_;
            }
            result_.resize(current_);
        } else {
            previous_ = current_;
            current_  = result_.size();
        }
    }

private:

    /**
     * @brief Complete and pending bands in a single allocation.
     */
    std::vector<PixelRect> result_;

    /**
     * @brief First run of the band being assembled.
     */
    std::size_t current_ = 0;

    /**
     * @brief Offset of the last complete band.
     */
    std::size_t previous_ = 0;
};

/**
 * @brief Reads the next entering or leaving edge of a horizontal interval sequence.
 * @param runs Intervals in the active band.
 * @param inside True when crossing the right edge next.
 * @return Edge coordinate or the maximal integer for exhausted intervals.
 */
int Edge(std::span<const PixelRect> runs, bool inside) noexcept {
    return runs.empty() ? std::numeric_limits<int>::max()
           : inside     ? runs.front().right_
                        : runs.front().left_;
}

/**
 * @brief Combines ordered x endpoints without coordinate arithmetic or per-pixel storage.
 * @param a Active first band.
 * @param b Active second band.
 * @param top Inclusive first row.
 * @param bottom Exclusive last row.
 * @param op Membership predicate.
 * @param writer Canonical band destination.
 */
void CombineBand(
    std::span<const PixelRect> a,
    std::span<const PixelRect> b,
    int                        top,
    int                        bottom,
    PathOperation              op,
    BandWriter&                writer) {
    if (op == PathOperation::INTERSECTION) {
        while (!a.empty() && !b.empty()) {
            const auto first  = a.front();
            const auto second = b.front();
            const int  left   = std::max(first.left_, second.left_);
            const int  right  = std::min(first.right_, second.right_);
            if (left < right) {
                writer.AppendRun({left, top, right, bottom});
            }
            if (first.right_ <= second.right_) {
                a = a.subspan(1);
            }
            if (second.right_ <= first.right_) {
                b = b.subspan(1);
            }
        }
        return;
    }
    if (op == PathOperation::UNION) {
        while (!a.empty() && !b.empty()) {
            auto&      next = a.front().left_ <= b.front().left_ ? a : b;
            const auto run  = next.front();
            next            = next.subspan(1);
            int right       = run.right_;
            while (true) {
                if (!a.empty() && a.front().left_ <= right) {
                    right = std::max(right, a.front().right_);
                    a     = a.subspan(1);
                } else if (!b.empty() && b.front().left_ <= right) {
                    right = std::max(right, b.front().right_);
                    b     = b.subspan(1);
                } else {
                    break;
                }
            }
            writer.AppendRun({run.left_, top, right, bottom});
        }
        for (const auto run : a.empty() ? b : a) {
            writer.AppendRun({run.left_, top, run.right_, bottom});
        }
        return;
    }
    bool inA = false, inB = false, writing = false;
    int  left = 0;
    while (!a.empty() || !b.empty()) {
        const int xa = Edge(a, inA), xb = Edge(b, inB);
        const int x = std::min(xa, xb);
        if (!a.empty() && xa == x) {
            if (inA) {
                a = a.subspan(1);
            }
            inA = !inA;
        }
        if (!b.empty() && xb == x) {
            if (inB) {
                b = b.subspan(1);
            }
            inB = !inB;
        }
        const bool filled = Detail::IncludesPathRegion(inA, inB, op);
        if (filled != writing) {
            if (filled) {
                left = x;
            } else {
                writer.AppendRun({left, top, x, bottom});
            }
            writing = filled;
        }
    }
}

}

/**
 * @brief Constructs a single rectangle without allocating storage.
 * @param rectangle Signed pixel edges. Empty or inverted rectangles produce an empty region.
 */
Region::Region(PixelRect rectangle) noexcept
    : bounds_(rectangle.IsEmpty() ? PixelRect{} : rectangle) {
}

/**
 * @brief Unites an unordered list of possibly overlapping pixel rectangles.
 * @param rectangles Input edges, borrowed during construction.
 */
Region::Region(std::span<const PixelRect> rectangles) {
    if (rectangles.size() == 1) {
        *this = Region(rectangles.front());
    } else if (!rectangles.empty()) {
        const auto half = rectangles.size() / 2;
        *this           = Region(rectangles.first(half))
                    .Combine(Region(rectangles.subspan(half)), PathOperation::UNION);
    }
}

/**
 * @brief Adopts a canonical list and derives its bounds without scanning pixel rows.
 * @param rectangles Sorted nonoverlapping band rectangles.
 * @param bounds Exact bounds already known by the caller, or empty to compute them.
 * @return Empty, inline or shared complex region.
 */
Region Region::FromBands(std::vector<PixelRect> rectangles, PixelRect bounds) {
    if (rectangles.empty()) {
        return {};
    }
    Region region(rectangles.front());
    if (rectangles.size() > 1) {
        if (bounds.left_ < bounds.right_) {
            region.bounds_ = bounds;
        } else {
            region.bounds_.bottom_ = rectangles.back().bottom_;
            for (const auto r : rectangles) {
                region.bounds_.left_  = std::min(region.bounds_.left_, r.left_);
                region.bounds_.right_ = std::max(region.bounds_.right_, r.right_);
            }
        }
        region.bands_ = std::make_shared<const std::vector<PixelRect>>(std::move(rectangles));
    }
    return region;
}

/**
 * @brief Scan-converts the path to a binary integer pixel set inside a finite clip.
 * @param path Pixel-space geometry. Open contours are implicitly closed.
 * @param clip Allowed pixels, including any disconnected parts and holes.
 * @param rule Winding convention used to select the interior.
 * @param tolerance Maximum curve approximation error in pixels.
 * @return Filled pixels after intersection with the clip.
 */
Region Region::FromPath(const Path& path, const Region& clip, FillRule rule, double tolerance) {
    BandWriter writer;
    Detail::RasterizePath(
        path,
        clip.Bounds(),
        rule,
        Antialias::NONE,
        tolerance,
        &writer,
        [](void* target, PixelRect rect, unsigned) {
            static_cast<BandWriter*>(target)->Append(rect);
        });
    auto result = FromBands(writer.Finish());
    return clip.IsRect() ? result : result.Combine(clip, PathOperation::INTERSECTION);
}

/**
 * @brief Traces the outer and inner contours of the covered pixels.
 * @return A winding path suitable for filling or stroking, without internal rectangle seams.
 * @throws std::invalid_argument If an edge exceeds the supported Path coordinate range.
 */
Path Region::ToPath() const {
    if (IsRect()) {
        Path outline;
        outline.AddRectangle(
            {double(bounds_.left_), double(bounds_.top_)},
            double(bounds_.right_) - bounds_.left_,
            double(bounds_.bottom_) - bounds_.top_);
        return outline;
    }
    std::vector<Detail::Trapezoid> spans;
    spans.reserve(Rectangles().size());
    for (auto r : Rectangles()) {
        spans.push_back(
            {double(r.top_),
             double(r.bottom_),
             double(r.left_),
             double(r.right_),
             double(r.left_),
             double(r.right_)});
    }
    return Detail::BoundaryPath(spans);
}

/**
 * @brief Tests whether the set has zero area.
 * @return True for an empty region.
 */
bool Region::IsEmpty() const noexcept {
    return bounds_.IsEmpty();
}

/**
 * @brief Tests whether the pixel set is one rectangle.
 * @return True for a single nonempty rectangle.
 */
bool Region::IsRect() const noexcept {
    return !bands_ && !IsEmpty();
}

/**
 * @brief Gets the smallest rectangle containing every pixel.
 * @return Bounding edges, or four zeroes for an empty region.
 */
PixelRect Region::Bounds() const noexcept {
    return bounds_;
}

/**
 * @brief Borrows disjoint rectangles ordered by band and then by column.
 * @return View valid until reassignment, mutation or destruction of this region.
 */
std::span<const PixelRect> Region::Rectangles() const noexcept {
    if (bands_) {
        return *bands_;
    }
    return {&bounds_, static_cast<std::size_t>(!IsEmpty())};
}

/**
 * @brief Finds the horizontal runs containing a scan row without allocating.
 * @param y Integer row coordinate.
 * @return Borrowed rectangles in increasing column order; their top/bottom bound the band.
 */
std::span<const PixelRect> Region::Row(int y) const noexcept {
    const auto all   = Rectangles();
    const auto first = std::upper_bound(
        all.begin(), all.end(), y, [](int row, PixelRect r) { return row < r.bottom_; });
    if (first == all.end() || first->top_ > y) {
        return {};
    }
    return FirstBand(all.subspan(static_cast<std::size_t>(first - all.begin())));
}

/**
 * @brief Tests one integer pixel using half-open edge semantics.
 * @param x Pixel column.
 * @param y Pixel row.
 * @return Whether the pixel belongs to this region.
 */
bool Region::Contains(int x, int y) const noexcept {
    const auto row = Row(y);
    const auto it  = std::upper_bound(
        row.begin(), row.end(), x, [](int column, PixelRect r) { return column < r.right_; });
    return it != row.end() && it->left_ <= x;
}

/**
 * @brief Classifies the coverage of a rectangle, including holes.
 * @param rectangle Query in region coordinates.
 * @return Outside for an empty query, otherwise outside, partial or inside.
 */
RegionOverlap Region::Classify(PixelRect rectangle) const noexcept {
    const auto clipped = bounds_.Intersect(rectangle);
    if (clipped.IsEmpty()) {
        return RegionOverlap::OUTSIDE;
    }
    if (IsRect()) {
        return clipped == rectangle ? RegionOverlap::INSIDE : RegionOverlap::PARTIAL;
    }
    auto       remaining = Rectangles();
    const auto first     = std::upper_bound(
        remaining.begin(), remaining.end(), rectangle.top_, [](int y, PixelRect r) {
            return y < r.bottom_;
        });
    remaining = remaining.subspan(static_cast<std::size_t>(first - remaining.begin()));
    bool hit = false, missed = false;
    int  y = rectangle.top_;
    while (!remaining.empty() && remaining.front().top_ < rectangle.bottom_) {
        const auto band = FirstBand(remaining);
        auto       edge =
            std::upper_bound(band.begin(), band.end(), rectangle.left_, [](int x, PixelRect r) {
                return x < r.right_;
            });
        const bool touches = edge != band.end() && edge->left_ < rectangle.right_;
        hit |= touches;
        missed |= band.front().top_ > y || !touches || edge->left_ > rectangle.left_ ||
                  edge->right_ < rectangle.right_;
        if (hit && missed) {
            return RegionOverlap::PARTIAL;
        }
        y         = band.front().bottom_;
        remaining = remaining.subspan(band.size());
    }
    if (!hit) {
        return RegionOverlap::OUTSIDE;
    }
    return missed || y < rectangle.bottom_ ? RegionOverlap::PARTIAL : RegionOverlap::INSIDE;
}

/**
 * @brief Tests for any shared pixel.
 * @param other Region in the same coordinates.
 * @return Whether the intersection has positive area.
 */
bool Region::Intersects(const Region& other) const noexcept {
    if (bounds_.Intersect(other.bounds_).IsEmpty()) {
        return false;
    }
    return std::ranges::any_of(
        other.Rectangles(), [&](PixelRect r) { return Classify(r) != RegionOverlap::OUTSIDE; });
}

/**
 * @brief Tests full coverage of another nonempty region.
 * @param other Region to test.
 * @return Whether every pixel of the nonempty argument is covered.
 */
bool Region::Contains(const Region& other) const noexcept {
    return !other.IsEmpty() && std::ranges::all_of(other.Rectangles(), [&](PixelRect r) {
        return Classify(r) == RegionOverlap::INSIDE;
    });
}

/**
 * @brief Applies one of the five set operations to two integer pixel sets.
 * @param other Second operand.
 * @param operation Union, intersection, difference, reverse difference or exclusive-or.
 * @return Canonical region containing the selected pixels.
 */
Region Region::Combine(const Region& other, PathOperation operation) const {
    if (bounds_ == other.bounds_ && bands_ == other.bands_) {
        return Detail::IncludesPathRegion(true, true, operation) ? *this : Region{};
    }
    if (IsEmpty() || other.IsEmpty()) {
        if (Detail::IncludesPathRegion(!IsEmpty(), !other.IsEmpty(), operation)) {
            return IsEmpty() ? other : *this;
        }
        return {};
    }
    if (operation == PathOperation::INTERSECTION) {
        const auto common = bounds_.Intersect(other.bounds_);
        if (common.IsEmpty() || (IsRect() && other.IsRect())) {
            return Region(common);
        }
        if (IsRect() && common == other.bounds_) {
            return other;
        }
        if (other.IsRect() && common == bounds_) {
            return *this;
        }
    }
    BandCursor a{Rectangles()}, b{other.Rectangles()};
    BandWriter writer(std::min<std::size_t>(4096, a.remaining_.size() + b.remaining_.size()) * 2);
    int        y = std::min(a.Next(), b.Next());
    while (y < std::numeric_limits<int>::max()) {
        a.Seek(y);
        b.Seek(y);
        const int next = std::min(a.Next(), b.Next());
        CombineBand(a.active_, b.active_, y, next, operation, writer);
        writer.Flush();
        y = next;
    }
    if (operation == PathOperation::UNION) {
        return FromBands(
            writer.Finish(),
            {std::min(bounds_.left_, other.bounds_.left_),
             std::min(bounds_.top_, other.bounds_.top_),
             std::max(bounds_.right_, other.bounds_.right_),
             std::max(bounds_.bottom_, other.bounds_.bottom_)});
    }
    return FromBands(writer.Finish());
}

/**
 * @brief Accumulates a damaged rectangle into this region.
 * @param rectangle Additional device pixels. Overlaps are stored only once.
 */
void Region::Add(PixelRect rectangle) {
    *this = Combine(Region(rectangle), PathOperation::UNION);
}

/**
 * @brief Translates pixels, clipping overflow to the representable integer edges.
 * @param dx Horizontal displacement.
 * @param dy Vertical displacement.
 * @return Shifted pixel set.
 */
Region Region::Translated(int dx, int dy) const {
    if (dx == 0 && dy == 0) {
        return *this;
    }
    const auto shift = [](int value, int delta) {
        return static_cast<int>(std::clamp<std::int64_t>(
            std::int64_t(value) + delta,
            std::numeric_limits<int>::min(),
            std::numeric_limits<int>::max()));
    };
    BandWriter writer;
    for (const auto r : Rectangles()) {
        PixelRect moved{
            shift(r.left_, dx), shift(r.top_, dy), shift(r.right_, dx), shift(r.bottom_, dy)};
        if (!moved.IsEmpty()) {
            writer.Append(moved);
        }
    }
    return FromBands(writer.Finish());
}

/**
 * @brief Compares pixel membership independent of the original rectangle decomposition.
 * @param other Region to compare.
 * @return Whether the regions contain exactly the same pixels.
 */
bool Region::operator==(const Region& other) const noexcept {
    return bounds_ == other.bounds_ &&
           (bands_ == other.bands_ || std::ranges::equal(Rectangles(), other.Rectangles()));
}

/**
 * @brief Uses the same binary scan converter as an aliased canvas fill.
 * @param clip Finite device-pixel clip.
 * @param rule Winding convention.
 * @param tolerance Maximum curve approximation error in pixels.
 * @return Filled and clipped pixels.
 */
Region Path::ToRegion(const Region& clip, FillRule rule, double tolerance) const {
    return Region::FromPath(*this, clip, rule, tolerance);
}

}
