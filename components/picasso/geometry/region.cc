/**
 * @file region.cc
 * @brief Canonical band storage, exact integer set operations and raster boundary conversion.
 */

#include "region.h"
#include "path-geometry.h"
#include "rasterize.h"
#include "../core/failure.h"

#include <algorithm>
#include <array>
#include <vector>
#include <cstdint>
#include <limits>
#include <stdexcept>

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

}

namespace Detail {

/**
 * @brief Builds canonical bands in local storage and hands complex output to immutable Region
 * owners.
 */
class RegionBuilder {
public:

    /**
     * @brief Delays heap allocation until enough runs survive coalescing.
     * @param expected Reservation hint for the first spill.
     */
    explicit RegionBuilder(std::size_t expected = 0) noexcept : expected_(expected) {
    }

    /**
     * @brief Adds a potentially adjacent span from the binary scan converter.
     * @param rect Nonempty rectangle in band order.
     */
    void Append(PixelRect rect) {
        if (current_ != size_ && rect.top_ != runs_[size_ - 1].top_) {
            Flush();
        }
        if (current_ != size_ && rect.left_ <= runs_[size_ - 1].right_) {
            runs_[size_ - 1].right_ = std::max(runs_[size_ - 1].right_, rect.right_);
        } else {
            AppendRun(rect);
        }
    }

    /**
     * @brief Appends a horizontally separated interval in canonical column order.
     * @param rect Final extent of the interval in the current band.
     */
    void AppendRun(PixelRect rect) {
        if (size_ == capacity_) {
            if (capacity_ > std::numeric_limits<std::size_t>::max() / sizeof(PixelRect) / 2) {
                Fail<std::length_error>("Picasso region rectangle capacity exceeded");
            }
            /*
             * Use the operand estimate for the first heap block. Once the
             * result exceeds that estimate, grow geometrically.
             */
            const auto next    = !storage_ && expected_ > capacity_
                                     ? std::max(expected_, capacity_ + capacity_ / 2)
                                     : capacity_ * 2;
            auto       storage = std::make_shared_for_overwrite<PixelRect[]>(next);
            std::copy_n(runs_, size_, storage.get());
            storage_  = std::move(storage);
            runs_     = storage_.get();
            capacity_ = next;
        }
        runs_[size_++] = rect;
    }

    /**
     * @brief Coalesces consecutive bands with equal horizontal intervals.
     */
    void Flush() noexcept {
        if (current_ == size_) {
            return;
        }
        const auto count = size_ - current_;
        if (current_ - previous_ == count && runs_[previous_].bottom_ == runs_[current_].top_ &&
            std::equal(
                runs_ + previous_,
                runs_ + current_,
                runs_ + current_,
                [](PixelRect a, PixelRect b) {
                    return a.left_ == b.left_ && a.right_ == b.right_;
                })) {
            const auto bottom = runs_[current_].bottom_;
            for (auto i = previous_; i < current_; ++i) {
                runs_[i].bottom_ = bottom;
            }
            size_ = current_;
        } else {
            previous_ = current_;
            current_  = size_;
        }
    }

    /**
     * @brief Transfers the completed run list and its ownership to the result.
     * @param bounds Known exact bounding box, or empty to derive it from the output.
     * @return Canonical empty, rectangular or shared region.
     */
    Region Finish(PixelRect bounds = {}) {
        Flush();
        if (size_ == 0) {
            return {};
        }
        Region region(runs_[0]);
        if (size_ == 1) {
            return region;
        }
        if (bounds.IsEmpty()) {
            bounds         = runs_[0];
            bounds.bottom_ = runs_[size_ - 1].bottom_;
            for (std::size_t i = 1; i < size_; ++i) {
                bounds.left_  = std::min(bounds.left_, runs_[i].left_);
                bounds.right_ = std::max(bounds.right_, runs_[i].right_);
            }
        }
        if (!storage_) {
            storage_ = std::make_shared_for_overwrite<PixelRect[]>(size_);
            std::copy_n(runs_, size_, storage_.get());
        }
        region.bands_           = std::move(storage_);
        region.band_rectangles_ = size_;
        region.bounds_          = bounds;
        return region;
    }

private:

    /**
     * @brief Scratch for compact results before ownership is required.
     */
    std::array<PixelRect, 16> local_;

