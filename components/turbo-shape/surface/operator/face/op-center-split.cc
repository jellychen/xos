/**
 * @file op-center-split.cc
 * @brief Op center split for halfedge mesh.
 */

#include "op.h"

#include "op-center-split-context.h"
#include "surface/algorithms/face-ring.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/texture-layers.h"
#include "surface/scoped-recycler.h"

namespace XOS::TS::Surface::FaceOps {
namespace {

/**
 * @brief Interpolates each chart on its own polygon, including both sides of every new spoke.
 * @tparam T Coordinate or color type.
 * @param source Original face cycles.
 * @param work Split mesh, with one inward spoke after each original side.
 * @param face Optional single polygon.
 * @param name Vertex property name.
 * @return False for an incompatible authored field.
 */
template <class T>
bool Interpolate(const Mesh& source, Mesh& work, const Face* face, std::string name) {
    auto vertices = work.GetVertexProperty<T>(name);
    if (!vertices && work.HasVertexProperty(name)) {
        return false;
    }
    name.front() = 'h';
    auto corners = work.GetHalfedgeProperty<T>(name);
    if (!corners && work.HasHalfedgeProperty(name)) {
        return false;
    }
    const auto apply = [&](Face f) {
        T        vertex(0), corner(0);
        unsigned count = 0;
        for (auto h : source.Halfedges(f)) {
            if (vertices) {
                vertex += vertices[source.ToVertex(h)];
            }
            if (corners) {
                corner += corners[h];
                corners.Set(work.OppositeHalfedge(work.NextHalfedge(h)), corners[h]);
            }
            ++count;
        }
        if (vertices) {
            const auto center = work.ToVertex(work.NextHalfedge(source.GetHalfedge(f)));
            vertices.Set(center, vertex / float(count));
        }
        if (corners) {
            const auto mean = corner / float(count);
            for (auto h : source.Halfedges(f)) {
                corners.Set(work.NextHalfedge(h), mean);
            }
        }
    };
    if (face) {
        apply(*face);
    } else {
        for (auto f : source.Faces()) {
            apply(f);
        }
    }
    return true;
}

}

/**
 * @brief Splits every original face exactly once.
 * @param context Optional owner of the new centers.
 * @return False leaves the entire input and session unchanged.
 */
bool OP::CenterSplit(std::shared_ptr<OPCenterSplitContext> context) {
    return SplitCenters(nullptr, context.get());
}

/**
 * @brief Creates a triangle fan around the mean of the face vertices.
 * @param face Selected source face.
 * @param context Optional owner of the new center.
 * @return True only for a valid committed fan.
 */
bool OP::CenterSplit(const Face face, std::shared_ptr<OPCenterSplitContext>& context) {
    return SplitCenters(&face, context.get());
}

/**
 * @brief Keeps the original face range and session intact until all fans pass inspection.
 * @param face Selected polygon or null for all original polygons.
 * @param context Live drag session, or null to finish immediately.
 * @return True on an atomic commit.
 */
bool OP::SplitCenters(const Face* face, OPCenterSplitContext* context) {
    if (!mesh_ || !mesh_->FacesCount() || (face && !mesh_->Available(*face)) ||
        (context && (context->related_mesh_ != mesh_ || !context->HasCenters()))) {
        return false;
    }

    const Surface::Detail::ScopedRecycler scope;
    auto                                  work = mesh_->MakeSnapshot();
    std::vector<OPCenterSplitContext::V>  added;
    if (context) {
        added.reserve(face ? 1 : mesh_->FacesCount());
    }
    Vertex     center;
    const auto split = [&](Face f) {
        Point point(0, 0, 0);
        int   count = 0;
        if (face) {
            /*
             * A fan replaces exactly one wedge at each old corner. The spokes
             * form a closed link at the new center, leaving all other fans intact.
             */
            const auto collect = [&](Halfedge side) {
                const auto v = mesh_->ToVertex(side);
                point += mesh_->GetPosition(v);
                ++count;
                return mesh_->IsManifold(v);
            };
            if (!Surface::Detail::VisitFaceRing(*mesh_, f, collect)) {
                return false;
            }
        } else {
            for (auto v : mesh_->Vertices(f)) {
                point += mesh_->GetPosition(v);
                ++count;
            }
        }
        point /= count;

        if (context) {
            const auto start = ToGLM(point);
            const auto dir   = ToGLM(FaceNormal(*mesh_, f));
            if (context->offset_ != 0) {
                const auto p = start + context->offset_ * dir;
                point        = Point(p.x, p.y, p.z);
            }
            center = work->Split(f, point);
            added.push_back({center, start, dir});
        } else {
            center = work->Split(f, point);
        }
        return true;
    };
    if (face) {
        if (!split(*face)) {
            return false;
        }
    } else {
        for (auto f : mesh_->Faces()) {
            if (!split(f)) {
                return false;
            }
        }
    }

    bool valid = true;
    Surface::Detail::EachTextureLayer(*mesh_, [&](const std::string& name, auto sample) {
        valid = valid && Interpolate<decltype(sample)>(*mesh_, *work, face, name);
    });
    if (!valid ||
        ((mesh_->HasVertexProperty("v:topo:color") || mesh_->HasHalfedgeProperty("h:topo:color")) &&
         !Interpolate<glm::vec3>(*mesh_, *work, face, "v:topo:color")) ||
        (!face && !RefreshEditNormals(*work))) {
        return false;
    }

    /*
     * Every changed triangle in a single fan is incident to its center.
     * Reuse this exact dependency set for the first drag of a fresh context.
     */
    Surface::Detail::DragNormals normals;
    if (face) {
        const OPCenterSplitContext::V sample[]{
            {center, {}, {}}
        };
        if (!normals.Bind(*work, sample)) {
            return false;
        }
        normals.Refresh(*work);
    }

    if (context) {
        if (context->vs_.empty()) {
            context->vs_ = std::move(added);
        } else {
            context->vs_.insert(context->vs_.end(), added.begin(), added.end());
        }
        if (face && context->vs_.size() == 1) {
            context->normals_ = std::move(normals);
        } else {
            context->normals_.Bind(*work, context->vs_);
        }
    }
    mesh_->SwapState(*work);
    return true;
}

}
