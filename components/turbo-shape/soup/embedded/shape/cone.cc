/**
 * @file cone.cc
 * @brief Cone for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a cone polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param nSubdivisions Number of refinement levels.
 * @param radius Radius in model units.
 * @param h Height or step length.
 */
void SoupShapes::Cone(Soup* soup, size_t nSubdivisions, float radius, float h) {
    if (nullptr == soup) {
        return;
    }

    SoupCreator creator;

    for (size_t i = 0; i < nSubdivisions; i++) {
        auto ratio = static_cast<float>(i) / (nSubdivisions);
        auto r     = ratio * (M_PI * 2.0);
        auto x     = std::cos(r) * radius;
        auto y     = std::sin(r) * radius;
        creator.AddVertex(x, y, 0);
    }

    auto v0 = creator.AddVertex(0, 0, h);
    auto v1 = creator.AddVertex(0, 0, 0);

    for (size_t i = 0; i < nSubdivisions; i++) {
        auto n0 = i;
        auto n1 = (i + 1) % nSubdivisions;
        creator.AddTriangle(v0, n0, n1);
        creator.AddTriangle(v1, n1, n0);
    }

    creator.Build(soup);
}

}
