/**
 * @file path.h
 * @brief Reusable geometry for native and compatibility renderers.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_H
#define XOS_PICASSO_GEOMETRY_PATH_H

#include "path-command.h"
#include "fill-rule.h"
#include "rect.h"

#include <memory>
#include <optional>

#include <span>
#include <vector>

namespace XOS::Picasso {

namespace Detail {
struct PathSubdivision;
}

class Region;
enum class PathOperation;
struct StrokeStyle;

/**
 * @brief Stores contours in absolute coordinates and retains quadratic and cubic controls.
 * @details Coordinates must be finite and in the interval [-1048576, 1048576].
 */
class Path {
public:

    /**
     * @brief Creates an empty path without allocating.
     */
    Path() = default;

    /**
     * @brief Selects the default interior convention for subsequent draws and queries.
     * @param rule Path default, with PATH resetting to winding.
     */
    void SetFillRule(FillRule rule) noexcept {
        fill_rule_ = rule == FillRule::PATH ? FillRule::WINDING : rule;
    }

    /**
     * @brief Applies an optional explicit interior convention.
     * @param rule Requested convention.
     * @return Concrete winding or even-odd rule.
     */
    [[nodiscard]] FillRule ResolveFillRule(FillRule rule = FillRule::PATH) const noexcept {
        return rule == FillRule::PATH ? fill_rule_ : rule;
    }

    /**
     * @brief Copies the commands while allowing other readers to prepare the source geometry.
     * @param other Path to copy.
     */
    Path(const Path& other) : commands_(other.commands_), fill_rule_(other.fill_rule_) {
    }

    /**
     * @brief Replaces this path's geometry and invalidates its prepared subdivision.
     * @param other Geometry to copy.
     * @return The updated path.
     */
    Path& operator=(const Path& other) {
        if (this != &other) {
            commands_  = other.commands_;
            fill_rule_ = other.fill_rule_;
            subdivision_.reset();
        }
        return *this;
    }

    /**
     * @brief Transfers commands and any prepared subdivision.
     * @param other Exclusively owned source.
     */
    Path(Path&& other) noexcept = default;

    /**
     * @brief Replaces geometry with the transferred path.
     * @param other Exclusively owned source.
     * @return The updated path.
     */
    Path& operator=(Path&& other) noexcept = default;

    /**
     * @brief Reserves command storage for repeated construction or a known output size.
     * @param count Total command capacity requested, including closes.
     * @throws std::length_error If the count exceeds the container limit.
     */
    void ReserveCommands(std::size_t count) {
        commands_.reserve(count);
    }

    /**
     * @brief Starts a new contour.
     * @param point Origin of the contour.
     * @throws std::invalid_argument If a coordinate is outside the supported range.
     */
    void MoveTo(Point point);

    /**
     * @brief Extends the current contour or starts one at the given point.
     * @param point Endpoint in path units.
     * @throws std::invalid_argument If a coordinate is outside the supported range.
     */
    void LineTo(Point point);

    /**
     * @brief Extends the current contour with a cubic Bézier.
     * @param control1 First control, used as origin when no contour is active.
     * @param control2 Second control.
     * @param end Curve endpoint.
     * @throws std::invalid_argument If a coordinate is outside the supported range.
     */
    void CubicTo(Point control1, Point control2, Point end);

    /**
     * @brief Appends a native quadratic Bézier without rounding its control point.
     * @param control Quadratic control point, also used as the origin of an empty path.
     * @param end Curve endpoint.
     * @throws std::invalid_argument If a coordinate is outside the supported range.
     */
    void QuadraticTo(Point control, Point end);

    /**
     * @brief Connects to a circular arc and appends cubic segments approximating it.
     * @param center Circle center in path units.
     * @param radius Nonnegative radius in path units.
     * @param start Angle from the positive x axis in radians.
     * @param sweep Signed clockwise angle in radians, up to one revolution.
     * @throws std::invalid_argument If the arc or its control points are outside the path domain.
     */
    void Arc(Point center, double radius, double start, double sweep);

    /**
     * @brief Appends all contours of a path, including its explicit closures.
     * @param path Input geometry, which can also be this path.
     */
    void Append(const Path& path);

