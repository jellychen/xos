/**
 * @file op-substantialize.cc
 * @brief Op substantialize for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/normals.h"
#include "surface/operator/statistics/op.h"
#include "op-substantialize-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the substantialize operation to the current selection.
 * @param context Shared operation substantialize context handle.
 * @param forwad Forwad.
 * @param back Back.
 * @return True if the requested operation succeeds.
 */
bool OP::Substantialize(
    std::shared_ptr<OPSubstantializeContext> context,
    float                                    forwad,
    float                                    back) {
    assert(mesh_);
    forwad = std::max(0.0f, forwad);
    back   = std::max(0.0f, back);

    std::set<Halfedge> hs;

    for (auto h : mesh_->Halfedges()) {
        if (mesh_->IsBoundary(h)) {
            hs.insert(h);
        }
    }

    if (hs.empty()) {
        return false;
    }

    std::vector<Halfedge> holesHalfedges;
    while (!hs.empty()) {
        auto iter = hs.begin();
        auto h    = *iter;
        hs.erase(iter);
        holesHalfedges.emplace_back(h);

        auto current = mesh_->NextHalfedge(h);
        while (true) {
            auto iter = hs.find(current);
            assert(hs.end() != iter);
            hs.erase(iter);
            current = mesh_->NextHalfedge(current);
            if (h == current) {
                break;
            }
        }
    }

    if (holesHalfedges.empty()) {
        return false;
    }

    if (context) {
        context->front_offset_ = forwad;
        context->back_offset_  = back;
    }

    std::vector<glm::vec3> verticesNormal;
    verticesNormal.resize(mesh_->VerticesSize());
    for (auto v : mesh_->Vertices()) {
        verticesNormal[v.Index()] = ToGLM(VertexNormal(*(mesh_.get()), v));
    }

    std::vector<Vertex> verticesSymmetry;
    verticesSymmetry.resize(mesh_->VerticesSize());
    for (auto v : mesh_->Vertices()) {
        auto       p  = ToGLM(mesh_->GetPosition(v));
        auto       n  = verticesNormal[v.Index()];
        const auto pF = p + forwad * n;
        const auto pB = p - back * n;
        mesh_->SetPosition(v, Point(pF.x, pF.y, pF.z));
        auto newVertex              = mesh_->AddVertex(Point(pB.x, pB.y, pB.z));
        verticesSymmetry[v.Index()] = newVertex;

        if (context) {
            context->AddFrontVertex(v, p, n);
            context->AddBackVertex(newVertex, p, -n);
        }
    }

    std::vector<Vertex> faceVertices;
    for (auto f : mesh_->Faces()) {
        faceVertices.clear();
        for (auto v : mesh_->Vertices(f)) {
            faceVertices.emplace_back(verticesSymmetry[v.Index()]);
        }
        std::reverse(std::begin(faceVertices), std::end(faceVertices));
        mesh_->AddFace(faceVertices);
    }

    auto                currentHalfedgeSize = mesh_->HalfedgesSize();
    std::vector<Vertex> newFaceVertices;
    for (const auto& h : holesHalfedges) {
        auto current = h;
        while (true) {
            auto next = mesh_->NextHalfedge(current);
            auto v0   = mesh_->FromVertex(current);
            auto v1   = mesh_->ToVertex(current);
            newFaceVertices.clear();
            newFaceVertices.emplace_back(v0);
            newFaceVertices.emplace_back(v1);
            newFaceVertices.emplace_back(verticesSymmetry[v1.Index()]);
            newFaceVertices.emplace_back(verticesSymmetry[v0.Index()]);
            mesh_->AddFace(newFaceVertices);
            if (next.Index() > currentHalfedgeSize) {
                break;
            }
            current = next;
        }
    }

    return true;
}

}
