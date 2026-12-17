/**
 * @file helix.cc
 * @brief Helix for polygon soup.
 */

#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/math/angle.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "soup/embedded/shapes.h"

namespace XOS::TS {

/**
 * @brief Generates a helix polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param r0 Float used for this operation.
 * @param r1 Float used for this operation.
 * @param malposition Malposition.
 * @param nSubdivisions Number of refinement levels.
 * @param nSteps N steps.
 * @param angleStart Angle start.
 * @param angleEnd Angle end.
 */
void SoupShapes::Helix(
    Soup*  soup,
    float  r0,
    float  r1,
    float  malposition,
    size_t nSubdivisions,
    size_t nSteps,
    float  angleStart,
    float  angleEnd) {
    if (nullptr == soup || nSubdivisions < 3 || nSteps < 3 || r0 <= 0 || r1 <= 0) {
        return;
    }

    if (angleStart > angleEnd || XOS::TS::Base::Equal(angleStart, angleEnd)) {
        return;
    }

    SoupCreator creator;

    auto start     = angleStart;
    auto stepAngle = (angleEnd - angleStart) / nSubdivisions;
    for (int i = 0; i < nSubdivisions + 1; ++i) {
        float current = start + stepAngle * i;

        float     x  = std::cos(glm::radians(current)) * r0;
        float     y  = std::sin(glm::radians(current)) * r0;
        float     z  = -malposition / 2 + malposition / nSubdivisions * i;
        glm::vec3 p0 = {x, y, z};
        glm::vec3 n1 = glm::normalize(glm::vec3(-y, x, 0));
        glm::vec3 n2 = glm::normalize(glm::vec3(x, y, 0));

        float     step1 = 360.0f / nSteps;
        glm::mat4 r     = glm::rotate(glm::mat4(1.0), glm::radians(step1), n1);

        creator.AddVertex(p0 + n2 * r1);

        for (int j = 1; j < nSteps; ++j) {
            n2 = glm::vec3(r * glm::vec4(n2, 0.0f));
            creator.AddVertex(p0 + n2 * r1);
        }

        if (0 == i) {
            continue;
        }

        for (int m = 0; m < nSteps; ++m) {
            int n = (m + 1) % nSteps;

            uint32_t p0 = (i - 1) * nSteps + m;
            uint32_t p1 = (i - 1) * nSteps + n;
            uint32_t p2 = (i)*nSteps + m;
            uint32_t p3 = (i)*nSteps + n;

            creator.AddQuad(p0, p1, p3, p2);
        }
    }

    auto x0 = std::cos(glm::radians(angleStart)) * r0;
    auto y0 = std::sin(glm::radians(angleStart)) * r0;
    auto z0 = -malposition / 2;
    auto x1 = std::cos(glm::radians(angleEnd)) * r0;
    auto y1 = std::sin(glm::radians(angleEnd)) * r0;
    auto z1 = +malposition / 2;
    auto p0 = creator.AddVertex(x0, y0, z0);
    auto p1 = creator.AddVertex(x1, y1, z1);

    for (int m = 0; m < nSteps; ++m) {
        int n = (m + 1) % nSteps;
        creator.AddTriangle(p0, n, m);
    }

    for (int m = 0; m < nSteps; ++m) {
        int      n = (m + 1) % nSteps;
        uint32_t a = (nSubdivisions)*nSteps + m;
        uint32_t b = (nSubdivisions)*nSteps + n;
        creator.AddTriangle(p1, a, b);
    }

    creator.Build(soup);
}

}
