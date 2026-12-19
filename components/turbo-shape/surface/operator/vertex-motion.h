/**
 * @file vertex-motion.h
 * @brief Batches coordinate writes while preserving every incidence record.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_MOTION_H
#define TS_SURFACE_OPERATOR_VERTEX_MOTION_H

#include "surface/mesh.h"

#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Schedules absolute vertex targets without changing any point or connectivity.
 * @details The caller owns history. Only position pages touched by the edit can detach.
 * Nonadjacent faces may intersect and can be diagnosed separately with Doctor.
 */
class VertexMotion final {
public:

    /**
     * @brief Writes one absolute point through the mesh COW column.
     * @param mesh Surface that owns the drag.
     * @param vertex Captured vertex handle.
     * @param expected Last accepted value of the edited point.
     * @param target New absolute position.
     * @return False for a stale handle or nonfinite position.
     */
    [[gnu::always_inline]] static inline bool
    MoveOne(Mesh& mesh, Vertex vertex, const glm::vec3& expected, const glm::vec3& target) {
        if (!mesh.IsValid(vertex) || (mesh.deleted_vertices_ && mesh.IsDeleted(vertex)) ||
            !std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z) ||
            ToGLM(mesh.vpoint_[vertex]) != expected) {
            return false;
        }
        if (expected != target) {
            mesh.vpoint_.Overwrite(vertex, Point(target.x, target.y, target.z));
        }
        return true;
    }

    /**
     * @brief Starts one synchronous motion plan.
     * @param source Live manifold, borrowed until Apply returns.
     */
    explicit VertexMotion(Mesh& source);

    /**
     * @brief Begins another frame while retaining selection scratch space.
     */
    void Reset();

    /**
     * @brief Requests an absolute position for a source vertex.
     * @param vertex Live source handle.
     * @param target Requested destination. Repeated handles replace the previous target.
     */
    void Set(Vertex vertex, const Point& target);

    /**
     * @brief Writes the prepared coordinates through the regular COW setters.
     * @return True if the frame was applied through the mesh position setters.
     */
    [[nodiscard]] bool Apply();

private:

    /**
     * @brief Borrowed surface and the absolute target for each distinct selected vertex.
     */
    Mesh&                                 source_;
    std::vector<std::pair<Vertex, Point>> changes_;

    /**
     * @brief Invalid handles and nonfinite inputs invalidate the entire request.
     */
    bool valid_ = true;
};

}

#endif
