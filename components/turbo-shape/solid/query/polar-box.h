/**
 * @file polar-box.h
 * @brief Bounds the field of regular Bezier patch normals.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_POLAR_BOX_H
#define TS_SOLID_QUERY_POLAR_BOX_H

#include "solid/surface/tensor.h"

#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Angular rectangle in an orthonormal frame with the first normal as pole.
 */
class PolarBox {
public:

    /**
     * @brief Compares local and inherited orientations using their spherical areas.
     * @param net Bezier tensor.
     * @param points Cartesian control points with U varying fastest.
     * @param parent Optional bounding frame of the parent.
     * @return Angular bound, unbounded when no separating hemisphere exists.
     */
    [[nodiscard]] static PolarBox
    Build(const Tensor& net, std::span<const glm::dvec3> points, const PolarBox* parent) noexcept;

    /**
     * @brief Tests whether a line can be perpendicular to a contained normal.
     * @param direction Unit line direction.
     * @return True if additional intersection candidates must be considered.
     */
    [[nodiscard]] bool HasPerpendicular(glm::dvec3 direction) const noexcept;

private:

    enum class State {
        EMPTY,
        POINT,
        PROJECTED,
        ARC,
        REGION,
        UNBOUNDED
    };

    /**
     * @brief Expands the angular rectangle in traversal order.
     * @param normal Candidate normal.
     * @param reference Optional inherited third axis.
     */
    void Add(glm::dvec3 normal, const glm::dvec3* reference) noexcept;

    /**
     * @brief Measures the solid angle of the bounded region.
     * @return Spherical area in steradians.
     */
    [[nodiscard]] double Area() const noexcept;

    /**
     * @brief Evaluates one boundary vector.
     * @param angles Pair of polar angles.
     * @return Unit direction.
     */
    [[nodiscard]] glm::dvec3 Vector(glm::dvec2 angles) const noexcept;

    glm::dvec3 x_{}, y_{}, z_{};
    glm::dvec2 low_{}, high_{};
    State      state_ = State::EMPTY;
};

}

#endif
