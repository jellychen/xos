/**
 * @file subdivision.h
 * @brief Subdivision.
 */

#ifndef TS_SUBDIVISION_SUBDIVISION_H
#define TS_SUBDIVISION_SUBDIVISION_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "mem-number.h"
#include "mem-position-v3-f32.h"
#include "subdivision-channels.h"

namespace XOS::TS::Parallel {

/**
 * @brief Subdivision for surface subdivision.
 */
class Subdivision : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the subdivision with its default state.
     */
    Subdivision() = default;

    /**
     * @brief Desc for surface subdivision.
     */
    struct Desc {
        /**
         * @brief Number of vertices.
         */
        unsigned int nverts_ = 0;

        /**
         * @brief Number of faces.
         */
        unsigned int nfaces_ = 0;

        /**
         * @brief Pointer to the verts.
         */
        float* verts_ = nullptr;

        /**
         * @brief Number of vertices per control face.
         */
        unsigned int* vertes_pre_face_ = nullptr;

        /**
         * @brief Vertex indices grouped by control polygon.
         */
        unsigned int* vert_indices_ = nullptr;

        /**
         * @brief Whether independent work may run concurrently.
         */
        bool use_threads_ = false;

        /**
         * @brief Optional vertex and corner UVs borrowed during CheckAndExec.
         */
        SubdivisionUV uv_{};
    };

    /**
     * @brief Validates the subdivision invariants.
     * @param desc Geometry buffers and associated counts.
     * @return True if the requested invariants hold.
     */
    bool Check(const Desc& desc) const;

    /**
     * @brief Refines a control cage and replaces the output buffers only after success.
     * @param desc Geometry buffers and associated counts.
     * @param level Refinement or hierarchy level.
     * @return True for a successful refinement of an oriented manifold control mesh.
     */
    bool CheckAndExec(const Desc& desc, int level = 1);

    /**
     * @brief Number of vertices.
     */
    unsigned int nverts_ = 0;

    /**
     * @brief Number of faces.
     */
    unsigned int nfaces_ = 0;

    /**
     * @brief Verts.
     */
    MemPositionV3F32 verts_;

    /**
     * @brief Number of vertices per control face.
     */
    MemNumber<uint32_t> vertes_pre_face_;

    /**
     * @brief Vertex indices grouped by control polygon.
     */
    MemNumber<uint32_t> vert_indices_;

    /**
     * @brief Texture samples aligned with verts_ and vert_indices_ after success.
     */
    SubdivisionChannels uv_;
};

}

#endif