    /**
     * @brief Closes the contour and retains its origin as the current point.
     */
    void Close();

    /**
     * @brief Appends a closed contour using the supplied vertices in order.
     * @param vertices Finite points in the path domain. An empty span adds no commands.
     * @throws std::invalid_argument If any point is outside the supported range.
     */
    void AddPolygon(std::span<const Point> vertices);

    /**
     * @brief Appends a closed rectangular contour.
     * @param origin First corner in path units.
     * @param width Signed horizontal extent.
     * @param height Signed vertical extent.
     * @throws std::invalid_argument If any corner is outside the supported range.
     */
    void AddRectangle(Point origin, double width, double height);

    /**
     * @brief Removes every contour.
     */
    void Clear() noexcept;

    /**
     * @brief Converts the filled path into an integer pixel region.
     * @param clip Finite device-pixel clip.
     * @param rule Interior rule for this path.
     * @param tolerance Maximum curve deviation in pixels.
     * @return Binary coverage clipped to the supplied region.
     */
    [[nodiscard]] Region
    ToRegion(const Region& clip, FillRule rule = FillRule::PATH, double tolerance = 0.1) const;

    /**
     * @brief Borrows the commands in insertion order.
     * @return View valid until mutation or destruction of this path.
     */
    [[nodiscard]] std::span<const PathCommand> Commands() const noexcept;

    /**
     * @brief Computes tight local bounds including extrema inside Bézier segments.
     * @return Segment bounds in path units or an empty optional for a move-only path.
     */
    [[nodiscard]] std::optional<Rect> Bounds() const noexcept;

    /**
     * @brief Tests a point against the implicitly closed path in local coordinates.
     * @details Within a curve's control bounds, horizontal ray intersections
     * within 1/4096 path unit of the query count as boundary hits.
     * @param point Query in path units.
     * @param rule Interior winding convention.
     * @param tolerance Legacy tolerance checked for compatibility.
     * @return Whether the point lies on a drawn edge or inside the path.
     */
    [[nodiscard]] bool Contains(Point point, FillRule rule = FillRule::PATH, double tolerance = 0.1)
        const;

    /**
     * @brief Tests a point against the drawable stroke including caps, joins and dashes.
     * @param point Query in path units.
     * @param style Line width, caps, joins and dash pattern.
     * @param tolerance Curve subdivision tolerance in path units.
     * @return Whether the point belongs to the stroked outline.
     */
    [[nodiscard]] bool ContainsStroke(Point point, const StrokeStyle& style, double tolerance = 0.1)
        const;

    /**
     * @brief Expands a solid or dashed stroke into a reusable path with exterior and hole contours.
     * @param style Width, caps, joins, dash lengths and phase in user units.
     * @param tolerance Maximum curve approximation error in user units.
     * @return Independent closed boundary path suitable for filling or boolean operations.
     */
    [[nodiscard]] Path ToStrokePath(const StrokeStyle& style, double tolerance = 0.1) const;

    /**
     * @brief Constructs contours with their fill rule from a pair of path interiors.
     * @param other Second operand in the same coordinates.
     * @param operation Set operation on the interiors.
     * @param rule Fill rule for this path.
     * @param otherRule Fill rule for the second path.
     * @param tolerance Legacy tolerance validated for compatibility.
     * @return Combined path suitable for drawing and further operations.
     */
    [[nodiscard]] Path Combine(
        const Path&   other,
        PathOperation operation,
        FillRule      rule      = FillRule::PATH,
        FillRule      otherRule = FillRule::PATH,
        double        tolerance = 0.1) const;

private:

    /**
     * @brief Retained commands in traversal order.
     */
    std::vector<PathCommand> commands_;

    /**
     * @brief Winding by default, even-odd for normalized boolean results.
     */
    FillRule fill_rule_ = FillRule::WINDING;

    friend struct Detail::PathSubdivision;

    /**
     * @brief Most recent small boolean subdivision, published atomically for concurrent readers.
     */
    mutable std::shared_ptr<const Detail::PathSubdivision> subdivision_;
};

}

#endif
