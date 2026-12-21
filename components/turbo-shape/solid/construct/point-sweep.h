/**
 * @file point-sweep.h
 * @brief Sweeps a placed section along a spatial sketch with optional profile controls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_POINT_SWEEP_H
#define TS_SOLID_CONSTRUCT_POINT_SWEEP_H

#include "point-path.h"
#include "sweep.h"

namespace XOS::TS::Solid {

/**
 * @brief Controls how the distance between guides changes the section.
 */
enum class RailFit {
    /**
     * @brief Apply the guide spacing ratio to both transverse directions.
     */
    SCALE,

    /**
     * @brief Scale only along the line between the guide crossings.
     */
    STRETCH
};

/**
 * @brief Profile controls over normalized path length. The guide polylines are borrowed.
 */
struct SweepOptions {
    /**
     * @brief Transport frame and world reference used only for the direction mode.
     */
    SweepFrame frame_ = SweepFrame::FOLLOW;
    glm::dvec3 direction_{};

    /**
     * @brief Total right-handed twist in radians and final transverse size factor.
     */
    double twist_ = 0., scale_ = 1.;

    /**
     * @brief One or two guides replace the other controls. Stretch changes only the guide axis.
     */
    std::span<const std::vector<glm::dvec3>> rails_{};
    RailFit                                  rail_fit_ = RailFit::SCALE;
};

/**
 * @brief Sweeps a section along a spatial sketch, sharing a single section at each mitre.
 * @param profile Closed curve chains at the start, exterior before holes.
 * @param path Connected drawing pieces in traversal order.
 * @param options Frame, twist, end scale or guide rails.
 * @return Checked closed body, empty when the sweep cannot be certified.
 */
[[nodiscard]] Body SweepPoints(
    std::span<const Curve>      profile,
    std::span<const PointPiece> path,
    const SweepOptions&         options = {});

/**
 * @brief Sweeps a section along a spatial sketch, sharing a single section at each mitre.
 * @param profile Polygonal drawing placed at the start of the path.
 * @param path Connected drawing pieces in traversal order.
 * @param options Frame, twist, end scale or guide rails.
 * @return Checked closed body, empty when the sweep cannot be certified.
 */
[[nodiscard]] Body SweepPoints(
    const Region&               profile,
    std::span<const PointPiece> path,
    const SweepOptions&         options = {});

/**
 * @brief Sweeps a polygonal sketch along straight segments between consecutive points.
 * @param profile Sketch at the start of the polyline.
 * @param points Spatial path vertices.
 * @param options Optional placement controls.
 * @return Checked solid or failure.
 */
[[nodiscard]] Body SweepPoints(
    const Region&               profile,
    std::span<const glm::dvec3> points,
    const SweepOptions&         options = {});

}

#endif
