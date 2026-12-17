/**
 * @file solid-model.h
 * @brief Solid model for halfedge mesh.
 */

#ifndef TS_SURFACE_EMBEDDED_SOLID_MODEL_H
#define TS_SURFACE_EMBEDDED_SOLID_MODEL_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Solid model for halfedge connectivity.
 */
class SolidModel final {
public:

    /**
     * @brief Decl for halfedge connectivity.
     */
    struct Decl {
        /**
         * @brief Packed XYZ triples in vertex order.
         */
        const float* vb_;

        /**
         * @brief Number of vb entries.
         */
        size_t vb_count_ = 0;

        /**
         * @brief Vertex indices in polygon order.
         */
        const uint32_t* fb_;

        /**
         * @brief Number of fb entries.
         */
        size_t fb_count_ = 0;

        /**
         * @brief Number of corners per polygon.
         */
        const uint8_t* fv_;

        /**
         * @brief Number of fv entries.
         */
        size_t fv_count_ = 0;
    };

    /**
     * @brief Builds the solid model from the current inputs.
     * @param decl Decl.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Mesh> Build(const Decl& decl);
};

}

#endif
