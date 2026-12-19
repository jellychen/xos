/**
 * @file op-ringcut.cc
 * @brief Splits opposite edges of even-sided face strips in a private COW version.
 */

#include "op.h"

#include "op-ringcut-context.h"
#include "surface/algorithms/edge-parameter.h"

#include <cmath>
#include <numeric>

namespace XOS::TS::Surface::EdgeOps {
namespace {

/**
 * @brief Walks the two directions of the strip, joining the starting cut when the ring closes.
 * @param mesh Writable candidate with manifold connectivity.
 * @param edge Selected input edge.
 * @param split Inserts a midpoint and optionally records its oriented rail.
 * @return Initial halfedge on success, preserving the original slot order.
 */
Halfedge SplitStrip(Mesh& mesh, Edge edge, const auto& split) {
    const auto start    = mesh.GetHalfedge(edge, 0);
    const auto canSplit = [&](Halfedge h) {
        return !mesh.IsBoundary(h) && mesh.Valence(mesh.GetFace(h)) % 2 == 0;
    };
    auto first = start;
    if (!canSplit(first)) {
        first = mesh.OppositeHalfedge(start);
        if (!canSplit(first)) {
            return {};
        }
    }
    split(first, false);
    const auto second       = mesh.OppositeHalfedge(mesh.NextHalfedge(first));
    const auto initialFaces = mesh.FacesCount();
    for (const auto seed : {first, second}) {
        auto current = seed;
        while (!mesh.IsBoundary(current)) {
            const auto face = mesh.GetFace(current);
            /*
             * A quad with one split now has five sides. Compare the two local
             * walks before using the general polygon count.
             */
            const auto candidate = mesh.PrevHalfedge(mesh.PrevHalfedge(current));
            const bool quad      = mesh.NextNHalfedge(current, 3) == candidate;
            const auto count     = quad ? 5 : mesh.Valence(face);
            if (seed == first && face == mesh.GetFace(second)) {
                if (count < 4 || count % 2 != 0) {
                    return {};
                }
                /*
                 * Only the closing chord joins two existing splits. Two faces can
                 * share more than one side, so exclude a parallel closing edge.
                 */
                const auto opposite = mesh.NextNHalfedge(current, count / 2);
                if (mesh.FindHalfedge(mesh.ToVertex(opposite), mesh.ToVertex(current)).IsValid()) {
                    return {};
                }
                mesh.InsertEdge(opposite, current);
                return start;
            }

            /*
             * The incoming edge already added one side. An even count now
             * means the original face was odd and ends this strip.
             */
            if (count % 2 == 0) {
                break;
            }
            if (mesh.FacesCount() - initialFaces >= initialFaces) {
                return {};
            }
            const auto opposite = quad ? candidate : mesh.NextNHalfedge(current, count / 2 + 1);
            split(opposite, seed == first);
            const auto next = mesh.OppositeHalfedge(mesh.NextHalfedge(opposite));
            mesh.InsertEdge(opposite, current);
            current = next;
        }
    }
    return mesh.FacesCount() > initialFaces ? start : Halfedge();
}
}

/**
 * @brief Creates a midpoint ring and initializes an optional interactive preview.
 * @param edge Edge identifying the starting face pair.
 * @param context Preview bound to this same mesh.
 * @return A live starting side or an invalid handle if no safe cut exists.
 */
Halfedge OP::RingCut(const Edge edge, std::shared_ptr<OPRingcutContext> context) {
    if (!mesh_ || !mesh_->Available(edge) || (context && context->related_mesh_ != mesh_)) {
        return {};
    }

    /*
     * A strip can revisit a face. Connect the strip once and only install its
     * control records after the final chord has been accepted.
     */
    Mesh                work(*mesh_);
    Mesh::SplitChannels channels(work);
    OPRingcutContext    records(mesh_);
    const bool          attributes =
        context && (work.vprops_.PropertiesCount() > 3 || work.hprops_.PropertiesCount() > 1);
    const bool capture =
        context || work.HasFaceProperty("f:normal") || work.HasVertexProperty("v:normal");
    const auto split = [&](Halfedge side, bool reverse) {
        const auto from = work.FromVertex(side);
        const auto to   = work.ToVertex(side);
        const auto a    = work.GetPosition(from);
        const auto b    = work.GetPosition(to);
        Point      p;
        for (int axis = 0; axis < 3; ++axis) {
            p[axis] = std::midpoint(a[axis], b[axis]);
        }
        const auto vertex = work.AddVertex(p);
        /*
         * Project the rounded midpoint once, matching InsertVertex on short rails.
         * Mesh growth keeps column descriptors stable throughout the strip.
         */
        const auto t     = Surface::Detail::EdgeParameter(ToGLM(a), ToGLM(b), ToGLM(p));
        const auto other = work.SplitSide(side, vertex, channels, t);
        if (!capture) {
            return;
        }
        records.vs_.push_back({vertex, ToGLM(a), ToGLM(b)});
        if (reverse) {
            records.reverse_end_ = records.vs_.size();
        }
        if (attributes) {
            records.attributes_.push_back({
                from,
                to,
                {    work.PrevHalfedge(side),  work.NextHalfedge(side),  side, {}},
                {work.OppositeHalfedge(side), work.PrevHalfedge(other), other, {}},
                t > .5
            });
        }
    };
    const auto result = SplitStrip(work, edge, split);
    if (!result.IsValid() || !records.normals_.Bind(work, records.vs_)) {
        return {};
    }
    records.normals_.Refresh(work);
    if (context) {
        for (auto& attr : records.attributes_) {
            const auto left  = work.NextHalfedge(attr.left_.middle_);
            const auto right = work.NextHalfedge(attr.right_.middle_);
            if (left != attr.left_.to_) {
                attr.left_.copy_ = work.OppositeHalfedge(left);
            }
            if (right != attr.right_.from_) {
                attr.right_.copy_ = work.OppositeHalfedge(right);
            }
        }
        context->normals_        = std::move(records.normals_);
        context->vs_             = std::move(records.vs_);
        context->attributes_     = std::move(records.attributes_);
        context->reverse_end_    = records.reverse_end_;
        context->vertex_slots_   = work.VerticesSize();
        context->percent_offset_ = .5f;
    }
    mesh_->SwapState(work);
    return result;
}

}
