/**
 * @file tube-options.h
 * @brief Controls curve sampling, cross sections and the two ends of a swept tube.
 */

#ifndef TS_LATHE_TUBE_OPTIONS_H
#define TS_LATHE_TUBE_OPTIONS_H

#include <cstddef>
#include <span>

#include <glm/vec2.hpp>

namespace XOS::TS::Lathe {

/**
 * @brief Selects the curve used between successive controls.
 */
enum class TubeSpline {
    /**
     * @brief Interpolating cubic through the control positions.
     */
    CATMULL_ROM,

    /**
     * @brief Uniform cubic with extrapolated ends for an open path.
     */
    B_SPLINE,

    /**
     * @brief Piecewise cubic with independent relative handles.
     */
    BEZIER,

    /**
     * @brief Straight segments with a bisecting frame at each corner.
     */
    LINEAR
};

/**
 * @brief Describes a tube in object space. All angles are in radians.
 */
struct TubeOptions {
    /**
     * @brief Centerline interpolation.
     */
    TubeSpline spline_ = TubeSpline::CATMULL_ROM;

    /**
     * @brief Angular divisions when using the circular section.
     */
    size_t sides_ = 16;

    /**
     * @brief Total longitudinal divisions. Zero targets square outer quads.
     */
    size_t divisions_ = 0;

    /**
     * @brief Join the last point to the first, welding the seam.
     */
    bool closed_ = false;

    /**
     * @brief Close the first end with a disk or annulus.
     */
    bool cap_start_ = true;

    /**
     * @brief Close the last end with a disk or annulus.
     */
    bool cap_end_ = true;

    /**
     * @brief Start and end roundness in [0, 1]. Full rounding gives a dome or a rolled rim.
     */
    glm::vec2 rounding_{0};

    /**
     * @brief Angular steps per quarter turn at a rounded end.
     */
    size_t round_segments_ = 6;

    /**
     * @brief Generate corner UVs with independent seams on both axes.
     */
    bool uv_ = true;

    /**
     * @brief Inner to outer radius ratio in [0, 1). Zero makes a solid.
     */
    float inner_ratio_ = 0;

    /**
     * @brief Let the bore reach the start. Disable to leave a solid floor.
     */
    bool hole_start_ = true;

    /**
     * @brief Let the bore reach the end. Disable to leave a solid floor.
     */
    bool hole_end_ = true;

    /**
     * @brief Linear radius multiplier at the end of an open path.
     */
    float end_scale_ = 1;

    /**
     * @brief Additional section rotation accumulated along the path.
     */
    float twist_ = 0;

    /**
     * @brief Optional counterclockwise section around the origin. Its size overrides sides.
     */
    std::span<const glm::vec2> profile_{};

    /**
     * @brief Matching target section for an open path. Both spans are borrowed during Build.
     */
    std::span<const glm::vec2> end_profile_{};

    /**
     * @brief Distance from the spine to the helical centerline in model units.
     */
    float spiral_offset_ = 0;

    /**
     * @brief Total rotation of the helical centerline.
     */
    float spiral_angle_ = 0;

    /**
     * @brief Initial angle of the helical offset in the transported frame.
     */
    float spiral_phase_ = 0;

    /**
     * @brief Final multiplier of the spiral offset.
     */
    float spiral_scale_ = 1;

    /**
     * @brief Allocation limit checked before mesh generation. Increase for offline work.
     */
    size_t max_faces_ = 4000000;
};

}

#endif
