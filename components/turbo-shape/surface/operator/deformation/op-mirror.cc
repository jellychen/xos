/**
 * @file op-mirror.cc
 * @brief Reflects one coordinate while preserving COW snapshots and signed zeros.
 */

#include "op.h"

#include "base/parallel/parallel.h"
#include "surface/algorithms/normals.h"
#include "surface/property-pages.h"

#include <atomic>
#include <memory>
#include <utility>

namespace XOS::TS::Surface::DeformationOps {

namespace {

/**
 * @brief Reflects each live point in an independent position directory.
 * @param source Control surface whose element slots must survive the edit.
 * @return Working snapshot with exactly one component reflected.
 */
template <int Axis>
std::shared_ptr<Mesh> Reflect(const Mesh& source) {
    auto       result = source.MakeSnapshot();
    const bool dense  = source.VerticesSize() == source.VerticesCount();
    const auto points = result->GetVertexProperty<Point>("v:point");
    Surface::Detail::EditPropertyPages(
        points, source.VerticesSize(), 96, [&](size_t first, std::span<Point> page) {
            /*
             * A coordinate sign change is an exact isometry. Keep the sign of
             * zero in untouched slots, as a conditional point assignment would.
             */
            if (dense) {
                for (auto& point : page) {
                    auto& value = point[Axis];
                    value       = value == 0 ? value : -value;
                }
            } else {
                for (size_t i = 0; i < page.size(); ++i) {
                    if (!source.IsDeleted(Vertex(first + i)) && page[i][Axis] != 0) {
                        page[i][Axis] = -page[i][Axis];
                    }
                }
            }
        });
    return result;
}

}

/**
 * @brief Keeps the original corner samples attached to their vertices when reversing each ring.
 * @param candidate Private position edit with the original connectivity.
 * @return True after atomic publication of the checked reflection.
 */
bool OP::CommitReflection(Mesh& candidate) {
    if (!mesh_->SharesTopologyWith(candidate)) {
        return false;
    }

    /*
     * Reverse connectivity directly in private pages. Every source page
     * remains immutable while all vertex and face representatives are remapped.
     */
    const Mesh& source = *mesh_;
    const bool  dense  = !source.HasGarbage();
    const auto& from   = source.hprops_.Arrays();
    auto&       to     = candidate.hprops_.Arrays();
    const auto  slots  = source.HalfedgesSize();
    auto corners = from.size() > 1 ? std::make_unique_for_overwrite<size_t[]>(slots) : nullptr;

    /*
     * Keep boundary representatives on the rim. Vertex and face columns
     * read the original rings while editing independent destination pages.
     */
    std::atomic<bool> isolated{false};
    const auto        vertices = [&] {
        Surface::Detail::EditPropertyPages(
            candidate.vconn_, source.VerticesSize(), 24, [&](size_t first, auto page) {
                for (size_t i = 0; i < page.size(); ++i) {
                    if (!dense && source.IsDeleted(Vertex(first + i))) {
                        continue;
                    }
                    auto& h = page[i].halfedge_;
                    if (!h.IsValid()) {
                        isolated.store(true, std::memory_order_relaxed);
                        return;
                    }
                    h = source.PrevHalfedge(h);
                }
            });
    };
    const auto faces = [&] {
        Surface::Detail::EditPropertyPages(
            candidate.fconn_, source.FacesSize(), 24, [&](size_t first, auto page) {
                for (size_t i = 0; i < page.size(); ++i) {
                    if (dense || !source.IsDeleted(Face(first + i))) {
                        auto& h = page[i].halfedge_;
                        h       = source.NextHalfedge(h);
                    }
                }
            });
    };
    /*
     * On large meshes both jobs can read the source rings while the
     * calling thread reverses its own halfedge pages. All three columns
     * have separate COW directories. Join before accessing any normal.
     */
    constexpr size_t kParallelSlots = 65536;
    Base::TaskGroup  work;
    if (slots >= kParallelSlots && Base::Concurrency() > 2) {
        work.Run(vertices);
        work.Run(faces);
    } else {
        vertices();
        faces();
    }

    /*
     * The two directions of an edge always occupy consecutive slots in
     * the same page. Exchange endpoints in place and record the old
     * predecessor for all corner attributes in the same traversal.
     */
    static_assert(kSegmentCellSize % 2 == 0);
    Surface::Detail::EditPropertyPages(candidate.hconn_, slots, 24, [&](size_t first, auto page) {
        for (size_t i = 0; i < page.size(); i += 2) {
            if (!dense && source.IsDeleted(Halfedge(first + i))) {
                if (corners) {
                    corners[first + i] = corners[first + i + 1] = SIZE_MAX;
                }
                continue;
            }
            std::swap(page[i].vertex_, page[i + 1].vertex_);
            for (size_t j = i; j < i + 2; ++j) {
                auto& h = page[j];
                if (corners) {
                    corners[first + j] = h.prev_halfedge_.Index();
                }
                std::swap(h.next_halfedge_, h.prev_halfedge_);
            }
        }
    });
    for (size_t i = 0; i < from.size(); ++i) {
        if (from[i]->Name() != "h:connectivity" &&
            !to[i]->CopyMapped(*from[i], {corners.get(), slots})) {
            return false;
        }
    }

    work.Wait();
    if (isolated.load(std::memory_order_relaxed)) {
        return false;
    }

    /*
     * Reversal exchanges predecessor and successor on every ring, including
     * the rim. It preserves the opposite pairs and vertex fans by construction.
     */
    if (!RefreshEditNormals(candidate)) {
        return false;
    }
    *mesh_ = candidate;
    return true;
}

/**
 * @brief Reflects the surface about the YZ plane.
 * @return True if the reoriented surface was published.
 */
bool OP::MirrorX() {
    return mesh_ && CommitReflection(*Reflect<0>(*mesh_));
}

/**
 * @brief Reflects the surface about the XZ plane.
 * @return True if the reoriented surface was published.
 */
bool OP::MirrorY() {
    return mesh_ && CommitReflection(*Reflect<1>(*mesh_));
}

/**
 * @brief Reflects the surface about the XY plane.
 * @return True if the reoriented surface was published.
 */
bool OP::MirrorZ() {
    return mesh_ && CommitReflection(*Reflect<2>(*mesh_));
}

}
