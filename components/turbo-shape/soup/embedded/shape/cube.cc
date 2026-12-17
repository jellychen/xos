/**
 * @file cube.cc
 * @brief Cube for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Builds a box with the specified dimensions.
 * @param soup Polygon soup borrowed for the operation.
 * @param w Fourth component.
 * @param h Height or step length.
 * @param thickness Thickness.
 */
void SoupShapes::Cube(Soup* soup, float w, float h, float thickness) {
    if (nullptr == soup) {
        return;
    }

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float ht = thickness * 0.5f;

    SoupCreator creator;
    auto        v0 = creator.AddVertex(-hw, -hh, -ht);
    auto        v1 = creator.AddVertex(hw, -hh, -ht);
    auto        v2 = creator.AddVertex(hw, hh, -ht);
    auto        v3 = creator.AddVertex(-hw, hh, -ht);
    auto        v4 = creator.AddVertex(-hw, -hh, ht);
    auto        v5 = creator.AddVertex(hw, -hh, ht);
    auto        v6 = creator.AddVertex(hw, hh, ht);
    auto        v7 = creator.AddVertex(-hw, hh, ht);
    creator.AddQuad(v3, v2, v1, v0);
    creator.AddQuad(v2, v6, v5, v1);
    creator.AddQuad(v5, v6, v7, v4);
    creator.AddQuad(v0, v4, v7, v3);
    creator.AddQuad(v3, v7, v6, v2);
    creator.AddQuad(v1, v5, v4, v0);
    creator.Build(soup);
}

}
