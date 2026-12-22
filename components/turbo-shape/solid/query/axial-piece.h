/**
 * @file axial-piece.h
 * @brief Analytic pieces of a section through the rotation axis.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_AXIAL_PIECE_H
#define TS_SOLID_QUERY_AXIAL_PIECE_H

#include "face-surface.h"
#include "solid/curve/plane-section.h"

namespace XOS::TS::Solid {

/**
 * @brief Section primitive type.
 */
enum class AxialPieceKind {
    /**
     * @brief Finite segment.
     */
    LINE,

    /**
     * @brief Circular arc in positive section orientation.
     */
    ARC,

    /**
     * @brief Untrimmed circle.
     */
    CIRCLE
};

/**
 * @brief One ordered analytic section primitive in model coordinates.
 */
struct AxialPiece {
    /**
     * @brief Underlying primitive.
     */
    AxialPieceKind kind_ = AxialPieceKind::LINE;

    /**
     * @brief Endpoints for a segment or arc.
     */
    glm::dvec3 start_{}, end_{};

    /**
     * @brief Centre of a circular piece.
     */
    glm::dvec3 centre_{};

    /**
     * @brief Radius of the complete circle or arc.
     */
    double radius_ = 0.;
};

/**
 * @brief Trims a nonplanar analytic face through its axis.
 * @param body Source solid.
 * @param face Face to section.
 * @param plane Axial cutting plane.
 * @return Lines, arcs or circles, absent on planar or unsupported faces.
 */
[[nodiscard]] std::optional<std::vector<AxialPiece>>
AxialFaceSection(const Body& body, std::size_t face, const PlaneForm& plane);

/**
 * @brief Trims analytic meridians to a face, including planar caps.
 * @param body Source solid.
 * @param face Face to section.
 * @param plane Axial cutting plane.
 * @return Ordered section pieces or no value if the plane is not axial or trimming fails.
 */
[[nodiscard]] std::optional<std::vector<AxialPiece>>
RevolvedFaceSection(const Body& body, std::size_t face, const PlaneForm& plane);

/**
 * @brief Welds nearby line ends to arc ends or the first eligible line intersection.
 * @param pieces Section pieces in traversal order.
 * @param recordTolerance Positive record tolerance in model units.
 */
void WeldSectionEnds(std::span<AxialPiece> pieces, double recordTolerance = 2. * ZoneTolerance());

}

#endif
