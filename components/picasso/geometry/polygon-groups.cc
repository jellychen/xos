/**
 * @file polygon-groups.cc
 * @brief Partitions short dash contours before analytic winding and area evaluation.
 */

#include "polygon-groups.h"

#include "path-geometry.h"

#include <algorithm>
#include <cmath>
#include <bit>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Geometry borrowed from the source path and links within its pixel-overlap group.
 */
struct Polygon {
    /**
     * @brief Move and line commands in boundary order, excluding the close verb.
     */
    std::span<const PathCommand> vertices_;

    /**
     * @brief Clipped pixel bounds, expanded to the group bounds at the root.
     */
    RasterBounds bounds_;

    /**
     * @brief Union-find parent, initially this polygon's own index.
     */
    std::size_t parent_;

    /**
     * @brief First member of the group at this root, or the end index.
     */
    std::size_t head_;

    /**
     * @brief Next spatial-bin entry, then the next group member in contour order.
     */
    std::size_t next_;
};

/**
 * @brief Collects visible small closed polygons without flattening an already linear path.
 * @param commands Validated device-space verbs.
 * @param clip Visible pixels.
 * @param polygons Receives nondegenerate contour candidates.
 * @return True when the path has enough compact contours to amortize partitioning.
 */
bool CollectPolygons(
    std::span<const PathCommand> commands,
    RasterBounds                 clip,
    std::vector<Polygon>&        polygons) {
    constexpr std::size_t kMaxVertices = 24;
    while (!commands.empty()) {
        if (commands.front().verb_ != PathVerb::MOVE) {
            return false;
        }
        const Point first = commands.front().points_[0];
        double      left = first.x_, right = first.x_, top = first.y_, bottom = first.y_;
        std::size_t size = 1;
        for (; size < commands.size() && commands[size].verb_ == PathVerb::LINE; ++size) {
            if (size == kMaxVertices) {
                return false;
            }
            const auto p = commands[size].points_[0];
            left         = std::min(left, p.x_);
            right        = std::max(right, p.x_);
            top          = std::min(top, p.y_);
            bottom       = std::max(bottom, p.y_);
        }
        if (size == commands.size() || commands[size].verb_ != PathVerb::CLOSE) {
            return false;
        }
        if (size >= 3 && left < right && top < bottom) {
            const RasterBounds hull{
                static_cast<int>(std::floor(left)),
                static_cast<int>(std::floor(top)),
                static_cast<int>(std::ceil(right)),
                static_cast<int>(std::ceil(bottom))};
            const auto bounds = hull.Intersect(clip);
            if (!bounds.IsEmpty()) {
                /*
                 * Cap geometry extent as well as tile size to keep interpolation
                 * error small even when the visible clip is only a sliver.
                 */
                constexpr int kCoordinateLimit = 16384;
                if (hull.right_ - hull.left_ > kPolygonTileSize ||
                    hull.bottom_ - hull.top_ > kPolygonTileSize || hull.left_ < -kCoordinateLimit ||
                    hull.top_ < -kCoordinateLimit || hull.right_ > kCoordinateLimit ||
                    hull.bottom_ > kCoordinateLimit) {
                    return false;
                }
                polygons.push_back({commands.first(size), bounds, polygons.size(), 0, 0});
            }
        }
        commands = commands.subspan(size + 1);
    }
    return polygons.size() >= 12;
}

/**
 * @brief Finds a group root and shortens the parent chain.
 * @param polygons Disjoint-set forest.
 * @param index Member whose root is required.
 * @return Index of the representative polygon.
 */
std::size_t FindRoot(std::span<Polygon> polygons, std::size_t index) noexcept {
    while (polygons[index].parent_ != index) {
        polygons[index].parent_ = polygons[polygons[index].parent_].parent_;
        index                   = polygons[index].parent_;
    }
    return index;
}

/**
 * @brief Proves that even one pixel cannot intersect both projected contours.
 * @param first Polygon whose first edge supplies the projection direction.
 * @param second Other candidate sharing pixels of the integer bounding box.
 * @return True only when a full pixel's projection fits inside the gap.
 */
