/**
 * @file tetrahedron.cc
 * @brief Tetrahedron for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a tetrahedron polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param radius Radius in model units.
 */
void SoupShapes::Tetrahedron(Soup* soup, float radius) {
    if (!soup || radius <= 0) {
        return;
    }

    float a = 1.0f / 3.0f * radius;
    float b = sqrt(8.0f / 9.0f) * radius;
    float c = sqrt(2.0f / 9.0f) * radius;
    float d = sqrt(2.0f / 3.0f) * radius;

    SoupCreator creator;
    auto        v0 = creator.AddVertex(0, 0, radius);
    auto        v1 = creator.AddVertex(-c, d, -a);
    auto        v2 = creator.AddVertex(-c, -d, -a);
    auto        v3 = creator.AddVertex(b, 0, -a);
    creator.AddTriangle(v0, v1, v2);
    creator.AddTriangle(v0, v2, v3);
    creator.AddTriangle(v0, v3, v1);
    creator.AddTriangle(v3, v2, v1);
    creator.Build(soup);
}

}
