/**
 * @file face-split.h
 * @brief Shares checked modeling diagonals across repair, contact queries and attribute transfer.
 */

#ifndef TS_SOUP_DOCTOR_FACE_SPLIT_H
#define TS_SOUP_DOCTOR_FACE_SPLIT_H

#include "polygon.h"
#include "soup/tess/face-triangles.h"
#include "tessellation/tess-polygon-3d.h"

namespace XOS::TS::SoupDoctor {

namespace Detail {

/**
 * @brief Reusable scratch space for splitting a single ring at original 3D coordinates.
 */
class FaceSplit {
public:

    /**
     * @brief Emits the same triangles and winding as the checked Soup triangulator.
     * @param points Borrowed positions for this call.
     * @param ring Validated corner indices in source order.
     * @param output Replaced with triangle indices, empty on an unresolved outline.
     */
    void Split(std::span<const glm::vec3> points, std::span<const uint32_t> ring, Ring& output);

private:

    /**
     * @brief Projection validator and source winding.
     */
    XOS::TS::Detail::FaceTriangles validator_;

    /**
     * @brief Modeling clipper using the current position buffer.
     */
    TessPolygon3D clipper_;

    /**
     * @brief Projected decomposition prior to restoration of the original winding.
     */
    std::vector<std::array<unsigned, 3>> clipped_;
};

}

}

#endif
