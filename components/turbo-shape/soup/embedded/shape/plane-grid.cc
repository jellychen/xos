/**
 * @file plane-grid.cc
 * @brief Plane grid for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a plane grid polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param w Fourth component.
 * @param h Height or step length.
 * @param hSegments H segments.
 * @param vSegments V segments.
 */
void SoupShapes::PlaneGrid(Soup* soup, float w, float h, size_t hSegments, size_t vSegments) {
    if (nullptr == soup || w <= 0 || h <= 0 || hSegments < 1 || vSegments < 1) {
        return;
    }

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    SoupCreator creator;

    const float step0 = w / vSegments;
    for (int i = 0; i < vSegments + 1; ++i) {
        creator.AddVertex(hw * -1 + step0 * i, hh, 0);
    }

    const float step1 = h / hSegments;
    for (int j = 1; j < hSegments + 1; ++j) {
        float y = hh - step1 * j;
        for (int i = 0; i < vSegments + 1; ++i) {
            creator.AddVertex(hw * -1 + step0 * i, y, 0);
        }

        for (int m = 0; m < vSegments; ++m) {
            int n = m + 1;

            int v0 = m + j * (vSegments + 1);
            int v1 = n + j * (vSegments + 1);
            int v2 = n + (j - 1) * (vSegments + 1);
            int v3 = m + (j - 1) * (vSegments + 1);
            creator.AddQuad(v0, v1, v2, v3);
        }
    }

    creator.Build(soup);
}

}
