/**
 * @file record-curve.h
 * @brief Reads portable curves and exposes their original parameters.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RECORD_CURVE_H
#define TS_SOLID_CURVE_RECORD_CURVE_H

#include "segment.h"
#include "spatial-ellipse.h"

#include "solid/surface/record-surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Curve record payload with owned vertices and homogeneous spline controls.
 */
using RecordGeometry = std::variant<SpatialLine, std::vector<glm::dvec3>, SpatialEllipse, Curve>;

/**
 * @brief Read-only evaluator preserving line, angle, polyline and spline parameters.
 */
class RecordCurve {
public:

    /**
     * @brief Adopts a line, polyline, ellipse or spline in its own parameters.
     * @param geometry Curve data transferred into the evaluator.
     * @return Evaluator or no value for an invalid primitive.
     */
    [[nodiscard]] static std::optional<RecordCurve> Read(RecordGeometry geometry);

    /**
     * @brief Preserves the circle tag for exact analytic sweep output.
     * @param frame Center and two unit directions.
     * @param radius Positive circle radius.
     * @return Evaluator or no value for invalid input.
     */
    [[nodiscard]] static std::optional<RecordCurve> Circle(const PlaneForm& frame, double radius);

    /**
     * @brief Infers the degree from full knots and homogeneous controls.
     * @param knots Full knot sequence.
     * @param controls Weighted coordinates, unit weights for a polynomial spline.
     * @return Evaluator owning both arrays or no value on failure.
     */
    [[nodiscard]] static std::optional<RecordCurve> ReadSpline(
        std::vector<double>     knots,
        std::vector<glm::dvec4> controls);

    /**
     * @brief Follows a polyline or spline leader along two supporting surfaces.
     * @param leader Approximate parameter guide.
     * @param first First support.
     * @param second Second support.
     * @return Intersection evaluator or no value for a disallowed leader.
     */
    [[nodiscard]] static std::optional<RecordCurve>
    Intersection(RecordCurve leader, RecordSurface first, RecordSurface second);

    /**
     * @brief Evaluates the native curve or a traced surface intersection.
     * @param t Native parameter, in radians for conics.
     * @return Point or no value for invalid parameters or a failed solve.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(double t) const;

    /**
     * @brief Evaluates a position and its derivative with respect to the record parameter.
     * @param t Native parameter.
     * @return Point and first derivative or no value for a traced intersection or singular input.
     */
    [[nodiscard]] std::optional<SpatialLine> Derivs(double t) const noexcept;

    /**
     * @brief Extracts the ordered sweep primitives over an increasing interval.
     * @param interval Native parameter limits, in radians for conics.
     * @return Lines, an analytic circle arc or a trimmed rational spline, empty on failure.
     */
    [[nodiscard]] std::optional<std::vector<PlacedSegment>> CurvePieces(glm::dvec2 interval) const;

private:

    /**
     * @brief Takes ownership of a validated curve record.
     * @param geometry Native evaluator data.
     */
    explicit RecordCurve(RecordGeometry&& geometry) : geometry_(std::move(geometry)) {
    }

    /**
     * @brief Evaluates the stored curve independently of any supporting surfaces.
     * @param t Native parameter.
     * @return Position and derivative of the primitive or intersection leader.
     */
    [[nodiscard]] std::optional<SpatialLine> Evaluate(double t) const noexcept;

    /**
     * @brief Direct geometry or the leader of an intersection.
     */
    RecordGeometry geometry_;
    /**
     * @brief Optional pair of supporting surfaces for a traced intersection.
     */
    std::shared_ptr<const std::array<RecordSurface, 2>> supports_;
    /**
     * @brief Distinguishes recorded circles from ellipses with equal radii.
     */
    bool circle_ = false;
};

}

#endif
