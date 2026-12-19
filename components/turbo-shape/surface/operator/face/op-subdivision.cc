/**
 * @file op-subdivision.cc
 * @brief Op subdivision for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/subdivision.h"
#include "surface/algorithms/subdivision-charts.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Refines a nonempty mesh using Catmull-Clark stencils.
 * @param level Positive number of refinements.
 * @return True only when all requested steps ran on a mesh with faces.
 */
bool OP::CatmullClark(int level) {
    if (!mesh_ || level < 1 || !mesh_->FacesCount()) {
        return false;
    }

    for (int i = 0; i < level; ++i) {
        CatmullClarkSubdivision(*mesh_);
    }

    return true;
}

/**
 * @brief Splits each polygon around its center without moving its original corners.
 * @return True only when all requested steps ran on a mesh with faces.
 */
bool OP::CoplanarSubdivision() {
    if (!mesh_ || !mesh_->FacesCount()) {
        return false;
    }

    Detail::SubdivisionCharts charts(*mesh_);
    auto                      verticesSize = mesh_->VerticesSize();

    std::vector<Vertex> faceCenterVertex;
    faceCenterVertex.resize(mesh_->FacesSize());
    std::vector<int> faceEdgeCount;
    faceEdgeCount.resize(mesh_->FacesSize());
    for (auto f : mesh_->Faces()) {
        assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));

        float x = 0;
        float y = 0;
        float z = 0;

        size_t num = 0;

        for (auto v : mesh_->Vertices(f)) {
            assert(mesh_->IsValid(v) && !mesh_->IsDeleted(v));
            auto& p = mesh_->GetPosition(v);
            x += p[0];
            y += p[1];
            z += p[2];

            ++num;
        }

        x /= num;
        y /= num;
        z /= num;

        faceEdgeCount[f.Index()]    = num;
        faceCenterVertex[f.Index()] = mesh_->AddVertex(Point(x, y, z));
    }

    for (auto e : mesh_->Edges()) {
        assert(mesh_->IsValid(e) && !mesh_->IsDeleted(e));
        auto h0 = mesh_->GetHalfedge(e, 0);
        auto h1 = mesh_->GetHalfedge(e, 1);
        assert(mesh_->IsValid(h0) && !mesh_->IsDeleted(h0));
        assert(mesh_->IsValid(h1) && !mesh_->IsDeleted(h1));
        auto v0 = mesh_->ToVertex(h0);
        auto v1 = mesh_->ToVertex(h1);
        assert(mesh_->IsValid(v0) && !mesh_->IsDeleted(v0));
        assert(mesh_->IsValid(v1) && !mesh_->IsDeleted(v1));
        auto center = (mesh_->GetPosition(v0) + mesh_->GetPosition(v1)) * 0.5f;
        auto c      = mesh_->AddVertex(center);
        charts.Split(*mesh_, e, mesh_->InsertVertex(e, c));
    }

    /*
     * Cache.
     */
    std::vector<Face> cacheFaces;

    /*
     * Edges between edge midpoints and face centers.
     */
    std::vector<Halfedge> cacheNewHalfedges;

    /*
     * Halfedges ending at inserted edge midpoints.
     */
    std::vector<Halfedge> cacheHalfedges;

    for (auto f : mesh_->Faces()) {
        assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));

        charts.BeginFace(*mesh_, f);
        auto center = faceCenterVertex[f.Index()];

        auto oldEdegNum = faceEdgeCount[f.Index()];
        cacheFaces.clear();
        cacheFaces.reserve(oldEdegNum);
        cacheNewHalfedges.clear();
        cacheNewHalfedges.reserve(oldEdegNum);
        cacheHalfedges.clear();
        cacheHalfedges.reserve(oldEdegNum);

        cacheFaces.emplace_back(f);
        for (int i = 1; i < oldEdegNum; ++i) {
            cacheFaces.emplace_back(mesh_->NewFace());
        }

        for (int i = 0; i < oldEdegNum; ++i) {
            cacheNewHalfedges.emplace_back(mesh_->NewEdge());
        }

        for (auto h : mesh_->Halfedges(f)) {
            if (mesh_->ToVertex(h).Index() >= verticesSize) {
                cacheHalfedges.emplace_back(h);
            }
        }

        assert(cacheFaces.size() == cacheNewHalfedges.size());
        assert(cacheFaces.size() == cacheHalfedges.size());

        for (int i = 0; i < oldEdegNum; ++i) {
            auto h0 = cacheHalfedges[i];
            auto h1 = cacheNewHalfedges[i];
            auto h2 = mesh_->OppositeHalfedge(cacheNewHalfedges[(i - 1 + oldEdegNum) % oldEdegNum]);
            auto h3 = mesh_->PrevHalfedge(h0);
            auto v0 = mesh_->ToVertex(h0);
            auto v2 = mesh_->ToVertex(mesh_->OppositeHalfedge(h3));
            auto v3 = mesh_->ToVertex(h3);
            auto f0 = cacheFaces[i];

            /*
             * InsertVertex already selected the outgoing side of an open rim.
             * A new spoke is a valid representative only at an interior midpoint.
             */
            if (!mesh_->IsBoundary(mesh_->OppositeHalfedge(h0))) {
                mesh_->SetHalfedge(v0, h1);
            }

            mesh_->SetHalfedge(center, h2);

            mesh_->SetNextHalfedge(h0, h1);
            mesh_->SetFace(h0, f0);

            mesh_->SetVertex(h1, center);
            mesh_->SetNextHalfedge(h1, h2);
            mesh_->SetFace(h1, f0);

            mesh_->SetVertex(h2, v2);
            charts.CopyCorner(cacheHalfedges[(i - 1 + oldEdegNum) % oldEdegNum], h2);
            mesh_->SetNextHalfedge(h2, h3);
            mesh_->SetFace(h2, f0);

            mesh_->SetFace(h3, f0);

            mesh_->SetHalfedge(f0, h0);
        }
        charts.FinishFace(*mesh_, center);
    }

    return true;
}

/**
 * @brief Applies the requested number of coplanar refinement steps.
 * @param level Positive number of refinements.
 * @return True only when all requested steps ran on a mesh with faces.
 */
bool OP::CoplanarSubdivision(int level) {
    if (level < 1) {
        return false;
    }

    for (int i = 0; i < level; ++i) {
        if (!CoplanarSubdivision()) {
            return false;
        }
    }

    return true;
}

}
