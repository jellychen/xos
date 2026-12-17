/**
 * @file succinct-picker-edge.cc
 * @brief Succinct picker edge for polygon soup.
 */

#include "succinct-picker-edge.h"

#include "base/math/spatial/line.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the succinct picker edge from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup is invalid.
 */
SuccinctPickerEdge::SuccinctPickerEdge(Soup* soup) : soup_(soup), picker_(soup) {
    if (!soup) {
        throw std::invalid_argument("soup is invalid");
    }
}

/**
 * @brief Tests the current selection query against the supplied geometry.
 * @param ray Query ray in model coordinates.
 * @param edge Edge to process.
 * @return True if a matching element was found.
 */
bool SuccinctPickerEdge::Pick(const XOS::TS::Math3D::Ray& ray, SoupEdgeKey& edge) {
    if (!picker_.PickFace(ray, true) || picker_.face_ < 0) {
        return false;
    }

    const auto& vertices  = soup_->Vertices();
    const auto& indices   = soup_->FacesIndices();
    const auto& intersect = picker_.intersect_;
    const auto  offset    = picker_.face_indices_offset_;
    const auto  count     = picker_.face_indices_count_;

    float  distance = std::numeric_limits<float>::max();
    size_t va = 0, vb = 0;

    for (size_t i = 0; i < count; ++i) {
        size_t      j    = (i + 1) % count;
        size_t      a    = indices.At(i + offset);
        size_t      b    = indices.At(j + offset);
        const auto& v0   = vertices.At(a);
        const auto& v1   = vertices.At(b);
        const auto  line = XOS::TS::Math3D::Line(v0, v1);
        const auto  dist = line.Distance(intersect);
        if (dist < distance) {
            va       = a;
            vb       = b;
            distance = dist;
        }
    }

    if (std::numeric_limits<float>::max() == distance) {
        return false;
    }

    edge.Set((uint32_t)va, (uint32_t)vb, true);

    return true;
}

}
