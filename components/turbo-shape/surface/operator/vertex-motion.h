/**
 * @file vertex-motion.h
 * @brief Batches coordinate writes while preserving every incidence record.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_MOTION_H
#define TS_SURFACE_OPERATOR_VERTEX_MOTION_H

#include "surface/mesh.h"

#include <array>
#include <cmath>
#include <span>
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
     * @brief Replays immutable drag controls directly into the current coordinate pages.
     * @param mesh Live mesh, borrowed only for this sample.
     * @param entries Controls in original selection order. Empty slots are skipped.
     * @param value Absolute parameter requested by the caller.
     * @param current Last accepted parameter, advanced only after successful publication.
     * @param evaluate Pure position function of a control and an absolute parameter.
     */
    template <class Entry, class Evaluate>
    static void MoveSelection(
        Mesh&                     mesh,
        const std::vector<Entry>& entries,
        float                     value,
        float&                    current,
        const Evaluate&           evaluate) {
        if (!std::isfinite(value) || entries.empty() || Base::Equal(current, value)) {
            return;
        }
        if (entries.size() == 1) {
            const auto& item = entries.front();
            if (MoveOne(mesh, item.vertex_, evaluate(item, current), evaluate(item, value))) {
                current = value;
            }
            return;
        }

        /*
         * Check captured positions before touching shared storage. The common
         * single-page drag needs only one writable lookup for the entire selection.
         */
        size_t page = 0;
        bool   live = false, changed = false, multiple = false;
        for (const auto& item : entries) {
            const auto v = item.vertex_;
            if (!v.IsValid()) {
                continue;
            }
            const auto expected = evaluate(item, current);
            const auto target   = evaluate(item, value);
            if (!mesh.IsValid(v) || (mesh.deleted_vertices_ && mesh.IsDeleted(v)) ||
                ToGLM(mesh.vpoint_[v]) != expected || !std::isfinite(target.x) ||
                !std::isfinite(target.y) || !std::isfinite(target.z)) {
                return;
            }
            const size_t slot = v.Index() / kSegmentCellSize;
            multiple |= live && page != slot;
            page = slot;
            live = true;
            changed |= target != expected;
        }
        if (!live) {
            return;
        }
        if (changed && !multiple) {
            auto* points = &mesh.vpoint_(Vertex(page * kSegmentCellSize));
            for (const auto& item : entries) {
                if (item.vertex_.IsValid()) {
                    const auto p                                    = evaluate(item, value);
                    points[item.vertex_.Index() % kSegmentCellSize] = Point(p.x, p.y, p.z);
                }
            }
        } else if (changed) {
            /*
             * Resolve allocations before the first coordinate assignment. Repeated
             * handles retain the last target even across disjoint page visits.
             */
            size_t previous = mesh.VerticesSize();
            for (const auto& item : entries) {
                const auto   v    = item.vertex_;
                const size_t slot = v.Index() / kSegmentCellSize;
                if (v.IsValid() && slot != previous &&
                    evaluate(item, current) != evaluate(item, value)) {
                    static_cast<void>(mesh.vpoint_(v));
                    previous = slot;
                }
            }
            for (const auto& item : entries) {
                if (item.vertex_.IsValid()) {
                    const auto p = evaluate(item, value);
                    mesh.vpoint_.Set(item.vertex_, Point(p.x, p.y, p.z));
                }
            }
        }
        current = value;
    }

    /**
     * @brief Starts one synchronous motion plan.
     * @param source Live manifold, borrowed until Apply returns.
     */
    explicit VertexMotion(Mesh& source);

    /**
     * @brief Reserves at most one spill buffer for a known selection.
     * @param count Upper bound on the number of requested targets.
     */
    void Reserve(size_t count);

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

    using Change = std::pair<Vertex, Point>;

    /**
     * @brief Borrowed surface and inline targets for common polygon sizes.
     */
    Mesh&                 source_;
    std::array<Change, 8> local_;
    size_t                used_ = 0;

    /**
     * @brief Additional targets in input order for larger selections.
     */
    std::vector<Change> overflow_;

    /**
     * @brief Invalid handles and nonfinite inputs invalidate the entire request.
     */
    bool valid_ = true;
};

}

#endif