    /**
     * @brief Owning array after a spill, transferable without copying pixels.
     */
    std::shared_ptr<PixelRect[]> storage_;

    /**
     * @brief Start of the active buffer.
     */
    PixelRect* runs_ = local_.data();

    /**
     * @brief Number of rectangles currently held.
     */
    std::size_t size_ = 0;

    /**
     * @brief Writable rectangle capacity.
     */
    std::size_t capacity_ = local_.size();

    /**
     * @brief Bounded hint for larger intersections and unions.
     */
    std::size_t expected_;

    /**
     * @brief First rectangle of the band currently being assembled.
     */
    std::size_t current_ = 0;

    /**
     * @brief First rectangle of the preceding completed band.
     */
    std::size_t previous_ = 0;
};

}

namespace {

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
 * @tparam Operation Membership predicate fixed for the complete sweep.
 * @param writer Canonical band destination.
 */
template <PathOperation Operation>
void CombineBand(
    std::span<const PixelRect> a,
    std::span<const PixelRect> b,
    int                        top,
    int                        bottom,
    Detail::RegionBuilder&     writer) {
    if constexpr (Operation == PathOperation::INTERSECTION) {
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
    if constexpr (Operation == PathOperation::UNION) {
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
    if constexpr (Operation == PathOperation::DIFFERENCE) {
        for (const auto span : a) {
            int left = span.left_;
            while (!b.empty() && b.front().left_ < span.right_) {
                if (left < b.front().left_) {
                    writer.AppendRun({left, top, b.front().left_, bottom});
                }
                left = std::max(left, b.front().right_);
                if (left >= span.right_) {
                    break;
                }
                b = b.subspan(1);
            }
            if (left < span.right_) {
                writer.AppendRun({left, top, span.right_, bottom});
            }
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
        const bool filled = inA != inB;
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

/**
 * @brief Intersects only pairs of bands with overlapping row intervals.
 * @param a Remaining canonical rectangles of the first set.
 * @param b Remaining canonical rectangles of the second set.
 * @param writer Destination for vertically coalesced intersections.
 */
void IntersectBands(
    std::span<const PixelRect> a,
    std::span<const PixelRect> b,
    Detail::RegionBuilder&     writer) {
    auto first = FirstBand(a), second = FirstBand(b);
    while (!first.empty() && !second.empty()) {
        const int top    = std::max(first.front().top_, second.front().top_);
        const int bottom = std::min(first.front().bottom_, second.front().bottom_);
        if (top < bottom) {
            CombineBand<PathOperation::INTERSECTION>(first, second, top, bottom, writer);
            writer.Flush();
        }
        if (first.front().bottom_ == bottom) {
            a     = a.subspan(first.size());
            first = FirstBand(a);
        }
        if (second.front().bottom_ == bottom) {
            b      = b.subspan(second.size());
            second = FirstBand(b);
        }
    }
}

/**
 * @brief Walks vertical changes in order, applying a fixed horizontal set operation.
 * @tparam Operation Union, exclusive-or or ordered difference.
 * @param left Canonical first operand.
 * @param right Canonical second operand.
 * @param writer Destination for completed bands.
 */
template <PathOperation Operation>
void MergeBands(
    std::span<const PixelRect> left,
    std::span<const PixelRect> right,
    Detail::RegionBuilder&     writer) {
    BandCursor a{left}, b{right};
    int        y = std::min(a.Next(), b.Next());
    while (y < std::numeric_limits<int>::max()) {
        a.Seek(y);
        b.Seek(y);
        const int next = std::min(a.Next(), b.Next());
        CombineBand<Operation>(a.active_, b.active_, y, next, writer);
        writer.Flush();
        y = next;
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
 * @brief Scan-converts the path to a binary integer pixel set inside a finite clip.
 * @param path Pixel-space geometry. Open contours are implicitly closed.
 * @param clip Allowed pixels, including any disconnected parts and holes.
 * @param rule Winding convention used to select the interior.
 * @param tolerance Maximum curve approximation error in pixels.
 * @return Filled pixels after intersection with the clip.
 */
Region Region::FromPath(const Path& path, const Region& clip, FillRule rule, double tolerance) {
    rule = path.ResolveFillRule(rule);
    Detail::RegionBuilder writer;
    Detail::RasterizePath(
        path,
        clip.Bounds(),
        rule,
        Antialias::NONE,
        tolerance,
        &writer,
        [](void* target, PixelRect rect, unsigned) {
            static_cast<Detail::RegionBuilder*>(target)->Append(rect);
        });
    auto result = writer.Finish();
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
        return {bands_.get(), band_rectangles_};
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
    const auto common = bounds_.Intersect(other.bounds_);
    if (operation == PathOperation::INTERSECTION) {
        if (common.IsEmpty() || (IsRect() && other.IsRect())) {
            return Region(common);
        }
        if (IsRect() && common == other.bounds_) {
            return other;
        }
        if (other.IsRect() && common == bounds_) {
            return *this;
        }
    } else if (operation == PathOperation::UNION) {
        if (IsRect() && common == other.bounds_) {
            return *this;
        }
        if (other.IsRect() && common == bounds_) {
            return other;
        }
    } else if (
        operation == PathOperation::DIFFERENCE || operation == PathOperation::REVERSE_DIFFERENCE) {
        const auto& keep   = operation == PathOperation::DIFFERENCE ? *this : other;
        const auto& remove = operation == PathOperation::DIFFERENCE ? other : *this;
        if (common.IsEmpty()) {
            return keep;
        }
        if (remove.IsRect() && common == keep.bounds_) {
            return {};
        }
    }
    const auto            a = Rectangles(), b = other.Rectangles();
    Detail::RegionBuilder writer(std::min<std::size_t>(4096, a.size() + b.size()) * 2);
    switch (operation) {
    case PathOperation::UNION:
        MergeBands<PathOperation::UNION>(a, b, writer);
        return writer.Finish(
            {std::min(bounds_.left_, other.bounds_.left_),
             std::min(bounds_.top_, other.bounds_.top_),
             std::max(bounds_.right_, other.bounds_.right_),
             std::max(bounds_.bottom_, other.bounds_.bottom_)});
    case PathOperation::INTERSECTION: IntersectBands(a, b, writer); break;
    case PathOperation::DIFFERENCE:   MergeBands<PathOperation::DIFFERENCE>(a, b, writer); break;
    case PathOperation::REVERSE_DIFFERENCE:
        MergeBands<PathOperation::DIFFERENCE>(b, a, writer);
        break;
    case PathOperation::XOR: MergeBands<PathOperation::XOR>(a, b, writer); break;
    }
    return writer.Finish();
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
    if ((dx == 0 && dy == 0) || IsEmpty()) {
        return *this;
    }
    const auto shift = [](int value, int delta) {
        return static_cast<int>(std::clamp<std::int64_t>(
            std::int64_t(value) + delta,
            std::numeric_limits<int>::min(),
            std::numeric_limits<int>::max()));
    };
    const PixelRect movedBounds{
        shift(bounds_.left_, dx),
        shift(bounds_.top_, dy),
        shift(bounds_.right_, dx),
        shift(bounds_.bottom_, dy)};
    if (movedBounds.IsEmpty() || IsRect()) {
        return Region(movedBounds);
    }
    /*
     * Translation preserves band order and separation when every edge is representable.
     * The bounding rectangle suffices to prove that all inner additions are safe.
     */
    if (std::int64_t(bounds_.left_) + dx == movedBounds.left_ &&
        std::int64_t(bounds_.top_) + dy == movedBounds.top_ &&
        std::int64_t(bounds_.right_) + dx == movedBounds.right_ &&
        std::int64_t(bounds_.bottom_) + dy == movedBounds.bottom_) {
        Region moved(movedBounds);
        auto   runs = std::make_shared_for_overwrite<PixelRect[]>(band_rectangles_);
        std::transform(
            bands_.get(), bands_.get() + band_rectangles_, runs.get(), [=](PixelRect rect) {
                return PixelRect{
                    rect.left_ + dx, rect.top_ + dy, rect.right_ + dx, rect.bottom_ + dy};
            });
        moved.bands_           = std::move(runs);
        moved.band_rectangles_ = band_rectangles_;
        return moved;
    }
    Detail::RegionBuilder writer;
    for (const auto r : Rectangles()) {
        PixelRect moved{
            shift(r.left_, dx), shift(r.top_, dy), shift(r.right_, dx), shift(r.bottom_, dy)};
        if (!moved.IsEmpty()) {
            writer.Append(moved);
        }
    }
    return writer.Finish();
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
