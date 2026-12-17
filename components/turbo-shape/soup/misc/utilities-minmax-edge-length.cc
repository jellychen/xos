/**
 * @file utilities-minmax-edge-length.cc
 * @brief Utilities minmax edge length for polygon soup.
 */

#include "utilities.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Finds both extremes of the edge length distribution.
 * @param soup Polygon soup borrowed for the operation.
 * @param minimumValue Minimum value.
 * @param maximumValue Maximum value.
 * @return True if the requested operation succeeds.
 */
bool SoupUtilities::MinMaxEdgeLength(const Soup* soup, float* minimumValue, float* maximumValue) {
    if (!soup || soup->Empty()) {
        return false;
    }

    if (minimumValue) {
        *minimumValue = 0;
    }
    if (maximumValue) {
        *maximumValue = 0;
    }
    float localMinimum = std::numeric_limits<float>::max();
    float localMaximum = std::numeric_limits<float>::min();

    const auto& vertices              = soup->Vertices();
    const auto& facesVerticesStart    = soup->FacesVerticesStart();
    const auto& facesVerticesCount    = soup->FacesVerticesCount();
    const auto& facesIndices          = soup->FacesIndices();
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();
    const auto  facesCount            = facesVerticesCount.Count();
    assert(facesCount > 0);

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];
        if (count >= 3) {
            if (hasFacesVerticesStart) {
                offset = facesVerticesStart[i];
            }

            for (size_t j = 0; j < count; ++j) {
                auto        a  = facesIndices[offset + j];
                auto        b  = facesIndices[offset + (j + 1) % count];
                const auto& pa = vertices[a];
                const auto& pb = vertices[b];
                auto        d  = glm::distance(pa, pb);
                localMinimum   = std::min(localMinimum, d);
                localMaximum   = std::max(localMaximum, d);
            }
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    if (minimumValue) {
        *minimumValue = localMinimum;
    }
    if (maximumValue) {
        *maximumValue = localMaximum;
    }

    return true;
}

}
