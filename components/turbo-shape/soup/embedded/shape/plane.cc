/**
 * @file plane.cc
 * @brief Plane for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a plane polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param w Fourth component.
 * @param h Height or step length.
 */
void SoupShapes::Plane(Soup* soup, float w, float h) {
    if (nullptr == soup || w <= 0 || h <= 0) {
        return;
    }

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    SoupCreator creator;
    auto        v0 = creator.AddVertex(-hw, +hh, 0);
    auto        v1 = creator.AddVertex(-hw, -hh, 0);
    auto        v2 = creator.AddVertex(+hw, -hh, 0);
    auto        v3 = creator.AddVertex(+hw, +hh, 0);
    creator.AddQuad(v0, v1, v2, v3);
    creator.Build(soup);
}

}
