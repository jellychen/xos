/**
 * @file glyph-outline.cc
 * @brief TrueType simple and layered glyph geometry, without a hinting interpreter.
 */

#include "glyph-outline.h"
#include "../core/failure.h"

#include <bit>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief One stored TrueType control point.
 */
struct GlyphPoint {
    /**
     * @brief Glyph point in font design units.
     */
    Point point_;

    /**
     * @brief Whether the point is on the contour or a quadratic control.
     */
    bool on_curve_;
};

/**
 * @brief Flat glyph points and exclusive end indices for their contours.
 */
class Outline {
public:

    /**
     * @brief Flat point storage in the original glyph numbering order.
     */
    std::vector<GlyphPoint> points_;

    /**
     * @brief Exclusive end point index of each contour.
     */
    std::vector<std::size_t> ends_;
};

/**
 * @brief Looks up a glyph's byte offset using the font's loca format.
 * @param offsets Glyph location table.
 * @param index Glyph index or the end sentinel.
 * @param longOffsets Whether locations are 32-bit byte offsets.
 * @return Byte location in the glyph table.
 */
std::size_t GlyphOffset(Bytes offsets, unsigned index, bool longOffsets) {
    return longOffsets ? offsets.U32(4 * index) : 2u * offsets.U16(2 * index);
}

/**
 * @brief Reads one coordinate delta using the selected axis bits.
 * @param data Glyph bytes.
 * @param offset Current byte cursor, advanced on successful reads.
 * @param flag Point flags from the simple-glyph header.
 * @param small Bit selecting an unsigned byte delta with a separate sign.
 * @param same Bit marking a zero word or positive byte delta.
 * @return Signed change in font units from the previous point.
 */
int ReadDelta(Bytes data, std::size_t& offset, unsigned flag, unsigned small, unsigned same) {
    if ((flag & small) != 0) {
        const int magnitude = data.U8(offset++);
        return (flag & same) != 0 ? magnitude : -magnitude;
    }
    if ((flag & same) != 0) {
        return 0;
    }
    const auto value = data.I16(offset);
    offset += 2;
    return value;
}

/**
 * @brief Decodes a positive-contour simple glyph.
 * @param data Bounded glyph record.
 * @param contours Number of contours stored in the header.
 * @param pointBudget Remaining maximum number of points for this glyph load.
 * @return Original quadratic point stream without hinting.
 */
Outline ReadSimple(Bytes data, unsigned contours, std::size_t& pointBudget) {
    Outline outline;
    outline.ends_.reserve(contours);
    std::size_t offset   = 10;
    std::size_t previous = 0;
    for (unsigned index = 0; index < contours; ++index) {
        const std::size_t end = static_cast<std::size_t>(data.U16(offset)) + 1;
        if (end <= previous) {
            Detail::Fail<std::invalid_argument>("Picasso font contour endpoints are out of order");
        }
        outline.ends_.push_back(end);
        previous = end;
        offset += 2;
    }
    const std::size_t pointCount = outline.ends_.back();
    if (pointCount > pointBudget) {
        Detail::Fail<std::length_error>("Picasso font glyph point budget exceeded");
    }
    pointBudget -= pointCount;

    /*
     * Instructions are length-prefixed. The remaining data contains compressed
     * flag runs, then all x deltas, then all y deltas.
     */
    const auto instructions = data.U16(offset);
    static_cast<void>(data.Slice(offset + 2, instructions));
    offset += 2 + instructions;
    std::vector<std::uint8_t> flags;
    flags.reserve(pointCount);
    while (flags.size() < pointCount) {
        const auto flag = data.U8(offset++);
        const auto run  = 1u + ((flag & 0x08) != 0 ? data.U8(offset++) : 0u);
        if (run > pointCount - flags.size()) {
            Detail::Fail<std::invalid_argument>("Picasso font flag run exceeds glyph point count");
        }
        flags.insert(flags.end(), run, flag);
    }
    outline.points_.resize(pointCount);
    std::int64_t x = 0;
    std::int64_t y = 0;
    for (std::size_t index = 0; index < pointCount; ++index) {
        x += ReadDelta(data, offset, flags[index], 0x02, 0x10);
        outline.points_[index].point_.x_ = static_cast<double>(x);
        outline.points_[index].on_curve_ = (flags[index] & 0x01) != 0;
    }
    for (std::size_t index = 0; index < pointCount; ++index) {
        y += ReadDelta(data, offset, flags[index], 0x04, 0x20);
        outline.points_[index].point_.y_ = static_cast<double>(y);
    }
    return outline;
}