bool HasPixelGap(const Polygon& first, const Polygon& second) noexcept {
    const Point  origin = first.vertices_.front().points_[0];
    const Point  edge   = first.vertices_[1].points_[0];
    const double dx = edge.x_ - origin.x_, dy = edge.y_ - origin.y_;

    /**
     * @brief Projects a vertex relative to the start of the candidate separating axis.
     * @param vertex Command containing the boundary point.
     * @return Position along the unnormalized axis.
     */
    const auto project = [&](const PathCommand& vertex) {
        const auto p = vertex.points_[0];
        return dx * (p.x_ - origin.x_) + dy * (p.y_ - origin.y_);
    };
    double low = 0.0, high = 0.0;
    for (const auto& vertex : first.vertices_.subspan(1)) {
        const double distance = project(vertex);
        low                   = std::min(low, distance);
        high                  = std::max(high, distance);
    }
    double otherLow = project(second.vertices_.front()), otherHigh = otherLow;
    for (const auto& vertex : second.vertices_.subspan(1)) {
        const double distance = project(vertex);
        otherLow              = std::min(otherLow, distance);
        otherHigh             = std::max(otherHigh, distance);
    }

    /*
     * A unit square projects to |dx| + |dy|. Leave a margin for roundoff.
     */
    const double gap = (std::abs(dx) + std::abs(dy)) * (1.0 + 1e-8) + 1e-9;
    return low - otherHigh > gap || otherLow - high > gap;
}

/**
 * @brief Groups contours whose covered pixels may overlap.
 * @param polygons Candidates in original winding order.
 * @return False for dense inputs exceeding the linear work budget.
 */
bool GroupPolygons(std::span<Polygon> polygons) {
    /*
     * Store each top-left corner in one cell at least as large as the largest
     * contour. Intersecting boxes must then occupy the same or adjacent cells.
     */
    auto hull      = polygons.front().bounds_;
    int  maxExtent = 8;
    for (const auto& p : polygons) {
        const auto& b = p.bounds_;
        hull.left_    = std::min(hull.left_, b.left_);
        hull.right_   = std::max(hull.right_, b.right_);
        hull.top_     = std::min(hull.top_, b.top_);
        hull.bottom_  = std::max(hull.bottom_, b.bottom_);
        maxExtent     = std::max({maxExtent, b.right_ - b.left_, b.bottom_ - b.top_});
    }
    int           shift     = std::bit_width(static_cast<unsigned>(maxExtent - 1));
    int           columns   = ((hull.right_ - hull.left_ - 1) >> shift) + 1;
    int           rows      = ((hull.bottom_ - hull.top_ - 1) >> shift) + 1;
    constexpr int kMaxCells = 8192;
    while (columns * rows > kMaxCells) {
        columns = (columns + 1) / 2;
        rows    = (rows + 1) / 2;
        ++shift;
    }

    /*
     * The command limit bounds all polygon indices to fewer than 8192.
     */
    const auto                 sentinel = static_cast<std::uint16_t>(polygons.size());
    std::vector<std::uint16_t> heads(columns * rows, sentinel);
    const auto                 comparisonBudget = 48 * polygons.size();
    std::size_t                comparisons      = 0;
    for (std::size_t i = 0; i < polygons.size(); ++i) {
        auto&       a   = polygons[i];
        const auto& box = a.bounds_;
        const int   cx = (box.left_ - hull.left_) >> shift, cy = (box.top_ - hull.top_) >> shift;
        const int   lastX = std::min(cx + 1, columns - 1), lastY = std::min(cy + 1, rows - 1);
        for (int y = std::max(cy - 1, 0); y <= lastY; ++y) {
            for (int x = std::max(cx - 1, 0); x <= lastX; ++x) {
                for (std::size_t j = heads[y * columns + x]; j != sentinel; j = polygons[j].next_) {
                    if (++comparisons > comparisonBudget) {
                        return false;
                    }
                    const auto& b     = polygons[j];
                    const auto& other = b.bounds_;
                    if (box.left_ >= other.right_ || box.right_ <= other.left_ ||
                        box.top_ >= other.bottom_ || box.bottom_ <= other.top_ ||
                        HasPixelGap(a, b) || HasPixelGap(b, a)) {
                        continue;
                    }
                    const auto root                         = FindRoot(polygons, j);
                    polygons[FindRoot(polygons, i)].parent_ = root;
                }
            }
        }
        auto& head = heads[cy * columns + cx];
        a.next_    = head;
        head       = static_cast<std::uint16_t>(i);
    }

    /*
     * Prepend in reverse so coincident edges enter the winding tessellator in
     * their original order. Only roots retain a nonempty member list.
     */
    for (auto& polygon : polygons) {
        polygon.head_ = polygons.size();
    }
    for (std::size_t i = polygons.size(); i > 0; --i) {
        auto& member   = polygons[i - 1];
        auto& root     = polygons[FindRoot(polygons, i - 1)];
        member.next_   = root.head_;
        root.head_     = i - 1;
        auto& bounds   = root.bounds_;
        bounds.left_   = std::min(bounds.left_, member.bounds_.left_);
        bounds.right_  = std::max(bounds.right_, member.bounds_.right_);
        bounds.top_    = std::min(bounds.top_, member.bounds_.top_);
        bounds.bottom_ = std::max(bounds.bottom_, member.bounds_.bottom_);
    }
    return true;
}

