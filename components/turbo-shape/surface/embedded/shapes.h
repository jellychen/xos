/**
 * @file shapes.h
 * @brief Shapes for halfedge mesh.
 */

#ifndef TS_SURFACE_EMBEDDED_SHAPES_H
#define TS_SURFACE_EMBEDDED_SHAPES_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Shapes for halfedge connectivity.
 */
class Shapes final {
public:

    /**
     * @brief Retrieves the tetrahedron of the shapes.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Tetrahedron();

    /**
     * @brief Retrieves the hexahedron of the shapes.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Hexahedron();

    /**
     * @brief Retrieves the octahedron of the shapes.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Octahedron();

    /**
     * @brief Retrieves the dodecahedron of the shapes.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Dodecahedron();

    /**
     * @brief Retrieves the icosahedron of the shapes.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Icosahedron();

    /**
     * @brief Generates the quad sphere geometry.
     * @param nSubdivisions Number of refinement levels.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> QuadSphere(size_t nSubdivisions = 3);

    /**
     * @brief Generates the UVsphere geometry.
     * @param center Center in model coordinates.
     * @param radius Radius in model units.
     * @param nSlices Number of angular intervals.
     * @param nStacks Number of intervals along the polar direction.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> UVSphere(
        const Point& center  = Point(0, 0, 0),
        Scalar       radius  = 1.0,
        size_t       nSlices = 15,
        size_t       nStacks = 15);

    /**
     * @brief Generates the plane geometry.
     * @param size Number of elements.
     * @param resolution Grid resolution.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Plane(float size = 1.0, size_t resolution = 4);

    /**
     * @brief Generates the cone geometry.
     * @param nSubdivisions Number of refinement levels.
     * @param radius Radius in model units.
     * @param height Height in model units.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh>
    Cone(size_t nSubdivisions = 30, Scalar radius = 1.0, Scalar height = 2.5);

    /**
     * @brief Generates the cylinder geometry.
     * @param nSubdivisions Number of refinement levels.
     * @param radius Radius in model units.
     * @param height Height in model units.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh>
    Cylinder(size_t nSubdivisions = 30, Scalar radius = 1.0, Scalar height = 2.5);

    /**
     * @brief Generates the torus geometry.
     * @param radialResolution Radial resolution.
     * @param tubularResolution Tubular resolution.
     * @param radius Radius in model units.
     * @param thickness Thickness.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Mesh> Torus(
        size_t radialResolution  = 20,
        size_t tubularResolution = 40,
        Scalar radius            = 1.0,
        Scalar thickness         = 0.4);
};

}

#endif
