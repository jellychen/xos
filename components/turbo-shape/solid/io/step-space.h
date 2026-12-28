/**
 * @file step-space.h
 * @brief Resolves STEP placements, lines and wrapped curves in model units.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_SPACE_H
#define TS_SOLID_IO_STEP_SPACE_H

#include "step-model.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Trims a clamped spatial spline to an increasing STEP edge interval.
 * @param curve Full supporting curve, transferred on success.
 * @param start Position of the first vertex in curve order.
 * @param end Position of the last vertex in curve order.
 * @return Bounded curve in its native coordinates, including unwrapped seam intervals.
 */
[[nodiscard]] std::optional<Curve>
TrimStepCurve(Curve&& curve, const glm::dvec3& start, const glm::dvec3& end);

/**
 * @brief Borrowed reference resolver for one STEP representation context.
 */
class StepSpace {
public:

    /**
     * @brief Associates the record table with the body's own length unit.
     * @param model Borrowed table, valid throughout decoding.
     * @param scale Positive millimeters per source unit.
     * @param angle Radians per native angle.
     */
    StepSpace(const StepModel& model, double scale, double angle = 1.) noexcept
        : model_(model), scale_(scale), angle_(angle) {
    }

    /**
     * @brief Reads one Cartesian point in three dimensions.
     * @param id Point identifier.
     * @param point Millimeter position.
     * @return True on finite output.
     */
    [[nodiscard]] bool Point(unsigned id, glm::dvec3& point) const noexcept;

    /**
     * @brief Resolves an orthonormal support from PLANE and AXIS2_PLACEMENT_3D.
     * @param id Surface identifier.
     * @param plane Native origin and normalized basis.
     * @return True for a supported finite frame.
     */
    [[nodiscard]] bool Plane(unsigned id, PlaneForm& plane) const noexcept;

    /**
     * @brief Decodes a placement or an affine Cartesian operator for an assembly.
     * @param id STEP frame or operator.
     * @param matrix Output local map with a millimeter translation.
     * @return True on a finite nonsingular frame.
     */
    [[nodiscard]] bool Frame(unsigned id, glm::dmat4& matrix) const noexcept;

    /**
     * @brief Reads an exact STEP spline in this representation's length units.
     * @param id Simple or compound entity.
     * @param surface Require a surface when true, a spatial curve otherwise.
     * @param budget Remaining control point budget, shared across all roots.
     * @param result Private workspace receiving exactly one spline on success.
     * @param parameter Require two unscaled parameter coordinates per control.
     * @return False on malformed references, incompatible types or excess data.
     */
    [[nodiscard]] bool SplineEntity(
        unsigned     id,
        bool         surface,
        std::size_t& budget,
        Geometry&    result,
        bool         parameter = false) const;

    /**
     * @brief Resolves a full analytic circle with its own placement and units.
     * @param id Circle record.
     * @param frame Output center and orthonormal basis.
     * @param radius Positive radius in millimeters.
     * @return True for a well-formed finite circle.
     */
    [[nodiscard]] bool Circle(unsigned id, PlaneForm& frame, double& radius) const noexcept;

    /**
     * @brief Resolves a cylindrical or conical support against one unwrapped rectangular trim.
     * @param id Wall placement, radius and optional semi-angle.
     * @param ring Oriented corners of one bounded wall.
     * @param points World positions for the current shell.
     * @param reversed Whether this face uses the back of the support.
     * @return Bounded native chart or an empty surface for unsupported trims.
     */
    [[nodiscard]] Surface Wall(
        unsigned                       id,
        std::span<const std::uint32_t> ring,
        std::span<const glm::dvec3>    points,
        bool                           reversed) const;

    /**
     * @brief Recovers a cylinder bounded by two translated rational screw traces.
     * @param id Analytic cylinder record.
     * @param left Increasing angular trace at the first generator endpoint.
     * @param right Increasing angular trace at the second generator endpoint.
     * @param reversed Whether the face normal points toward the cylinder axis.
     * @return Exact tensor chart or an empty surface on a placement, radius or orientation
     * mismatch.
     */
    [[nodiscard]] Surface
    ScrewWall(unsigned id, const Curve& left, const Curve& right, bool reversed) const;

    /**
     * @brief Restricts an analytic circular edge between distinct topological vertices.
     * @param id Circle identifier.
     * @param start Point at the lower curve parameter.
     * @param end Point at the upper curve parameter.
     * @param wall Optional cylinder or cone. Zero preserves the circle's native frame.
     * @param uniform Rephase a spline boundary into equal circular spans.
     * @return Exact bounded curve or failure.
     */
    [[nodiscard]] std::optional<Curve> Arc(
        unsigned          id,
        const glm::dvec3& start,
        const glm::dvec3& end,
        unsigned          wall    = 0,
        bool              uniform = false) const;

    /**
     * @brief Resolves the spatial basis of a wrapped edge, independently of stored UV curves.
     * @param id Input curve identifier replaced by its three-dimensional basis.
     * @return True for a bounded wrapper chain ending at a real curve record.
     */
    [[nodiscard]] bool Carrier(unsigned& id) const noexcept;

    /**
     * @brief Splits a full circle or clamped closed spline at its opposite parameter.
     * @param id Resolved spatial carrier.
     * @param start Position of the shared seam vertex.
     * @param budget Remaining control budget across all roots.
     * @return Two bounded curves in increasing order, or failure for a nonperiodic edge.
     */
    [[nodiscard]] std::optional<std::pair<Curve, Curve>>
    SplitTurn(unsigned id, const glm::dvec3& start, std::size_t& budget) const;

    /**
     * @brief Checks an EDGE_CURVE's endpoints and direction against its geometric support.
     * @param id Curve or surface-curve identifier.
     * @param start Point at the smaller curve parameter.
     * @param end Point at the greater curve parameter.
     * @param surfaces Both supporting plane identifiers of the incident faces.
     * @param interval Receives the native linear parameter range on explicit lines.
     * @return True for a consistent 3D line or a uniquely determined plane intersection.
     */
    [[nodiscard]] bool Edge(
        unsigned          id,
        const glm::dvec3& start,
        const glm::dvec3& end,
        glm::uvec2        surfaces,
        glm::dvec2&       interval) const noexcept;

private:

    /**
     * @brief Reads a placement and a positive radius in the model's length units.
     * @param fields Attributes of a verified circle or cylinder entity.
     * @param frame Orthonormal placement.
     * @param radius Receives millimeters.
     * @return True on a complete finite record.
     */
    [[nodiscard]] bool Radial(StepCursor fields, PlaneForm& frame, double& radius) const noexcept;

    /**
     * @brief Resolves an orthogonal STEP placement shared by planes and circles.
     * @param frame Placement entity.
     * @param plane Decoded position and axes.
     * @return True if the frame is finite and nondegenerate.
     */
    [[nodiscard]] bool Placement(unsigned frame, PlaneForm& plane) const noexcept;

    /**
     * @brief Non-owning exchange and source length factor.
     */
    const StepModel& model_;
    double           scale_, angle_;
};
}

}

#endif
