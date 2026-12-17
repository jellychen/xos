/**
 * @file shapes.h
 * @brief Shapes for polygon soup.
 */

#ifndef TS_SOUP_EMBEDDED_SHAPES_H
#define TS_SOUP_EMBEDDED_SHAPES_H

#include "base/require.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup shapes for polygon soup.
 */
class SoupShapes final {
public:

    /**
     * @brief Generates the polygon geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param r Radius in model units.
     * @param segmentsCount Number of segments along the generated profile.
     */
    static void Polygon(Soup* soup, float r, size_t segmentsCount = 3);

    /**
     * @brief Generates the circle geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param r Radius in model units.
     * @param nSubdivisions Number of refinement levels.
     */
    static void Circle(Soup* soup, float r, size_t nSubdivisions);

    /**
     * @brief Generates the plane geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param w Fourth component.
     * @param h Height or step length.
     */
    static void Plane(Soup* soup, float w, float h);

    /**
     * @brief Generates the plane grid geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param w Fourth component.
     * @param h Height or step length.
     * @param hSegments H segments.
     * @param vSegments V segments.
     */
    static void PlaneGrid(Soup* soup, float w, float h, size_t hSegments, size_t vSegments);

    /**
     * @brief Generates the cone geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param nSubdivisions Number of refinement levels.
     * @param radius Radius in model units.
     * @param h Height or step length.
     */
    static void Cone(Soup* soup, size_t nSubdivisions, float radius, float h);

    /**
     * @brief Builds a box with the specified dimensions.
     * @param soup Polygon soup borrowed for the operation.
     * @param w Fourth component.
     * @param h Height or step length.
     * @param thickness Thickness.
     */
    static void Cube(Soup* soup, float w, float h, float thickness);

    /**
     * @brief Generates the cylinder geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param nSubdivisions Number of refinement levels.
     * @param radius Radius in model units.
     * @param h Height or step length.
     */
    static void Cylinder(Soup* soup, size_t nSubdivisions, float radius, float h);

    /**
     * @brief Generates the sphere geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param radius Radius in model units.
     * @param nSlices Number of angular intervals.
     * @param nStacks Number of intervals along the polar direction.
     */
    static void Sphere(Soup* soup, float radius, size_t nSlices, size_t nStacks);

    /**
     * @brief Generates the pyramid geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param w Fourth component.
     * @param h Height or step length.
     * @param altitude Altitude.
     */
    static void Pyramid(Soup* soup, float w, float h, float altitude);

    /**
     * @brief Generates the tetrahedron geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param radius Radius in model units.
     */
    static void Tetrahedron(Soup* soup, float radius);

    /**
     * @brief Generates the torus geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param r0 Float used for this operation.
     * @param r1 Float used for this operation.
     * @param nSubdivisions Number of refinement levels.
     * @param nSteps N steps.
     * @param angleStart Angle start.
     * @param angleEnd Angle end.
     */
    static void Torus(
        Soup*  soup,
        float  r0,
        float  r1,
        size_t nSubdivisions,
        size_t nSteps,
        float  angleStart,
        float  angleEnd);

    /**
     * @brief Generates the helix geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param r0 Float used for this operation.
     * @param r1 Float used for this operation.
     * @param malposition Malposition.
     * @param nSubdivisions Number of refinement levels.
     * @param nSteps N steps.
     * @param angleStart Angle start.
     * @param angleEnd Angle end.
     */
    static void Helix(
        Soup*  soup,
        float  r0,
        float  r1,
        float  malposition,
        size_t nSubdivisions,
        size_t nSteps,
        float  angleStart,
        float  angleEnd);

    /**
     * @brief Generates the susan geometry.
     * @param soup Polygon soup borrowed for the operation.
     */
    static void Susan(Soup* soup);
};

}

#endif
