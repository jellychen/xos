/**
 * @file turn-profile.h
 * @brief Classifies sketch chains against the axis before creating rotational topology.
 */

#ifndef TS_SOLID_HELD_TURN_PROFILE_H
#define TS_SOLID_HELD_TURN_PROFILE_H

#include "sweep-profile.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One connected meridian in the common radius and height chart.
 */
struct TurnMeridian {
    /**
     * @brief Angular sense and singular terminals in the original chain order.
     */
    bool negative_, first_pole_, last_pole_;
    /**
     * @brief Whether the sweep closes around a bounded region and needs reversed faces.
     */
    bool closed_, reversed_;
    /**
     * @brief Region containing this shell, its own region if closed, and nesting parity.
     */
    unsigned outside_ = 0, inside_ = 0;
    bool     cavity_ = false;
};

/**
 * @brief Checked generator curves, with one outer region and one region per closed shell.
 */
struct TurnProfile {
    /**
     * @brief Geometry before the initial rotation and per-chain placement decisions.
     */
    SweepProfile              sketch_;
    std::vector<TurnMeridian> meridians_;
    /**
     * @brief Axis, local mesh origin, extent and tolerance for joining neighboring charts.
     */
    glm::dvec3 origin_{}, axis_{}, center_{};
    double     radius_ = 0., rounding_ = 0.;
    /**
     * @brief Positive sweep in degrees and closed angular range.
     */
    double degrees_ = 0.;
    bool   full_    = false;
    /**
     * @brief Number of material and void regions including the exterior.
     */
    unsigned regions_ = 1;

    /**
     * @brief Lifts the input, verifies the folded meridian chart and classifies nested shells.
     * @param plane Orthonormal sketch frame.
     * @param chains Ordered source curves.
     * @param axisOrigin Local axis base.
     * @param axisDir Local direction of rotation.
     * @param start Initial rotation in radians.
     * @param sweep Signed travel in radians.
     * @return True if all chains admit an unambiguous rotation.
     */
    [[nodiscard]] bool Read(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        glm::dvec2                   axisOrigin,
        glm::dvec2                   axisDir,
        double                       start,
        double                       sweep);
};

}

#endif
