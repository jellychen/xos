/**
 * @file cylinder.cc
 * @brief Cylinder for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a cylinder polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param nSubdivisions Number of refinement levels.
 * @param radius Radius in model units.
 * @param h Height or step length.
 */
void SoupShapes::Cylinder(Soup* soup, size_t nSubdivisions, float radius, float h) {
    if (nullptr == soup) {
        return;
    }

    auto hh = h * 0.5f;

    SoupCreator creator;

    auto v0 = creator.AddVertex(0, 0, +hh);
    auto v1 = creator.AddVertex(0, 0, -hh);

    /*
     * Upper rim in counterclockwise order.
     */
    std::vector<uint32_t> vertices0;

    /*
     * Lower rim.
     */
    std::vector<uint32_t> vertices1;
    vertices0.reserve(nSubdivisions);
    vertices1.reserve(nSubdivisions);
    for (size_t i = 0; i < nSubdivisions; i++) {
        auto ratio = static_cast<float>(i) / (nSubdivisions);
        auto r     = ratio * (M_PI * 2.0);
        auto x     = std::cos(r) * radius;
        auto y     = std::sin(r) * radius;
        vertices0.emplace_back(creator.AddVertex(x, y, +hh));
        vertices1.emplace_back(creator.AddVertex(x, y, -hh));
    }

    for (size_t i = 0; i < nSubdivisions; i++) {
        auto n0 = i;
        auto n1 = (i + 1) % nSubdivisions;
        auto i0 = vertices0[n0];
        auto i1 = vertices0[n1];
        auto i2 = vertices1[n0];
        auto i3 = vertices1[n1];
        creator.AddQuad(i0, i2, i3, i1);
        creator.AddTriangle(v0, i0, i1);
        creator.AddTriangle(v1, i3, i2);
    }

    creator.Build(soup);
}

}
