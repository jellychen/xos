/**
 * @file op-extrude.cc
 * @brief Op extrude for halfedge mesh.
 */

#include "op.h"

#include "base/math/spatial/accumulate-normal.h"
#include "base/containers/sparse-mask.h"
#include "base/containers/sparse-indexed-container.h"
#include "surface/algorithms/normals.h"
#include "op-extrude-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Inserts the private side walls and records the displaced vertices.
 * @param cluster Region whose border loops are traversed on the working mesh.
 * @param context Private displacement records discarded on failure.
 * @return True if at least one rim was inserted.
 */
bool OP::BuildOffset(const MeshConnectedFacesCluster& cluster, OPExtrudeContext& context) {
    if (!mesh_ || cluster.Empty()) {
        return false;
    }

    const auto  previousCount = context.vs_.size();
    const auto& faces         = cluster.Faces();
    if (faces.empty()) {
        return false;
    }

    const auto& borders = cluster.Borders();
    if (borders.empty()) {
        return false;
    }

    XOS::TS::Math3D::AccumulateNormal an;
    an.Begin();

    XOS::TS::Base::SparseIndexedContainer<glm::vec3> facesNormal;

    XOS::TS::Base::SparseMask faceBitMask(false);

    size_t markedFacesCount = 0;
    for (const auto& face : faces) {
        if (!mesh_->Available(face)) {
            continue;
        }

        faceBitMask.Set(face.Index(), true);

        const auto fn = ToGLM(FaceNormal(*mesh_, face));

        facesNormal.Set(face.Index(), fn);

        an.Put(fn, false);

        markedFacesCount++;
    }

    if (0 == markedFacesCount) {
        return false;
    }

    an.End();

    auto clusterFacesNormal     = an.Data();
    auto clusterFacesCorrection = CorrectNormal(clusterFacesNormal);

    float gain0 = 1.0f / glm::length(glm::vec3(matrix_ * glm::vec4(clusterFacesCorrection, 0.f)));

    const auto isBoundary = [&](const Halfedge h) -> bool {
        if (mesh_->IsBoundary(h)) {
            return true;
        }
        const auto face = mesh_->GetFace(h);
        assert(mesh_->Available(face));
        return !faceBitMask.Get(face.Index());
    };

    XOS::TS::Base::SparseMask bordersMask(false);

    /**
     * @brief Inserted vertex info for face editing.
     */
    struct InsertedVertexInfo {
        /**
         * @brief Contiguous coordinate components.
         */
        Vertex v_;

        /**
         * @brief V align.
         */
        Vertex v_align_;

        /**
         * @brief Flag controlling crossover.
         */
        bool crossover_ = false;

        /**
         * @brief Component H.
         */
        Halfedge h_;
    };

    for (const auto& h : borders) {
        if (!mesh_->Available(h) || bordersMask.Get(h.Index())) {
            continue;
        }

        auto start = h;

        std::vector<InsertedVertexInfo> newVertices;

        auto current = start;
        while (true) {
            bordersMask.Set(current.Index(), true);

            auto next = mesh_->NextHalfedge(current);
            assert(mesh_->Available(next));
            auto nextOpposite = mesh_->OppositeHalfedge(next);
            assert(mesh_->Available(nextOpposite));

            if (isBoundary(nextOpposite)) {
                auto v0 = mesh_->ToVertex(current);
                auto p0 = mesh_->GetPosition(v0);
                auto v1 = mesh_->AddVertex(p0);

                newVertices.emplace_back();
                auto& back      = newVertices.back();
                back.v_         = v1;
                back.v_align_   = v0;
                back.crossover_ = false;
                back.h_         = mesh_->NewEdge();

                current = next;
            } else {
                auto v0 = mesh_->ToVertex(current);
                auto p0 = mesh_->GetPosition(v0);
                auto v1 = mesh_->AddVertex(p0);

                auto hs = next;

                auto c0 = 0;

                while (true) {
                    auto ho = mesh_->OppositeHalfedge(hs);
                    if (isBoundary(ho)) {
                        break;
                    }
                    hs = mesh_->NextHalfedge(ho);

                    c0++;
                }
                assert(c0 >= 1);

                if (1 == c0) {
                    auto hn0 = mesh_->InsertVertex2(next, v1);
                    auto hn1 = mesh_->OppositeHalfedge(hn0);

                    newVertices.emplace_back();
                    auto& back      = newVertices.back();
                    back.v_         = v1;
                    back.v_align_   = v0;
                    back.crossover_ = true;
                    back.h_         = hn0;

                    current = mesh_->NextHalfedge(hn1);
                } else {
                    auto h1 = mesh_->NewEdge();
                    auto h2 = mesh_->OppositeHalfedge(h1);

                    auto hn = mesh_->OppositeHalfedge(next);
                    while (true) {
                        if (isBoundary(hn)) {
                            break;
                        }
                        mesh_->SetVertex(hn, v1);
                        hn = mesh_->OppositeHalfedge(mesh_->NextHalfedge(hn));
                    }

                    mesh_->SetHalfedge(v0, hs);

                    mesh_->SetHalfedge(v1, h2);

                    mesh_->SetVertex(h1, v1);
                    mesh_->SetNext(h1, next);
                    mesh_->SetPrev(h1, current);
                    mesh_->SetFace(h1, mesh_->GetFace(current));

                    mesh_->SetVertex(h2, v0);
                    mesh_->SetPrev(h2, mesh_->PrevHalfedge(hs));
                    mesh_->SetNext(h2, hs);
                    mesh_->SetFace(h2, mesh_->GetFace(hs));

                    newVertices.emplace_back();
                    auto& back      = newVertices.back();
                    back.v_         = v1;
                    back.v_align_   = v0;
                    back.crossover_ = true;
                    back.h_         = h1;

                    current = hs;
                }
            }

            if (current == start) {
                break;
            }
        }

        const auto newVerticesSize = newVertices.size();
        assert(newVertices.size() >= 3);

        std::vector<Halfedge> cacheHalfedges;
        cacheHalfedges.reserve(newVertices.size());
        for (size_t i = 0; i < newVerticesSize; ++i) {
            cacheHalfedges.emplace_back(mesh_->NewEdge());
        }

        /*
         * Record the original border before rewiring the sides of the extrusion.
         * Each contour corner owns a constructed slot in the lookup table.
         */
        std::vector<Halfedge> borderHalfedges(newVerticesSize);
        for (size_t i = 0; i < newVerticesSize; ++i) {
            auto        j = (i + 1) % newVerticesSize;
            const auto& a = newVertices[i];
            const auto& b = newVertices[j];
            assert(a.v_align_ != b.v_align_);

            Halfedge h = mesh_->GetHalfedge(a.v_align_);
            while (mesh_->ToVertex(h) != b.v_align_) {
                h = mesh_->NextHalfedge(mesh_->OppositeHalfedge(h));
            }
            borderHalfedges[i] = h;
        }

        for (size_t i = 0; i < newVerticesSize; ++i) {
            auto        j = (i + 1) % newVerticesSize;
            const auto& a = newVertices[i];
            const auto& b = newVertices[j];

            auto v0         = a.v_;
            auto v1         = b.v_;
            auto v2         = a.v_align_;
            auto v3         = b.v_align_;
            auto h0         = cacheHalfedges[i];
            auto h1         = b.h_;
            auto h2         = mesh_->OppositeHalfedge(a.h_);
            auto h0Opposite = mesh_->OppositeHalfedge(h0);
            auto h3         = borderHalfedges[i];
            auto h3Face     = mesh_->GetFace(h3);
            auto newFace    = mesh_->NewFace();

            /*
             * H0OppositeNext    next.
             */
            Halfedge h0OppositeNext = {};
            if (b.crossover_) {
                h0OppositeNext = mesh_->NextHalfedge(h1);
            } else {
                auto hn        = cacheHalfedges[(i + 1) % cacheHalfedges.size()];
                h0OppositeNext = mesh_->OppositeHalfedge(hn);
            }

            /*
             * H0OppositeNext    prev.
             */
            Halfedge h0OppositePrev = {};
            if (a.crossover_) {
                h0OppositePrev = mesh_->PrevHalfedge(h2);
            } else {
                auto hn = cacheHalfedges[(i - 1 + cacheHalfedges.size()) % cacheHalfedges.size()];
                h0OppositePrev = mesh_->OppositeHalfedge(hn);
            }

            mesh_->SetHalfedge(v0, h2);
            mesh_->SetHalfedge(v1, h0);
            mesh_->SetHalfedge(v2, h3);
            mesh_->SetHalfedge(v3, h1);

            mesh_->SetHalfedge(newFace, h3);
            mesh_->SetHalfedge(h3Face, h0Opposite);

            mesh_->SetVertex(h0, v0);
            mesh_->SetFace(h0, newFace);
            mesh_->SetPrevHalfedge(h0, h1);
            mesh_->SetNextHalfedge(h0, h2);

            mesh_->SetVertex(h1, v1);
            mesh_->SetFace(h1, newFace);
            mesh_->SetPrevHalfedge(h1, h3);
            mesh_->SetNextHalfedge(h1, h0);

            mesh_->SetVertex(h2, v2);
            mesh_->SetFace(h2, newFace);
            mesh_->SetPrevHalfedge(h2, h0);
            mesh_->SetNextHalfedge(h2, h3);

            mesh_->SetVertex(h3, v3);
            mesh_->SetFace(h3, newFace);
            mesh_->SetPrevHalfedge(h3, h2);
            mesh_->SetNextHalfedge(h3, h1);

            mesh_->SetVertex(h0Opposite, v1);
            mesh_->SetFace(h0Opposite, h3Face);
            mesh_->SetPrevHalfedge(h0Opposite, h0OppositePrev);
            mesh_->SetNextHalfedge(h0Opposite, h0OppositeNext);
        }

        for (const auto& v : newVertices) {
            mesh_->AdjustOutgoingHalfedge(v.v_align_);
        }
    }

    {
        XOS::TS::Base::SparseMask vertexBitMask(false);

        for (const auto& face : faces) {
            if (!mesh_->Available(face)) {
                continue;
            }

            for (const auto vertex : mesh_->Vertices(face)) {
                if (vertexBitMask.Get(vertex.Index())) {
                    continue;
                } else {
                    vertexBitMask.Set(vertex.Index(), true);
                }

                auto dir = CorrectNormal(ToGLM(VertexNormal(*mesh_, vertex)));

                context.vs_.emplace_back();
                auto& ref        = context.vs_.back();
                ref.vertex_      = vertex;
                ref.dir_         = dir;
                ref.dir_gain_    = 1.0f / glm::length(glm::vec3(matrix_ * glm::vec4(dir, 0.f)));
                ref.dir_uniform_ = clusterFacesCorrection;
                ref.dir_uniform_gain_ = gain0;
                ref.start_position_   = ToGLM(mesh_->GetPosition(vertex));
            }
        }
    }

    return context.vs_.size() > previousCount;
}

}