/**
 * @brief Reads a compound glyph argument as either a signed offset or unsigned point index.
 * @param data Bounded glyph record.
 * @param offset Current byte cursor, advanced after the argument.
 * @param words Whether both arguments use two bytes.
 * @param signedValue Whether the field is signed.
 * @return Offset or point index in integer form.
 */
int ReadArgument(Bytes data, std::size_t& offset, bool words, bool signedValue) {
    if (words) {
        const int result = signedValue ? static_cast<int>(data.I16(offset)) : data.U16(offset);
        offset += 2;
        return result;
    }
    const auto value = data.U8(offset++);
    return signedValue ? static_cast<int>(std::bit_cast<std::int8_t>(value)) : value;
}

/**
 * @brief Recursively decodes one glyph, preserving point order for component anchors.
 * @param glyphs Bounded glyph data table.
 * @param offsets Bounded glyph location table.
 * @param longOffsets Whether glyph locations use 32-bit byte offsets.
 * @param glyphCount Number of valid glyphs.
 * @param glyph Index of the glyph to decode.
 * @param depth Current component recursion depth.
 * @param budget Remaining shared work units for simple and composite glyphs.
 * @return Outline in TrueType font units.
 */
Outline ReadGlyph(
    Bytes        glyphs,
    Bytes        offsets,
    bool         longOffsets,
    unsigned     glyphCount,
    unsigned     glyph,
    unsigned     depth,
    std::size_t& budget) {
    if (glyph >= glyphCount) {
        Detail::Fail<std::invalid_argument>("Picasso font component references an invalid glyph");
    }
    if (depth > 32 || budget == 0) {
        Detail::Fail<std::length_error>("Picasso font component budget exceeded");
    }
    --budget;
    const auto begin = GlyphOffset(offsets, glyph, longOffsets);
    const auto end   = GlyphOffset(offsets, glyph + 1, longOffsets);
    if (end < begin) {
        Detail::Fail<std::invalid_argument>("Picasso font glyph offsets are out of order");
    }
    const auto data = glyphs.Slice(begin, end - begin);
    if (begin == end) {
        return {};
    }
    const auto count = data.I16(0);
    static_cast<void>(data.Slice(0, 10));
    if (count > 0) {
        return ReadSimple(data, static_cast<unsigned>(count), budget);
    }
    if (count == 0) {
        return {};
    }
    if (count != -1) {
        Detail::Fail<std::invalid_argument>("Picasso font contour type is invalid");
    }

    /*
     * Process components in numbering order. The unhinted default uses design
     * offsets, or aligns an existing parent point with a transformed child point.
     */
    Outline     outline;
    std::size_t offset          = 10;
    unsigned    flags           = 0;
    bool        hasInstructions = false;
    do {
        flags                     = data.U16(offset);
        const auto componentGlyph = data.U16(offset + 2);
        offset += 4;
        const bool words  = (flags & 0x01) != 0;
        const bool xy     = (flags & 0x02) != 0;
        const int  first  = ReadArgument(data, offset, words, xy);
        const int  second = ReadArgument(data, offset, words, xy);
        hasInstructions   = hasInstructions || (flags & 0x0100) != 0;

        /*
         * The 2.14 coefficients are stored by column. Apply the matrix before translation.
         */
        double xx      = 1.0;
        double xyScale = 0.0;
        double yx      = 0.0;
        double yy      = 1.0;
        /**
         * @brief Consumes one signed 2.14 component coefficient.
         * @return Converted floating-point coefficient.
         */
        const auto nextScale = [&data, &offset]() {
            const double value = data.I16(offset) / 16384.0;
            offset += 2;
            return value;
        };
        if ((flags & 0x08) != 0) {
            xx = nextScale();
            yy = xx;
        } else if ((flags & 0x40) != 0) {
            xx = nextScale();
            yy = nextScale();
        } else if ((flags & 0x80) != 0) {
            xx      = nextScale();
            yx      = nextScale();
            xyScale = nextScale();
            yy      = nextScale();
        }
        /**
         * @brief Maps a component point through the coefficient matrix.
         * @param point Point in design units.
         * @return Point in the composite glyph coordinate system.
         */
        const auto map = [xx, yx, xyScale, yy](Point point) {
            return Point{xx * point.x_ + xyScale * point.y_, yx * point.x_ + yy * point.y_};
        };

        auto child =
            ReadGlyph(glyphs, offsets, longOffsets, glyphCount, componentGlyph, depth + 1, budget);
        Point translation{static_cast<double>(first), static_cast<double>(second)};
        if (!xy) {
            const auto parentIndex = static_cast<std::size_t>(first);
            const auto childIndex  = static_cast<std::size_t>(second);
            if (parentIndex >= outline.points_.size() || childIndex >= child.points_.size()) {
                Detail::Fail<std::invalid_argument>(
                    "Picasso font component point index out of range");
            }
            const Point parent = outline.points_[parentIndex].point_;
            const Point anchor = map(child.points_[childIndex].point_);
            translation        = {parent.x_ - anchor.x_, parent.y_ - anchor.y_};
        } else if ((flags & 0x1800) == 0x0800) {
            translation = map(translation);
        }

        const auto base = outline.points_.size();
        for (const auto& point : child.points_) {
            const Point mapped = map(point.point_);
            outline.points_.push_back({
                {mapped.x_ + translation.x_, mapped.y_ + translation.y_},
                point.on_curve_
            });
        }
        for (const auto childEnd : child.ends_) {
            outline.ends_.push_back(base + childEnd);
        }
    } while ((flags & 0x20) != 0);

    if (hasInstructions) {
        const auto countBytes = data.U16(offset);
        static_cast<void>(data.Slice(offset + 2, countBytes));
    }
    return outline;
}

