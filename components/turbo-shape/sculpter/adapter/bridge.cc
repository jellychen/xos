/**
 * @file bridge.cc
 * @brief Pack editor rings once. Brush samples subsequently access contiguous arrays.
 */
#include "bridge.h"
#include "sculpter/stroke/batch.h"
#include <limits>
#include <stdexcept>

namespace XOS::TS::Sculpter::Detail {
namespace {

/**
 * @brief Convert the validated loop order without changing the winding or skipping rims.
 * @param mesh Manifold surface, optionally open with tombstones.
 * @return Immutable adjacency in stable vertex and polygon slots.
 */
std::shared_ptr<const Rings> Pack(const Surface::Mesh& mesh) {
    using Index = Rings::Index;
    if (mesh.HalfedgesSize() >= std::numeric_limits<Index>::max()) {
        throw std::length_error("Sculpt corner index overflow");
    }
    auto rings   = std::make_shared<Rings>();
    rings->live_ = mesh.VerticesCount();
    rings->faces_.resize(mesh.FacesSize() + 1);
    rings->corners_.reserve(mesh.HalfedgesCount());
    rings->offsets_.resize(mesh.VerticesSize() + 1);
    rings->deleted_.resize(mesh.VerticesSize());
    for (size_t i = 0; i < mesh.FacesSize(); ++i) {
        const Surface::Face f(i);
        if (!mesh.IsDeleted(f)) {
            for (auto v : mesh.Vertices(f)) {
                rings->corners_.push_back(v);
                ++rings->offsets_[v.Index() + 1];
            }
        }
        rings->faces_[i + 1] = rings->corners_.size();
    }
    for (size_t i = 0; i < mesh.VerticesSize(); ++i) {
        const Surface::Vertex v(i);
        rings->deleted_[i] = mesh.IsDeleted(v);
        const bool rim = !rings->deleted_[i] && mesh.GetHalfedge(v).IsValid() && mesh.IsBoundary(v);
        rings->offsets_[i + 1] += rings->offsets_[i] + rim;
    }
    rings->fans_.resize(rings->offsets_.back());
    SculptFor(mesh.VerticesSize(), 2048, [&](size_t i) {
        if (rings->deleted_[i]) {
            return;
        }
        auto cursor = rings->offsets_[i];
        for (auto edge : mesh.Halfedges(Surface::Vertex(i))) {
            const auto f      = mesh.GetFace(edge);
            const auto to     = mesh.ToVertex(edge);
            Index      target = to.Index();
            if (f.IsValid()) {
                target = rings->faces_[f.Index()];
                while (target < rings->faces_[f.Index() + 1] && rings->corners_[target] != to) {
                    ++target;
                }
                if (target == rings->faces_[f.Index() + 1]) {
                    throw std::logic_error("Inconsistent sculpt corner");
                }
            }
            if (cursor >= rings->offsets_[i + 1]) {
                throw std::logic_error("Inconsistent sculpt fan");
            }
            rings->fans_[cursor++] = {f, target};
        }
        if (cursor != rings->offsets_[i + 1]) {
            throw std::logic_error("Missing sculpt corner");
        }
    });
    rings->BuildStencils();
    return rings;
}
}

SculptMesh ImportMesh(const Surface::Mesh& mesh, std::shared_ptr<const Rings> rings) {
    SculptMesh result;
    result.rings_     = rings ? std::move(rings) : Pack(mesh);
    result.positions_ = mesh.VertexPages<Surface::Point>("v:point");
    auto mask         = mesh.VertexPages<float>("v:sculpt:mask");
    if (mask.size()) {
        result.mask_ = std::move(mask);
    }
    auto base = mesh.VertexPages<Surface::Point>("v:sculpt:base");
    if (base.size()) {
        result.base_ = std::move(base);
    }
    return result;
}

void ExportPoints(const SculptMesh& version, Surface::Mesh& candidate) {
    if (!candidate.RestorePositionPages(version.positions_)) {
        throw std::logic_error("Sculpt position count changed");
    }
}

bool RestoreChannels(const SculptMesh& version, Surface::Mesh& target) {
    if (target.VerticesSize() != version.VerticesSize() ||
        target.FacesSize() != version.FacesSize()) {
        return false;
    }
    if (version.mask_.size()) {
        auto mask = target.EnsureVertexProperty<float>("v:sculpt:mask");
        if (!mask) {
            return false;
        }
        for (auto v : target.Vertices()) {
            mask.Set(v, version.mask_.Ref(v.Index()));
        }
    }
    if (version.colors_.size()) {
        auto colors = target.EnsureVertexProperty<glm::vec3>("v:topo:color");
        if (!colors) {
            return false;
        }
        for (auto v : target.Vertices()) {
            colors.Set(v, version.colors_.Ref(v.Index()));
        }
    }
    if (version.groups_.size()) {
        auto labels = target.EnsureFaceProperty<int>("f:sculpt:set");
        if (!labels) {
            return false;
        }
        for (auto f : target.Faces()) {
            labels.Set(f, version.groups_.Ref(f.Index()));
        }
    }
    return true;
}
}
