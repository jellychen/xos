/**
 * @file circle.cc
 * @brief Circle for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a circle polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param r Radius in model units.
 * @param nSubdivisions Number of refinement levels.
 */
void SoupShapes::Circle(Soup* soup, float r, size_t nSubdivisions) {
    if (nullptr == soup || r <= 0 || nSubdivisions < 3) {
        return;
    }

    SoupCreator creator;

    for (size_t i = 0; i < nSubdivisions; i++) {
        auto ratio = static_cast<float>(i) / (nSubdivisions);
        auto angle = ratio * (M_PI * 2.0);
        auto x     = std::cos(angle) * r;
        auto y     = std::sin(angle) * r;
        creator.AddVertex(x, y, 0);
    }

    auto v0 = creator.AddVertex(0, 0, 0);

    for (size_t i = 0; i < nSubdivisions; i++) {
        auto j = (i + 1) % nSubdivisions;
        creator.AddTriangle(v0, i, j);
    }

    creator.Build(soup);
}

}
