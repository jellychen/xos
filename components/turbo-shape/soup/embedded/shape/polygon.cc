/**
 * @file polygon.cc
 * @brief Polygon for polygon soup.
 */

#include "base/math/constants.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a polygon polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param r Radius in model units.
 * @param segmentsCount Number of segments along the generated profile.
 */
void SoupShapes::Polygon(Soup* soup, float r, size_t segmentsCount) {
    if (nullptr == soup || r <= 0 || segmentsCount < 3) {
        return;
    }

    SoupCreator           creator;
    const auto            step = XOS::TS::Math::kTwoPiFloat / segmentsCount;
    std::vector<uint32_t> vertices;
    vertices.reserve(segmentsCount);

    for (size_t i = 0; i < segmentsCount; ++i) {
        const auto t = i * step;
        const auto x = r * std::cosf(t);
        const auto y = r * std::sinf(t);
        const auto v = creator.AddVertex(x, y, 0);
        vertices.emplace_back(v);
    }

    if (3 == segmentsCount) {
        creator.AddTriangle(vertices[0], vertices[1], vertices[2]);
    } else if (4 == segmentsCount) {
        creator.AddQuad(vertices[0], vertices[1], vertices[2], vertices[3]);
    } else {
        const auto center = creator.AddVertex(0, 0, 0);

        for (size_t i = 0; i < segmentsCount; ++i) {
            size_t j = (i + 1) % segmentsCount;
            creator.AddTriangle(vertices[i], vertices[j], center);
        }
    }

    creator.Build(soup);
}

}
