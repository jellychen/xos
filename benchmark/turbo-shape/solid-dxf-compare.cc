/**
 * @file solid-dxf-compare.cc
 * @brief Replays binary64 DXF geometry records including subnormal and overflowing fields.
 */

#include <solid/io/dxf-geometry.h>

#include <array>
#include <iostream>
#include <limits>

namespace {
using namespace XOS::TS::Solid;
using Dxf = DxfGeometry;
using Row = std::array<double, 58>;

/**
 * @brief Writes a checked point with a separate validity flag.
 * @param out Output fields.
 * @param index First field.
 * @param point Checked coordinates.
 */
void Store(Row& out, unsigned index, std::optional<glm::dvec2> point) {
    if (point) {
        out[index]     = 1.;
        out[index + 1] = point->x;
        out[index + 2] = point->y;
    }
}

/**
 * @brief Writes a checked rectangle and its validity flag.
 * @param out Output fields.
 * @param index First field.
 * @param box Bounds when admitted.
 */
void Store(Row& out, unsigned index, const std::optional<DxfBounds>& box) {
    if (box) {
        out[index]     = 1.;
        out[index + 1] = box->min_.x;
        out[index + 2] = box->min_.y;
        out[index + 3] = box->max_.x;
        out[index + 4] = box->max_.y;
    }
}

/**
 * @brief Exercises conversion, bounds, angle checks and directed arc extrema.
 * @param input Origin, axis, radius, ratio, scale, angles and bulge.
 * @return Fixed-width results in the order checked by the comparison script.
 */
Row Evaluate(const std::array<double, 10>& input) {
    const auto [x, y, a, b, r, ratio, scale, start, end, bulge] = input;
    const glm::dvec2 p(x, y), axis(a, b);
    const auto scaled = Dxf::ScalePoint(p, scale), anchor = Dxf::TransformAnchor(p, scale, axis);
    Row        out{};
    out[0]  = Dxf::ArcFieldsFinite(start, end);
    out[1]  = Dxf::DistinctDegrees(start, end);
    out[2]  = Dxf::FiniteDegrees(start);
    out[3]  = Dxf::FiniteSpan(start, end);
    out[4]  = Dxf::AxisNonzero(axis);
    out[5]  = Dxf::CollapsedCoordinate(p, scaled);
    out[6]  = static_cast<double>(Dxf::EllipseSupport(p, axis, ratio));
    out[7]  = Dxf::ScaleValue(r, scale);
    out[8]  = scaled.x;
    out[9]  = scaled.y;
    out[10] = anchor.x;
    out[11] = anchor.y;
    if (auto value = Dxf::ScaledPositive(r, scale)) {
        out[12] = 1.;
        out[13] = *value;
    }
    Store(out, 14, Dxf::ScaledAxis(axis, scale));
    Store(out, 17, Dxf::TransformedPoint(p, scale, axis));
    auto box = Dxf::UnionBounds({p, p}, {axis, axis});
    out[20]  = box.min_.x;
    out[21]  = box.min_.y;
    out[22]  = box.max_.x;
    out[23]  = box.max_.y;
    Store(out, 24, Dxf::SupportingCircle(p, r));
    Store(out, 29, Dxf::EllipseBounds(p, axis, ratio, start, end));
    Store(out, 34, Dxf::PointBounds(std::array{p, axis, anchor}));
    if (auto arc = Dxf::BulgeArc(p, axis, bulge)) {
        out[39] = 1.;
        out[40] = arc->center_.x;
        out[41] = arc->center_.y;
        out[42] = arc->radius_;
        out[43] = arc->start_;
        out[44] = arc->sweep_;
    }
    if (auto edge = Dxf::BulgedEdgePoints(p, axis, bulge)) {
        out[45]    = edge->count_;
        unsigned i = 46;
        for (const auto& q : edge->Points()) {
            out[i++] = q.x;
            out[i++] = q.y;
        }
    }
    return out;
}
}

/**
 * @brief Reads and writes native binary64 records.
 * @return Zero on successful replay.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    if (Dxf::PointBounds({}) || Dxf::FiniteDegrees(nan) || Dxf::EllipseBounds({}, {}, 1., 0., 1.) ||
        Dxf::AxisNonzero({nan, 1.})) {
        return 2;
    }
    std::array<double, 10> input;
    while (std::cin.read(reinterpret_cast<char*>(input.data()), sizeof(input))) {
        const auto row = Evaluate(input);
        std::cout.write(reinterpret_cast<const char*>(row.data()), sizeof(row));
    }
    return std::cin.eof() && !std::cin.gcount() && std::cout ? 0 : 1;
}
