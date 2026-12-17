/**
 * @file sphere.cc
 * @brief Sphere for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a sphere polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param radius Radius in model units.
 * @param nSlices Number of angular intervals.
 * @param nStacks Number of intervals along the polar direction.
 */
void SoupShapes::Sphere(Soup* soup, float radius, size_t nSlices, size_t nStacks) {
    if (!soup || radius <= 0 || nSlices < 3 || nStacks < 2) {
        return;
    }

    SoupCreator creator;

    auto v0 = creator.AddVertex(0, 0, +radius);

    /*
     * Generate vertices per stack / slice.
     */
    for (size_t i = 0; i < nStacks - 1; i++) {
        auto phi = M_PI * double(i + 1) / double(nStacks);
        for (size_t j = 0; j < nSlices; ++j) {
            auto theta = 2.0 * M_PI * double(j) / double(nSlices);
            auto x     = radius * std::sin(phi) * std::cos(theta);
            auto z     = radius * std::cos(phi);
            auto y     = radius * std::sin(phi) * std::sin(theta);
            creator.AddVertex(x, y, z);
        }
    }

    auto v1 = creator.AddVertex(0, 0, -radius);

    /*
     * Add top / bottom triangles.
     */
    size_t i0, i1;
    for (size_t i = 0; i < nSlices; ++i) {
        i0 = i + 1;
        i1 = (i + 1) % nSlices + 1;
        creator.AddTriangle(v0, i0, i1);

        i0 = i + nSlices * (nStacks - 2) + 1;
        i1 = (i + 1) % nSlices + nSlices * (nStacks - 2) + 1;
        creator.AddTriangle(v1, i1, i0);
    }

    /*
     * Add quads per stack / slice.
     */
    size_t i2, i3;
    for (size_t j = 0; j < nStacks - 2; ++j) {
        size_t idx0 = j * nSlices + 1;
        size_t idx1 = (j + 1) * nSlices + 1;
        for (size_t i = 0; i < nSlices; ++i) {
            i0 = idx0 + i;
            i1 = idx0 + (i + 1) % nSlices;
            i2 = idx1 + (i + 1) % nSlices;
            i3 = idx1 + i;
            creator.AddQuad(i3, i2, i1, i0);
        }
    }

    creator.Build(soup);
}

}
