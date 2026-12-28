/**
 * @file kernel.h
 * @brief Local measurements and stateless sculpting kernels.
 */

#ifndef TS_SCULPTER_BRUSHES_KERNEL_H
#define TS_SCULPTER_BRUSHES_KERNEL_H

#include "brush.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Collects the measurements for one vertex in a single mirrored footprint.
 */
struct Input {
    /**
     * @brief Vector from the hit to the vertex.
     */
    glm::dvec3 offset_;

    /**
     * @brief Unit direction shared by the entire brush plane.
     */
    glm::dvec3 normal_;

    /**
     * @brief Local unit normal for inflation.
     */
    glm::dvec3 vertex_normal_;

    /**
     * @brief Vector from this vertex to its one-ring average.
     */
    glm::dvec3 relaxation_;

    /**
     * @brief Absolute cursor translation from the grab anchor.
     */
    glm::dvec3 drag_;

    /**
     * @brief Distance above the weighted plane.
     */
    double height_;

    /**
     * @brief Spherical brush radius.
     */
    double radius_;

    /**
     * @brief Smooth radial attenuation in [0, 1].
     */
    double falloff_;

    /**
     * @brief Signed strength after falloff, masking and pressure.
     */
    double strength_;

    /**
     * @brief Selected variant and signed twist in radians.
     */
    Tool   tool_;
    double angle_;

    /**
     * @brief Offset already accumulated along the brush normal during this stroke.
     */
    double accumulated_;

    /**
     * @brief Masked radial coefficient for pinching independent of the relief magnitude.
     */
    double pinch_;

    /**
     * @brief Fitted height gradients on either side of a double-plane scrape.
     */
    glm::dvec2 slopes_{0.0};
};

using Kernel = glm::dvec3 (*)(const Input&) noexcept;

/**
 * @brief Raises the surface along the shared sculpt plane normal.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Draw(const Input& input) noexcept;

/**
 * @brief Expands the surface along each corner's local normal.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Inflate(const Input& input) noexcept;

/**
 * @brief Moves a frozen stroke footprint using the absolute drag vector.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Grab(const Input& input) noexcept;

/**
 * @brief Applies a simultaneous one-ring Laplacian relaxation step.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Smooth(const Input& input) noexcept;

/**
 * @brief Reduces signed height relative to the weighted local surface plane.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Flatten(const Input& input) noexcept;

/**
 * @brief Contracts only the tangential part of the vector to the hit.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Pinch(const Input& input) noexcept;

/**
 * @brief Combines tangential pinching with a narrower signed groove.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Crease(const Input& input) noexcept;

/**
 * @brief Accumulates material toward an offset plane without moving existing peaks.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Clay(const Input& input) noexcept;

/**
 * @brief Raises valleys toward the plane and trims peaks when inverted.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Fill(const Input& input) noexcept;

/**
 * @brief Trims peaks toward the plane and fills valleys when inverted.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
[[nodiscard]] glm::dvec3 Scrape(const Input& input) noexcept;

/**
 * @brief Evaluates directional edits and rotational handles.
 * @param input Measurements for the current mirror copy.
 * @return Displacement in the original brush frame.
 */
[[nodiscard]] glm::dvec3 Transform(const Input& input) noexcept;

/**
 * @brief Evaluates relief, planar trimming and local buildup variants.
 * @param input Measurements for the current mirror copy.
 * @return Displacement in the original brush frame.
 */
[[nodiscard]] glm::dvec3 Relief(const Input& input) noexcept;

/**
 * @brief Evaluates external forces for cloth relaxation.
 * @param input Measurements for the current mirror copy.
 * @return Unconstrained displacement.
 */
[[nodiscard]] glm::dvec3 ClothForce(const Input& input) noexcept;

}

#endif