/**
 * @brief Inserts an implied on-curve point between adjacent off-curve controls.
 * @param a First off-curve point.
 * @param b Second off-curve point.
 * @return Quadratic midpoint.
 */
Point Midpoint(Point a, Point b) noexcept {
    return {std::midpoint(a.x_, b.x_), std::midpoint(a.y_, b.y_)};
}

/**
 * @brief Emits one closed quadratic contour using explicit and implied on-curve points.
 * @param path Destination path in image coordinates.
 * @param points Glyph contour in font-unit order.
 * @param baseline Output baseline origin.
 * @param scale Output units per font unit.
 */
void TraceContour(Path& path, std::span<const GlyphPoint> points, Point baseline, double scale) {
    /**
     * @brief Places a design-unit point at the requested output baseline.
     * @param point Glyph point in design units.
     * @return Device point scaled and translated to the baseline.
     */
    const auto map = [baseline, scale](Point point) {
        return Point{baseline.x_ + point.x_ * scale, baseline.y_ - point.y_ * scale};
    };
    Point start;
    if (points.front().on_curve_) {
        start  = map(points.front().point_);
        points = points.subspan(1);
    } else if (points.back().on_curve_) {
        start  = map(points.back().point_);
        points = points.first(points.size() - 1);
    } else {
        start = map(Midpoint(points.front().point_, points.back().point_));
    }
    path.MoveTo(start);

    /*
     * Consecutive off-curve points imply an on-curve midpoint. An off-curve
     * point at the end controls the curve back to the origin.
     */
    Point control{};
    bool  pending = false;
    for (const auto& point : points) {
        const Point mapped = map(point.point_);
        if (point.on_curve_) {
            if (pending) {
                path.QuadraticTo(control, mapped);
            } else {
                path.LineTo(mapped);
            }
            pending = false;
        } else {
            if (pending) {
                const Point middle = Midpoint(control, mapped);
                path.QuadraticTo(control, middle);
            }
            control = mapped;
            pending = true;
        }
    }
    if (pending) {
        path.QuadraticTo(control, start);
    }
    path.Close();
}

}

/**
 * @brief Loads, positions and converts one TrueType outline for the rasterizer.
 * @param glyphs Bounded glyf data.
 * @param offsets Bounded loca data.
 * @param longOffsets Whether locations use 32-bit byte offsets.
 * @param glyphCount Number of defined glyphs.
 * @param glyph Index of this glyph.
 * @param baseline Output baseline origin.
 * @param scale Output units per design unit.
 * @return Geometry in output coordinates.
 */
Path DecodeGlyphOutline(
    Bytes    glyphs,
    Bytes    offsets,
    bool     longOffsets,
    unsigned glyphCount,
    unsigned glyph,
    Point    baseline,
    double   scale) {
    std::size_t budget  = 1000000;
    const auto  outline = ReadGlyph(glyphs, offsets, longOffsets, glyphCount, glyph, 0, budget);
    Path        path;
    std::size_t begin = 0;
    const std::span<const GlyphPoint> points(outline.points_);
    for (const auto end : outline.ends_) {
        TraceContour(path, points.subspan(begin, end - begin), baseline, scale);
        begin = end;
    }
    return path;
}

}
