/**
 * @file op-enumerator.cc
 * @brief Op enumerator for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Applies the propagate connected operation to the current selection.
 * @param container Shared shared ptr<mesh handle.
 * @return Propagate connected.
 */
size_t OP::PropagateConnected(std::vector<std::shared_ptr<Mesh>>* container) {
    assert(mesh_);

    std::vector<unsigned int> facesId;
    facesId.resize(mesh_->FacesSize(), 0);

    int curId = 0;
    for (auto f : mesh_->Faces()) {
        if (0 != facesId[f.Index()]) {
            continue;
        }

        ++curId;

        std::stack<Face> stack;
        stack.push(f);
        while (!stack.empty()) {
            auto c = stack.top();
            stack.pop();
            if (facesId[c.Index()] != 0) {
                continue;
            }
            facesId[c.Index()] = curId;

            auto h       = mesh_->GetHalfedge(c);
            auto current = h;
            while (true) {
                auto opposite     = mesh_->OppositeHalfedge(current);
                auto oppositeFace = mesh_->GetFace(opposite);
                if (oppositeFace.IsValid() && !mesh_->IsDeleted(oppositeFace)) {
                    stack.emplace(oppositeFace);
                }
                auto next = mesh_->NextHalfedge(current);
                if (h == next) {
                    break;
                }
                current = next;
            }
        }
    }

    if (!container) {
        return curId;
    }

    if (1 == curId) {
        container->emplace_back(mesh_->MakeSnapshot());
        return 1;
    }

    std::vector<std::shared_ptr<Mesh>> allMeshes;
    for (int i = 0; i < curId; ++i) {
        allMeshes.emplace_back(std::make_shared<Mesh>());
    }

    std::vector<int> verticesRelevant;
    verticesRelevant.resize(mesh_->VerticesSize(), -1);

    size_t              facesCount = facesId.size();
    std::vector<Vertex> faceVertices;
    for (size_t i = 0; i < facesCount; ++i) {
        Face f(i);
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        auto& refMesh = allMeshes[facesId[i]];
        assert(refMesh);
        faceVertices.clear();
        for (auto v : mesh_->Vertices(f)) {
            if (verticesRelevant[v.Index()] < 0) {
                const auto& position        = mesh_->GetPosition(v);
                auto        currentVertex   = refMesh->AddVertex(position);
                verticesRelevant[v.Index()] = currentVertex.Index();
                faceVertices.emplace_back(currentVertex);
            } else {
                faceVertices.emplace_back(Vertex(verticesRelevant[v.Index()]));
            }
        }

        if (!faceVertices.empty()) {
            refMesh->AddFace(faceVertices);
        }
    }

    for (auto& m : allMeshes) {
        container->emplace_back(std::move(m));
    }

    return curId;
}

}
