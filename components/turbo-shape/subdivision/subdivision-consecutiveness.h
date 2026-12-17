/**
 * @file subdivision-consecutiveness.h
 * @brief Caches Catmull-Clark topology for repeated evaluation of edited vertex positions.
 */

#ifndef TS_SUBDIVISION_SUBDIVISION_CONSECUTIVENESS_H
#define TS_SUBDIVISION_SUBDIVISION_CONSECUTIVENESS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "mem-number.h"
#include "mem-position-v3-f32.h"
#include "refinement-level.h"
#include "subdivision.h"

namespace XOS::TS {
class Soup;
}

namespace XOS::TS::Parallel {

/**
 * @brief Owns a reusable control cage plan. BuildTopo installs connectivity and Exec updates
 * positions.
 */
class SubdivisionConsecutiveness : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the subdivision consecutiveness with its default state.
     */
    SubdivisionConsecutiveness() = default;

    /**
     * @brief Releases the resources held by this subdivision consecutiveness.
     */
    virtual ~SubdivisionConsecutiveness();

    /**
     * @brief Topo info for surface subdivision.
     */
    struct TopoInfo {
        /**
         * @brief Number of vertices.
         */
        unsigned int nverts_ = 0;

        /**
         * @brief Number of faces.
         */
        unsigned int nfaces_ = 0;

        /**
         * @brief Number of vertices per control face.
         */
        unsigned int* vertes_pre_face_ = nullptr;

        /**
         * @brief Vertex indices grouped by control polygon.
         */
        unsigned int* vert_indices_ = nullptr;

        /**
         * @brief Optional packed UVs evaluated once when the plan is built.
         */
        SubdivisionUV uv_{};

        /**
         * @brief Allow the UV passes to use the shared pool in a threaded build.
         */
        bool use_threads_ = true;
    };

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the level of the subdivision consecutiveness.
     * @return Level.
     */
    int Level() const;

    /**
     * @brief Checks whether a complete topology plan has been installed.
     * @return True if positions can be evaluated without rebuilding connectivity.
     */
    bool IsTopoBuilded() const;

    /**
     * @brief Installs a checked topology plan. A failed build leaves the previous plan usable.
     * @param soup Polygon soup borrowed for the operation.
     * @param level Refinement or hierarchy level.
     * @return True on success, false if the input or operation is invalid.
     */
    bool BuildTopo(const Soup* soup, int level = 1);

    /**
     * @brief Installs a checked topology plan. A failed build leaves the previous plan usable.
     * @param info Borrowed control face sizes and ordered corner indices.
     * @param level Refinement or hierarchy level.
     * @return True on success, false if the input or operation is invalid.
     */
    bool BuildTopo(const TopoInfo& info, int level = 1);

    /**
     * @brief Evaluates the prepared topology using the supplied positions.
     * @param verts Borrowed, tightly packed XYZ triples for the control vertices.
     * @param nverts Number of control vertices in the installed plan.
     * @return True if the requested operation succeeds.
     */
    bool Exec(const float* verts, uint32_t nverts);

    /**
     * @brief Replaces UVs without rebuilding the topology or changing the positions.
     * @param uv Optional packed vertex and face-corner controls. Empty clears both domains.
     * @param parallel Allow independent jobs in a threaded build.
     * @return False on missing topology or invalid data, retaining the last accepted charts.
     */
    [[nodiscard]] bool SetUV(const SubdivisionUV& uv, bool parallel = true);

private:

    friend class Subdivision;

    /**
     * @brief Evaluates the current representation at the requested input.
     * @param verts Borrowed, tightly packed XYZ triples for the control vertices.
     * @param nverts Number of control vertices in the installed plan.
     * @param parallel Allow independent ranges to use the configured worker pool.
     * @return True if the requested operation succeeds.
     */
    bool Evaluate(const float* verts, uint32_t nverts, bool parallel);

    /**
     * @brief Levels in storage order.
     */
    std::vector<Detail::RefinementLevel> levels_;

    /**
     * @brief Number of input entries.
     */
    unsigned input_count_ = 0;

    /**
     * @brief Current refinement level.
     */
    int level_ = 0;

    /**
     * @brief Scratch in storage order.
     */
    std::vector<PositionV3F32> scratch_;

public:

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
     * @brief Refined attributes retained across all position-only Exec calls.
     */
    SubdivisionChannels uv_;
};

}

#endif
