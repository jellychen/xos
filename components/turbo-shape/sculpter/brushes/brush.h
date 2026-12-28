/**
 * @file brush.h
 * @brief Model-space sculpting tools and parameters held constant for one stroke.
 */

#ifndef TS_SCULPTER_BRUSHES_BRUSH_H
#define TS_SCULPTER_BRUSHES_BRUSH_H

#include "preset.h"

#include <glm/vec3.hpp>

namespace XOS::TS::Sculpter {

/**
 * @brief Configures one stroke. All distances use mesh-local units.
 */
struct Brush {
    /**
     * @brief Starts with the catalog strength and a caller-supplied model radius.
     * @param tool Selected preset.
     * @param radius Radius in local model units.
     */
    explicit Brush(Tool tool = Tool::DRAW, double radius = 1.0) noexcept
        : tool_(tool), radius_(radius) {
        const auto index = static_cast<std::size_t>(tool);
        if (index < Presets().size()) {
            strength_ = Presets()[index].strength_;
        }
    }

    /**
     * @brief Linear RGB paint color, clamped to the unit interval on write.
     */
    glm::vec3 color_{0.8f, 0.2f, 0.1f};

    /**
     * @brief Positive label assigned by Face Set Paint.
     */
    int face_set_ = 1;

    /**
     * @brief Maximum edge length for Density. Zero chooses one quarter of the radius.
     */
    double detail_ = 0.0;
    /** @brief Radial falloff exponent, one keeps the original preset response. */
    double falloff_ = 1.0;

    /**
     * @brief Displacement rule applied to each covered vertex.
     */
    Tool tool_ = Tool::DRAW;

    /**
     * @brief Positive radius of the spherical footprint.
     */
    double radius_ = 1.0;

    /**
     * @brief Signed intensity in [-1, 1]. Negative values reverse the tool.
     */
    double strength_ = 0.25;

    /**
     * @brief Reverse the signed strength for this stroke without changing the preset.
     */
    bool invert_ = false;

    /**
     * @brief Refine long edges under the tip before applying a deformation or paint stamp.
     * @details The inverse density brush contracts unprotected short edges instead.
     */
    bool dynamic_topology_ = false;

    /**
     * @brief Generate the full product of the selected X, Y and Z reflections.
     */
    glm::bvec3 mirror_{false};

    /**
     * @brief Intersection of the three mirror planes in local coordinates.
     */
    glm::dvec3 origin_{0.0};

    /**
     * @brief Leave vertices on open boundary loops untouched.
     */
    bool lock_boundary_ = false;

    /**
     * @brief Require a supplied normal and reject vertices facing away from it.
     */
    bool front_faces_only_ = false;
    /** @brief Limit each stamp to a local surface path from its hit. */
    bool connected_only_ = false;
};

}

#endif
