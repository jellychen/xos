/**
 * @file pyramid.cc
 * @brief Pyramid for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a pyramid polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param w Fourth component.
 * @param h Height or step length.
 * @param altitude Altitude.
 */
void SoupShapes::Pyramid(Soup* soup, float w, float h, float altitude) {
    if (nullptr == soup) {
        return;
    }

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    SoupCreator creator;
    auto        v0 = creator.AddVertex(0, 0, altitude);
    auto        v1 = creator.AddVertex(-hw, -hh, 0);
    auto        v2 = creator.AddVertex(hw, -hh, 0);
    auto        v3 = creator.AddVertex(hw, hh, 0);
    auto        v4 = creator.AddVertex(-hw, hh, 0);
    creator.AddQuad(v4, v3, v2, v1);
    creator.AddTriangle(v0, v1, v2);
    creator.AddTriangle(v0, v2, v3);
    creator.AddTriangle(v0, v3, v4);
    creator.AddTriangle(v0, v4, v1);
    creator.Build(soup);
}

}