/**
 * @brief Builds one complete coverage tile before committing any destination changes.
 * @param root Bounds and member list of the group.
 * @param polygons All candidates in this draw.
 * @param rule Winding rule applied jointly to intersecting contours.
 * @param tolerance General tessellation tolerance.
 * @param scratch Reusable path for overlapping or self-intersecting contours.
 * @param mask Row-major output tile.
 * @return True when every coverage byte was resolved.
 */
bool MakeGroupMask(
    const Polygon&           root,
    std::span<const Polygon> polygons,
    FillRule                 rule,
    double                   tolerance,
    Path&                    scratch,
    std::span<std::uint8_t>  mask) {
    const auto& first = polygons[root.head_];
    if (first.next_ == polygons.size() && TrySimpleMask(first.vertices_, root.bounds_, mask)) {
        return true;
    }
    scratch.Clear();
    for (auto i = root.head_; i != polygons.size(); i = polygons[i].next_) {
        const auto vertices = polygons[i].vertices_;
        scratch.MoveTo(vertices.front().points_[0]);
        for (const auto& vertex : vertices.subspan(1)) {
            scratch.LineTo(vertex.points_[0]);
        }
        scratch.Close();
    }
    const auto spans =
        Tessellate(scratch, nullptr, PathOperation::UNION, rule, FillRule::WINDING, tolerance);
    return MakePolygonMask(spans, root.bounds_, mask);
}

/**
 * @brief Emits runs from a resolved tile without blending transparent pixels.
 * @param bounds Clipped destination coordinates.
 * @param mask Tightly packed coverage bytes starting at the tile origin.
 * @param data Context forwarded to the writer.
 * @param writer Consumer of nonzero horizontal spans.
 */
void EmitMask(
    RasterBounds                  bounds,
    std::span<const std::uint8_t> mask,
    void*                         data,
    CoverageWriter                writer) {
    const int width = bounds.right_ - bounds.left_;
    for (int y = bounds.top_; y < bounds.bottom_; ++y) {
        for (int begin = 0; begin < width;) {
            const auto coverage = mask[begin];
            int        end      = begin + 1;
            while (end < width && mask[end] == coverage) {
                ++end;
            }
            if (coverage != 0) {
                writer(data, {bounds.left_ + begin, y, bounds.left_ + end, y + 1}, coverage);
            }
            begin = end;
        }
        mask = mask.subspan(width);
    }
}

}

/**
 * @brief Resolves all compact contour groups before submitting their disjoint masks.
 * @param path Validated geometry in device coordinates.
 * @param clip Visible pixel bounds.
 * @param rule Winding rule for overlapping geometry.
 * @param tolerance General winding tessellator tolerance.
 * @param data Context supplied by the painter.
 * @param writer Coverage callback invoked only after the complete draw is resolved.
 * @return True when every contour has been handled.
 */
bool TryPolygonGroups(
    const Path&    path,
    RasterBounds   clip,
    FillRule       rule,
    double         tolerance,
    void*          data,
    CoverageWriter writer) {
    const auto            commands     = path.Commands();
    constexpr std::size_t kMinCommands = 96, kMaxCommands = 8192;
    if (commands.size() < kMinCommands || commands.size() > kMaxCommands) {
        return false;
    }
    std::vector<Polygon> polygons;
    if (!CollectPolygons(commands, clip, polygons) || !GroupPolygons(polygons)) {
        return false;
    }

    /*
     * Stage all tiles before invoking the painter. This allows a dense group or
     * a rounding tie to fall back without painting any pixel a second time.
     */
    std::size_t total = 0;
    for (const auto& root : polygons) {
        if (root.head_ == polygons.size()) {
            continue;
        }
        const auto width  = root.bounds_.right_ - root.bounds_.left_,
                   height = root.bounds_.bottom_ - root.bounds_.top_;
        if (width > kPolygonTileSize || height > kPolygonTileSize) {
            return false;
        }
        total += static_cast<std::size_t>(width * height);
    }
    constexpr std::size_t kMaxMaskBytes = 128 * 1024;
    if (total > kMaxMaskBytes) {
        return false;
    }
    std::vector<std::uint8_t> masks(total);
    auto                      remaining = std::span(masks);
    Path                      scratch;
    for (const auto& root : polygons) {
        if (root.head_ != polygons.size()) {
            const auto& b    = root.bounds_;
            const auto  area = (b.right_ - b.left_) * (b.bottom_ - b.top_);
            if (!MakeGroupMask(root, polygons, rule, tolerance, scratch, remaining.first(area))) {
                return false;
            }
            remaining = remaining.subspan(area);
        }
    }
    remaining = masks;
    for (const auto& root : polygons) {
        if (root.head_ != polygons.size()) {
            const auto& b = root.bounds_;
            EmitMask(b, remaining, data, writer);
            remaining = remaining.subspan((b.right_ - b.left_) * (b.bottom_ - b.top_));
        }
    }
    return true;
}

}
