/**
 * @file utilities-center.cc
 * @brief Utilities center for polygon soup.
 */

#include "utilities.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Computes the center of the geometry.
 * @param soup Polygon soup borrowed for the operation.
 * @param p Vector in the active coordinate frame.
 * @param onlyOnFacesVertex Flag controlling only on faces vertex.
 * @return True if the requested operation succeeds.
 */
bool SoupUtilities::Center(const Soup* soup, glm::vec3* p, bool onlyOnFacesVertex) {
    if (!soup || soup->Empty() || nullptr == p) {
        return false;
    }

    glm::vec3 center = {0, 0, 0};

    const auto& vertices              = soup->Vertices();
    const auto& facesVerticesStart    = soup->FacesVerticesStart();
    const auto& facesVerticesCount    = soup->FacesVerticesCount();
    const auto& facesIndices          = soup->FacesIndices();
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();
    const auto  verticesCount         = vertices.Count();
    assert(verticesCount > 0);

    if (!onlyOnFacesVertex) {
        for (size_t i = 0; i < verticesCount; ++i) {
            center += vertices[i] * (1.0f / verticesCount);
        }
    } else {
        std::vector<bool> verticesMask;
        verticesMask.resize(verticesCount, false);

        size_t verticesCount = 0;

        size_t facesCount = facesVerticesCount.Count();
        assert(facesCount > 0);
        size_t offset = 0;
        for (size_t i = 0; i < facesCount; ++i) {
            auto count = facesVerticesCount[i];
            assert(count > 0);
            if (hasFacesVerticesStart) {
                offset = facesVerticesStart[i];
            }

            for (size_t j = 0; j < count; ++j) {
                auto index = facesIndices[offset + j];
                if (verticesMask[index]) {
                    continue;
                }
                verticesMask[index] = true;

                const auto& p = vertices[index];
                center        = (center * (float)verticesCount + p) / (float)(verticesCount + 1);
                verticesCount++;
            }

            if (!hasFacesVerticesStart) {
                offset += count;
            }
        }
    }

    *p = center;

    return true;
}

}
