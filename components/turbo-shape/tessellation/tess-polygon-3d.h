/**
 * @file tess-polygon-3d.h
 * @brief Tess polygon 3d for tessellation.
 */

#ifndef TS_TESSELLATION_TESS_POLYGON_3D_H
#define TS_TESSELLATION_TESS_POLYGON_3D_H

#include "ear-clipper.h"
#include "direct-triangles.h"
#include "triangulation-mode.h"
#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"

namespace XOS::TS {

/**
 * @brief Tess polygon3D for polygon tessellation.
 */
class TessPolygon3D final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the tess polygon3D from the supplied parameters.
     * @param position Position in model coordinates or null when omitted.
     */
    TessPolygon3D(const float* position = nullptr);

    /**
     * @brief Updates a vertex position in model coordinates.
     * @param position Position in model coordinates.
     */
    void SetPosition(const float* position);

    /**
     * @brief Triangulates the current polygon in its projected plane.
     * @param indices Ordered index buffer.
     * @param indicesCount Number of valid index entries.
     * @param triangles Triangles in input order.
     * @param mode Direct emits a complete stream even on folded or collapsed input.
     */
    void Subdivision(
        const unsigned int*                       indices,
        size_t                                    indicesCount,
        std::vector<std::array<unsigned int, 3>>& triangles,
        TriangulationMode                         mode = TriangulationMode::DIRECT);

private:

    /**
     * @brief Computes the position result for polygon tessellation.
     * @param index Zero-based element index.
     * @return Position.
     */
    glm::vec3 Position(size_t index) const {
        auto a = index * 3;
        auto b = a + 1;
        auto c = b + 1;
        return glm::vec3(position_[a], position_[b], position_[c]);
    }

    /**
     * @brief Polygon in storage order.
     */
    std::vector<glm::vec2> polygon_;

    /**
     * @brief Clipper.
     */
    XOS::TS::Detail::EarClipper clipper_;

    /**
     * @brief Direct path emitting indices from local corner slots.
     */
    Detail::DirectTriangles direct_;

    /**
     * @brief Position in model coordinates.
     */
    const float* position_ = nullptr;
};

}

#endif
