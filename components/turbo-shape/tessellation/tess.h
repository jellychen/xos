/**
 * @file tess.h
 * @brief Tess for tessellation.
 */

#ifndef TS_TESSELLATION_TESS_H
#define TS_TESSELLATION_TESS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "tess-polygon-3d.h"

namespace XOS::TS {

/**
 * @brief Tess for polygon tessellation.
 */
class Tess final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the tess from the supplied parameters.
     * @param position Position in model coordinates or null when omitted.
     */
    Tess(const float* position = nullptr);

    /**
     * @brief Updates a vertex position in model coordinates.
     * @param position Position in model coordinates.
     */
    void SetPosition(const float* position);

    /**
     * @brief Reports the number of triangles.
     * @return Number of triangles in the active range.
     */
    unsigned int TrianglesCount() const;

    /**
     * @brief Retrieves the triangles of the tess.
     * @return Borrowed triangles reference, valid while the underlying storage is unchanged.
     */
    const std::vector<std::array<unsigned int, 3>>& Triangles() const;

    /**
     * @brief Triangulates the current polygon in its projected plane.
     * @param indices Ordered index buffer.
     * @param indicesCount Number of valid index entries.
     * @param mode Direct retains all input corners, including repeated and collinear ones.
     * @throws std::invalid_argument If positions or indices are missing or the ring is too short.
     */
    void Subdivision(
        const unsigned int* indices,
        size_t              indicesCount,
        TriangulationMode   mode = TriangulationMode::DIRECT);

private:

    /**
     * @brief Position in model coordinates.
     */
    const float* position_ = nullptr;

    /**
     * @brief Triangle data in traversal order.
     */
    std::vector<std::array<unsigned int, 3>> triangles_;

    /**
     * @brief Tess polygon 3D.
     */
    TessPolygon3D tess_polygon_3d_;
};

}

#endif
