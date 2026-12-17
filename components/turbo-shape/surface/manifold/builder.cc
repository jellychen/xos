/**
 * @file builder.cc
 * @brief Builder for halfedge mesh.
 */

#include "builder.h"

namespace XOS::TS::Surface::Manifold {

static const std::string name_known_nm_vertex("v:SurfaceMeshBuilder:known_nm_vertex");
static const std::string name_visited_vertex("v:SurfaceMeshBuilder:visited_vertex");
static const std::string name_visited_halfedge("h:SurfaceMeshBuilder:visited_halfedge");
static const std::string name_original_vertex("h:SurfaceMeshBuilder:original_vertex");

/**
 * @brief Initializes the builder from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument Mesh == nullptr.
 */
Builder::Builder(Mesh* mesh) : mesh_(mesh) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("mesh == nullptr");
    }
}

/**
 * @brief Releases the resources held by this builder.
 */
Builder::~Builder() {
}

/**
 * @brief Starts collecting face loops and recording duplicated vertices.
 */
void Builder::BeginSurface() {
    num_faces_less_three_vertices_   = 0;
    num_faces_duplicate_vertices_    = 0;
    num_faces_out_of_range_vertices_ = 0;
    num_faces_unknown_topology_      = 0;

    face_vertices_.clear();
    copied_vertices_.clear();
    copied_vertices_for_linking_.clear();
    outgoing_halfedges_.clear();

    original_vertex_ = mesh_->AddVertexProperty<Vertex>(name_original_vertex);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Handle of the requested vertex.
 */
Vertex Builder::AddVertex(float x, float y, float z) {
    vec3 v;
    v[0] = x;
    v[1] = y;
    v[2] = z;
    return AddVertex(v);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param p Vector in the active coordinate frame.
 * @return Handle of the requested vertex.
 */
Vertex Builder::AddVertex(const vec3& p) {
    Vertex v = mesh_->AddVertex(p);
    original_vertex_.Set(v, v);
    return v;
}

/**
 * @brief Appends one triangle with the given winding.
 * @param v1 Second corner in boundary order.
 * @param v2 Third corner in boundary order.
 * @param v3 Fourth corner in boundary order.
 * @return Handle of the requested face.
 */
Face Builder::AddTriangle(Vertex v1, Vertex v2, Vertex v3) {
    return AddFace({v1, v2, v3});
}

/**
 * @brief Appends one quadrilateral with the given winding.
 * @param v1 Second corner in boundary order.
 * @param v2 Third corner in boundary order.
 * @param v3 Fourth corner in boundary order.
 * @param v4 Vertex used for this operation.
 * @return Handle of the requested face.
 */
Face Builder::AddQuad(Vertex v1, Vertex v2, Vertex v3, Vertex v4) {
    return AddFace({v1, v2, v3, v4});
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @return Handle of the requested face.
 */
Face Builder::AddFace(const std::vector<Vertex>& vertices) {
    if (!VerticesValid(vertices)) {
        return Face();
    }

    std::size_t n = vertices.size();
    face_vertices_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        face_vertices_[i] = MappedVertex(vertices[i]);
    }

    std::vector<Halfedge> halfedges(n);
    std::vector<char>     halfedgeExists(n);

    for (std::size_t s = 0, t = 1; s < n; ++s, ++t, t %= n) {
        auto h = mesh_->FindHalfedge(face_vertices_[s], face_vertices_[t]);
        if (h.IsValid() && !mesh_->IsBoundary(h)) {
            face_vertices_[t] = CopyVertex(vertices[t]);
            h                 = mesh_->FindHalfedge(face_vertices_[s], face_vertices_[t]);
        }
        halfedges[s]      = h;
        halfedgeExists[s] = static_cast<char>(h.IsValid());
    }

    Halfedge innerNext, innerPrev, outerPrev, boundaryNext, boundaryPrev;
    for (std::size_t s = 0, t = 1; s < n; ++s, ++t, t %= n) {
        if (halfedgeExists[s] && halfedgeExists[t]) {
            innerPrev = halfedges[s];
            innerNext = halfedges[t];
            if (mesh_->NextHalfedge(innerPrev) != innerNext) {
                outerPrev    = mesh_->OppositeHalfedge(innerNext);
                boundaryPrev = outerPrev;
                do {
                    boundaryPrev = mesh_->OppositeHalfedge(mesh_->NextHalfedge(boundaryPrev));
                } while (!mesh_->IsBoundary(boundaryPrev) || boundaryPrev == innerPrev);

                boundaryNext = mesh_->NextHalfedge(boundaryPrev);
                if (boundaryNext == innerNext) {
                    face_vertices_[t] = CopyVertex(vertices[t]);
                    copied_vertices_for_linking_[vertices[t]].push_back(face_vertices_[t]);
                }
            }
        }
    }

    auto face = mesh_->AddFace(face_vertices_);
    if (face.IsValid()) {
        for (std::size_t s = 0, t = 1; s < n; ++s, ++t, t %= n) {
            int sIdx = vertices[s].Index();
            int tIdx = vertices[t].Index();
            outgoing_halfedges_[sIdx].push_back(tIdx);
        }
    } else {
        ++num_faces_unknown_topology_;
    }

    return face;
}

/**
 * @brief Resolves nonmanifold vertex fans and removes isolated input vertices.
 * @param needGarbageCollection Flag controlling need garbage collection.
 */
void Builder::EndSurface(bool needGarbageCollection) {
    ResolveNonManifoldVertices(mesh_);
    mesh_->RemoveVertexProperty(original_vertex_);
    auto        locked                 = mesh_->EnsureVertexProperty<bool>("v:locked");
    std::size_t numNonManifoldVertices = copied_vertices_.size();
    std::size_t numCopyOccurrences(0);
    for (const auto& copies : copied_vertices_) {
        numCopyOccurrences += copies.second.size();
        for (auto v : copies.second) {
            locked.Set(v, true);
        }
    }
    copied_vertices_.clear();

    std::size_t numNonManifoldEdges(0);
    for (const auto& targets : outgoing_halfedges_) {
        const auto&   halfedges = targets.second;
        std::set<int> tmp(halfedges.begin(), halfedges.end());
        numNonManifoldEdges += (halfedges.size() - tmp.size());
    }

    outgoing_halfedges_.clear();
    mesh_->AdjustOutgoingHalfedges();
    std::size_t numIsolatedVertices(0);
    for (auto v : mesh_->Vertices()) {
        if (mesh_->IsIsolated(v)) {
            mesh_->DeleteVertex(v);
            ++numIsolatedVertices;
        }
    }

    if (needGarbageCollection && numIsolatedVertices > 0) {
        mesh_->GarbageCollection();
    }
}

/**
 * @brief Checks the corner count, index range and uniqueness of a face loop.
 * @param vertices Vertex data in traversal order.
 * @return True if the requested operation succeeds.
 */
bool Builder::VerticesValid(const std::vector<Vertex>& vertices) {
    const std::size_t n = vertices.size();

    /*
     * Check #1: a face has less than 3 vertices.
     */
    if (n < 3) {
        ++num_faces_less_three_vertices_;
        return false;
    }

    /*
     * Check #2; a face has duplicate vertices.
     */
    for (std::size_t s = 0, t = 1; s < n; ++s, ++t, t %= n) {
        if (vertices[s] == vertices[t]) {
            ++num_faces_duplicate_vertices_;
            return false;
        }
    }

    /*
     * Check #3; a face has out-of-range vertices.
     */
    for (auto v : vertices) {
        if (v.Index() < 0 || v.Index() >= static_cast<int>(mesh_->VerticesCount())) {
            ++num_faces_out_of_range_vertices_;
            return false;
        }
    }

    return true;
}

/**
 * @brief Copies the vertex.
 * @param v Vertex handle in the active mesh.
 * @return Copy vertex.
 */
Vertex Builder::CopyVertex(Vertex v) {
    const vec3 p    = mesh_->GetPosition(v);
    auto       newV = mesh_->AddVertex(p);
    original_vertex_.Set(newV, v);
    copied_vertices_[v].push_back(newV);

    auto& arrays = mesh_->vprops_.Arrays();
    for (auto& a : arrays) {
        if (a->Name() == "v:connectivity" || a->Name() == "v:deleted" ||
            a->Name() == name_known_nm_vertex || a->Name() == name_visited_vertex ||
            a->Name() == name_visited_halfedge || a->Name() == name_original_vertex) {
            continue;
        }
        a->Copy(v.Index(), newV.Index());
    }

    return newV;
}

/**
 * @brief Resolves an input vertex to the current manifold copy.
 * @param v Vertex handle in the active mesh.
 * @return Mapped vertex.
 */
Vertex Builder::MappedVertex(Vertex v) {
    auto pos = copied_vertices_.find(v);
    if (pos == copied_vertices_.end()) {
        if (mesh_->IsBoundary(v)) {
            return v;
        }
    } else {
        const auto& copies = pos->second;
        for (auto c : copies) {
            if (mesh_->IsBoundary(c)) {
                return c;
            }
        }
    }

    return CopyVertex(v);
}

/**
 * @brief Resolves the non manifold vertices.
 * @param mesh Surface mesh borrowed for the operation.
 * @return Resolve non manifold vertices.
 */
std::size_t Builder::ResolveNonManifoldVertices(Mesh* mesh) {
    auto nullH           = Halfedge();
    auto knownNmVertex   = mesh->AddVertexProperty<bool>(name_known_nm_vertex, false);
    auto visitedVertex   = mesh->AddVertexProperty<Halfedge>(name_visited_vertex, nullH);
    auto visitedHalfedge = mesh->AddHalfedgeProperty<bool>(name_visited_halfedge, false);

    CopyRecord            copyRecord;
    std::vector<Halfedge> nonManifoldCones;
    for (auto h : mesh->Halfedges()) {
        if (!visitedHalfedge[h]) {
            visitedHalfedge.Set(h, true);
            bool isNonManifold = false;

            auto v = mesh->ToVertex(h);
            if (visitedVertex[v] != nullH) {
                isNonManifold = true;
                if (!knownNmVertex[v]) {
                    nonManifoldCones.push_back(visitedVertex[v]);
                }
            } else {
                visitedVertex.Set(v, h);
            }

            auto ih = h, done = ih;
            int  borderCounter = 0;
            do {
                visitedHalfedge.Set(ih, true);
                if (mesh->IsBoundary(ih)) {
                    ++borderCounter;
                }
                ih = mesh->PrevHalfedge(mesh->OppositeHalfedge(ih));
            } while (ih != done);

            if (borderCounter > 1) {
                isNonManifold = true;
            }

            if (isNonManifold) {
                nonManifoldCones.push_back(h);
                knownNmVertex.Set(v, true);
            }
        }
    }

    for (auto h : nonManifoldCones) {
        ResolveNonManifoldVertex(h, mesh, copyRecord);
    }

    mesh->RemoveVertexProperty(knownNmVertex);
    mesh->RemoveVertexProperty(visitedVertex);
    mesh->RemoveHalfedgeProperty(visitedHalfedge);

    return copyRecord.size();
}

/**
 * @brief Resolves the non manifold vertex.
 * @param h Halfedge handle in the active mesh.
 * @param mesh Surface mesh borrowed for the operation.
 * @param copyRecord Copy record.
 * @return Resolve non manifold vertex.
 */
std::size_t Builder::ResolveNonManifoldVertex(Halfedge h, Mesh* mesh, CopyRecord& copyRecord) {
    auto createNewVertexForSector =
        [this](Halfedge sectorBeginH, Halfedge sectorLastH, Mesh* mesh) -> Vertex {
        auto oldV         = mesh->ToVertex(sectorBeginH);
        auto oldVOriginal = original_vertex_[oldV];
        auto newV         = CopyVertex(oldVOriginal);
        mesh->SetHalfedge(newV, sectorBeginH);
        auto h = sectorBeginH;
        do {
            mesh->SetVertex(h, newV);
            if (h == sectorLastH) {
                break;
            } else {
                h = mesh->PrevHalfedge(mesh->OppositeHalfedge(h));
            }
        } while (h != sectorBeginH);

        return newV;
    };

    std::size_t nbNewVertices = 0;
    auto        oldV          = mesh_->ToVertex(h);

    int  borderCounter = 0;
    auto ih = h, done = ih, borderH = h;
    do {
        if (mesh->IsBoundary(ih)) {
            borderH = ih;
            ++borderCounter;
        }
        ih = mesh->PrevHalfedge(mesh->OppositeHalfedge(ih));
    } while (ih != done);

    bool isNonManifoldWithinUmbrella = (borderCounter > 1);
    if (!isNonManifoldWithinUmbrella) {
        if (copyRecord.find(oldV) == copyRecord.end()) {
            mesh->SetHalfedge(oldV, h);
            copyRecord[oldV];
        } else {
            auto lastH = mesh->OppositeHalfedge(mesh->NextHalfedge(h));
            auto newV  = createNewVertexForSector(h, lastH, mesh);
            copyRecord[oldV].push_back(newV);
            nbNewVertices = 1;
        }
    } else {
        auto sectorStartH = borderH;
        bool shouldStop   = false;
        bool isMainSector = true;
        do {
            auto sectorLastH = sectorStartH;
            do {
                auto nextH = mesh->PrevHalfedge(mesh->OppositeHalfedge(sectorLastH));
                if (mesh->IsBoundary(nextH)) {
                    break;
                }
                sectorLastH = nextH;
            } while (sectorLastH != sectorStartH);

            auto nextStartH          = mesh->PrevHalfedge(mesh->OppositeHalfedge(sectorLastH));
            bool mustCreateNewVertex = (!isMainSector || copyRecord.find(oldV) != copyRecord.end());
            mesh->SetNextHalfedge(sectorStartH, mesh->OppositeHalfedge(sectorLastH));
            if (mustCreateNewVertex) {
                auto newV = createNewVertexForSector(sectorStartH, sectorLastH, mesh);
                copyRecord[oldV].push_back(newV);
                ++nbNewVertices;
            } else {
                mesh->SetHalfedge(oldV, sectorStartH);
            }

            isMainSector = false;
            sectorStartH = nextStartH;
            shouldStop   = (sectorStartH == borderH);
        } while (!shouldStop);
    }

    return nbNewVertices;
}

}
