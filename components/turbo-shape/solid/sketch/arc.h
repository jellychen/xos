/**
 * @file arc.h
 * @brief Constructs sketch circles and classifies oriented line and arc pieces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_ARC_H
#define TS_SOLID_SKETCH_ARC_H

#include "solid/curve/circular-arc.h"
#include "solid/curve/linear-image.h"

#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief A sketch circle defined by its center and radius in the sketch plane.
 */
struct SketchCircle {
    /**
     * @brief Center in local coordinates.
     */
    glm::dvec2 center_;

    /**
     * @brief Radius in model units.
     */
    double radius_;
};

/**
 * @brief Measures the length of a sketch chord.
 * @param a First point.
 * @param b Second point.
 * @return Euclidean length in sketch units.
 */
[[nodiscard]] double SketchDistance(glm::dvec2 a, glm::dvec2 b) noexcept;

/**
 * @brief Normalizes a sketch chord.
 * @param from Chord start.
 * @param to Chord end.
 * @return Unit direction or no value for nonfinite length or length at most 1e-9.
 */
[[nodiscard]] std::optional<glm::dvec2> UnitBetween(glm::dvec2 from, glm::dvec2 to) noexcept;

/**
 * @brief Turns a unit chord counterclockwise by a quarter turn.
 * @param from Chord start.
 * @param to Chord end.
 * @return Left normal or no value for an invalid chord.
 */
[[nodiscard]] std::optional<glm::dvec2> LeftNormalBetween(glm::dvec2 from, glm::dvec2 to) noexcept;

/**
 * @brief Constructs a circle through two points with a prescribed first tangent.
 * @param from Contact point.
 * @param other Second point.
 * @param direction Unit tangent at the first point.
 * @return Center and positive radius or no value for a singular construction.
 */
[[nodiscard]] std::optional<SketchCircle>
TangentArcCenter(glm::dvec2 from, glm::dvec2 other, glm::dvec2 direction) noexcept;

/**
 * @brief Projects a pick onto the perpendicular bisector.
 * @param start Chord start.
 * @param end Chord end.
 * @param pick Cursor position.
 * @return Closest center on the bisector or no value for invalid geometry.
 */
[[nodiscard]] std::optional<glm::dvec2>
BisectorCenter(glm::dvec2 start, glm::dvec2 end, glm::dvec2 pick) noexcept;

/**
 * @brief Checks tangency to a circle at the pick.
 * @param center Circle center.
 * @param point Radial endpoint.
 * @param direction Unit tangent to test.
 * @return True if the radial dot product is within one millionth.
 */
[[nodiscard]] bool
IsSquareToRadius(glm::dvec2 center, glm::dvec2 point, glm::dvec2 direction) noexcept;

/**
 * @brief Tests incidence with an infinite sketch line.
 * @param point Query point.
 * @param origin Line origin.
 * @param direction Nonzero direction.
 * @param tolerance Maximum perpendicular distance.
 * @return True for a valid line containing the point within tolerance.
 */
[[nodiscard]] bool
OnLine(glm::dvec2 point, glm::dvec2 origin, glm::dvec2 direction, double tolerance) noexcept;

/**
 * @brief Solves the two chord bisectors in translated coordinates.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @return Finite center or no value when the determinant is too small.
 */
[[nodiscard]] std::optional<glm::dvec2>
Circumcenter(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) noexcept;

/**
 * @brief Finds a circle shared by short sketch chords.
 * @param lines Borrowed endpoints of at least three chords.
 * @param tolerance Relative radial allowance scaled by one plus the sampled span.
 * @return Circle or no value for inconsistent or overly long chords.
 */
[[nodiscard]] std::optional<SketchCircle> LinesOnCircle(
    std::span<const PlanarLine> lines,
    double                      tolerance) noexcept;

/**
 * @brief Reconstructs the oriented circular arc passing through a third pick.
 * @param start First endpoint.
 * @param end Last endpoint.
 * @param through Interior arc point.
 * @return Directed arc with the requested endpoints or no value on degeneracy.
 */
[[nodiscard]] std::optional<CircularArc>
ThreePointCircle(glm::dvec2 start, glm::dvec2 end, glm::dvec2 through) noexcept;

/**
 * @brief Picks the admissible arc midpoint nearest the cursor.
 * @param start First endpoint.
 * @param end Last endpoint.
 * @param pick Cursor in sketch space.
 * @param radius Optional fixed radius.
 * @param sweep Optional unsigned angle in radians, taking precedence.
 * @return Midpoint or no value for incompatible constraints.
 */
[[nodiscard]] std::optional<glm::dvec2> ArcThirdPoint(
    glm::dvec2            start,
    glm::dvec2            end,
    glm::dvec2            pick,
    std::optional<double> radius = std::nullopt,
    std::optional<double> sweep  = std::nullopt) noexcept;

/**
 * @brief Classifies the left of a loop edge against a directed line.
 * @param edge Oriented loop edge.
 * @param line Two points on the supporting line.
 * @param tolerance Nonnegative relative tolerance.
 * @return True for matching sense, false for opposite sense, empty if unrelated.
 */
[[nodiscard]] std::optional<bool>
LeftSideAlongLine(const PlanarLine& edge, const PlanarLine& line, double tolerance) noexcept;

/**
 * @brief Classifies an oriented arc on a supporting circle.
 * @param arc Boundary arc with signed turn.
 * @param circle Supporting circle.
 * @param tolerance Nonnegative relative tolerance.
 * @return True for the interior, false for the exterior, empty if unrelated.
 */
[[nodiscard]] std::optional<bool>
LeftSideInsideCircle(const CircularArc& arc, const SketchCircle& circle, double tolerance) noexcept;

/**
 * @brief Selects the middle of the shorter arc between reflected crossings.
 * @param circle Supporting circle.
 * @param toward Point on the reflection axis.
 * @param crossing One crossing on the circle.
 * @return Midpoint or no value for an undefined axis.
 */
[[nodiscard]] std::optional<glm::dvec2>
ShorterPieceMiddle(const SketchCircle& circle, glm::dvec2 toward, glm::dvec2 crossing) noexcept;

/**
 * @brief Measures the unsigned turn between two sketch tangents.
 * @param before Incoming direction.
 * @param after Outgoing direction.
 * @return Angle in radians or no value for nonfinite or vanishing directions.
 */
[[nodiscard]] std::optional<double> JointTurn(glm::dvec2 before, glm::dvec2 after) noexcept;

}

#endif
