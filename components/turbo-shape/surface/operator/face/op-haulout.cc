/**
 * @file op-haulout.cc
 * @brief Op haulout for halfedge mesh.
 */

#include "op.h"

#include "base/containers/sparse-mask.h"
#include "base/containers/sparse-indexed-container.h"
#include "surface/algorithms/normals.h"
#include "op-haulout-context.h"

namespace XOS::TS::Surface::FaceOps {

namespace {

/**
 * @brief Calculates the extrusion dir.
 * @param faceNormal Face normal.
 * @param d0 Vec3 used for this operation.
 * @param d1 Vec3 used for this operation.
 * @return Extrusion dir.
 */
glm::vec3 CalcExtrusionDir(const glm::vec3& faceNormal, glm::vec3 d0, glm::vec3 d1) {
    d0 = glm::normalize(d0);
    d1 = glm::normalize(d1);

    /*
     * Use the two inward edge tangents, as Blender's inset does. A direct 3D edge bisector
     * incorrectly treats a non-planar N-gon's fold as inset depth.
     */
    glm::vec3   tangent0 = glm::cross(d0, faceNormal);
    glm::vec3   tangent1 = glm::cross(faceNormal, d1);
    const float length0  = glm::length(tangent0);
    const float length1  = glm::length(tangent1);
    if (length0 <= XOS::TS::Base::kEpsilon) {
        return length1 <= XOS::TS::Base::kEpsilon ? glm::vec3(0.0F) : tangent1 / length1;
    }
    if (length1 <= XOS::TS::Base::kEpsilon) {
        return tangent0 / length0;
    }

    tangent0 /= length0;
    tangent1 /= length1;
    const glm::vec3 tangentSum = tangent0 + tangent1;
    const float     sumLength  = glm::length(tangentSum);
    if (sumLength <= XOS::TS::Base::kEpsilon) {
        return tangent1;
    }

    const glm::vec3 direction     = tangentSum / sumLength;
    const float     distanceScale = glm::dot(direction, tangent1);
    return distanceScale <= XOS::TS::Base::kEpsilon ? direction : direction / distanceScale;
}

/**
 * @brief Calculates the extrusion dir.
 * @param v0 First vertex.
 * @param dir Direction vector.
 * @return Extrusion dir.
 */
glm::vec3 CalcExtrusionDir(glm::vec3 v0, glm::vec3 dir) {
    v0  = glm::normalize(v0);
    dir = glm::normalize(dir);
    return std::sqrtf(1.0f / (1.0f - std::powf(glm::dot(dir, v0), 2.0f))) * dir;
}

}

/**
 * @brief Inserts the private side walls and records the displaced vertices.
 * @param cluster Region whose border loops are traversed on the working mesh.
 * @param context Private displacement records discarded on failure.
 * @return True if at least one rim was inserted.
 */
bool OP::BuildOffset(const MeshConnectedFacesCluster& cluster, OPHauloutContext& context) {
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

    XOS::TS::Base::SparseMask faceBitMask(false);

    size_t markedFacesCount = 0;
    for (const auto& face : faces) {
        if (!mesh_->Available(face)) {
            continue;
        }

        faceBitMask.Set(face.Index(), true);

        markedFacesCount++;
    }

    if (0 == markedFacesCount) {
        return false;
    }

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
         * @brief Whether this element is on edge.
         */
        bool is_on_edge_ = false;

        /**
         * @brief Component H.
         */
        Halfedge h_;

        /**
         * @brief Dir.
         */
        glm::vec3 dir_ = {0, 0, 0};
    };

    for (const auto& h : borders) {
        if (!mesh_->Available(h) || bordersMask.Get(h.Index())) {
            continue;
        }

        auto start = h;

        std::vector<InsertedVertexInfo> newVertices;

        /*
         * Notice.
         */
        std::optional<glm::vec3> cacheModifiedDir;

        auto current = start;
        while (true) {
            bordersMask.Set(current.Index(), true);

            auto next = mesh_->NextHalfedge(current);
            assert(mesh_->Available(next));
            auto nextOpposite = mesh_->OppositeHalfedge(next);
            assert(mesh_->Available(nextOpposite));

            if (isBoundary(nextOpposite)) {
                const auto face         = mesh_->GetFace(current);
                const auto fn           = ToGLM(FaceNormal(*mesh_, face));
                const auto dir0         = ToGLM(mesh_->HalfedgeDir(current)) * -1.0f;
                const auto dir1         = ToGLM(mesh_->HalfedgeDir(next));
                auto       extrusionDir = CalcExtrusionDir(fn, dir0, dir1);

                auto v0 = mesh_->ToVertex(current);
                auto p0 = mesh_->GetPosition(v0);
                auto v1 = mesh_->AddVertex(p0);

                newVertices.emplace_back();
                auto& back       = newVertices.back();
                back.v_          = v1;
                back.v_align_    = v0;
                back.is_on_edge_ = false;
                back.h_          = mesh_->NewEdge();
                back.dir_        = extrusionDir;

                {
                    context.vs_.emplace_back();
                    auto& ref           = context.vs_.back();
                    ref.vertex_         = v1;
                    ref.start_position_ = ToGLM(p0);
                    ref.dir_            = extrusionDir;
                }

                current = next;
            } else {
                glm::vec3 vec0         = cacheModifiedDir.has_value()
                                             ? cacheModifiedDir.value()
                                             : ToGLM(mesh_->HalfedgeDir(current)) * -1.0f;
                glm::vec3 vec1         = ToGLM(mesh_->HalfedgeDir(next));
                glm::vec3 extrusionDir = CalcExtrusionDir(vec0, vec1);

                cacheModifiedDir = vec1;

                auto v0 = mesh_->ToVertex(current);
                auto p0 = mesh_->GetPosition(v0);
                auto v1 = mesh_->AddVertex(p0);
                auto h0 = mesh_->InsertVertex(next, v1);
                auto h1 = mesh_->OppositeHalfedge(mesh_->NextHalfedge(h0));

                newVertices.emplace_back();
                auto& back       = newVertices.back();
                back.v_          = v1;
                back.v_align_    = v0;
                back.is_on_edge_ = true;
                back.h_          = h1;
                back.dir_        = extrusionDir;

                {
                    context.vs_.emplace_back();
                    auto& ref           = context.vs_.back();
                    ref.vertex_         = v1;
                    ref.start_position_ = ToGLM(p0);
                    ref.dir_            = extrusionDir;
                }

                auto n         = mesh_->NextHalfedge(mesh_->OppositeHalfedge(h1));
                auto nOpposite = mesh_->OppositeHalfedge(n);
                if (isBoundary(nOpposite)) {
                    current = n;

                    cacheModifiedDir.reset();

                    bordersMask.Set(n.Index(), true);

                } else {
                    current = mesh_->OppositeHalfedge(h1);
                }
            }

            if (start == current) {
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
         * Preserve a slot for each contour corner, including coincident alignments
         * where the bridge is a triangle and the matching border side is unused.
         */
        std::vector<Halfedge> borderHalfedges(newVerticesSize);
        for (size_t i = 0; i < newVerticesSize; ++i) {
            auto        j = (i + 1) % newVerticesSize;
            const auto& a = newVertices[i];
            const auto& b = newVertices[j];
            if (a.v_align_ == b.v_align_) {
                assert(a.is_on_edge_ && b.is_on_edge_);
                continue;
            }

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

            if (a.v_align_ == b.v_align_) {
                auto v0         = a.v_align_;
                auto v1         = b.v_;
                auto v2         = a.v_;
                auto h0         = mesh_->OppositeHalfedge(a.h_);
                auto h0Prev     = mesh_->PrevHalfedge(h0);
                auto h1         = b.h_;
                auto h1Next     = mesh_->NextHalfedge(h1);
                auto h2         = cacheHalfedges[i];
                auto h2Opposite = mesh_->OppositeHalfedge(h2);
                auto h0Face     = mesh_->GetFace(h0);
                auto newFace    = mesh_->NewFace();

                mesh_->SetHalfedge(v0, h1);
                mesh_->SetHalfedge(v1, h2);
                mesh_->SetHalfedge(v2, h0);

                mesh_->SetHalfedge(h0Face, h2Opposite);
                mesh_->SetHalfedge(newFace, h1);

                mesh_->SetVertex(h0, v0);
                mesh_->SetFace(h0, newFace);
                mesh_->SetPrevHalfedge(h0, h2);
                mesh_->SetNextHalfedge(h0, h1);

                mesh_->SetVertex(h1, v1);
                mesh_->SetFace(h1, newFace);
                mesh_->SetPrevHalfedge(h1, h0);
                mesh_->SetNextHalfedge(h1, h2);

                mesh_->SetVertex(h2, v2);
                mesh_->SetFace(h2, newFace);
                mesh_->SetPrevHalfedge(h2, h1);
                mesh_->SetNextHalfedge(h2, h0);

                mesh_->SetVertex(h2Opposite, v1);
                mesh_->SetFace(h2Opposite, h0Face);
                mesh_->SetPrevHalfedge(h2Opposite, h0Prev);
                mesh_->SetNextHalfedge(h2Opposite, h1Next);
            } else {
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
                if (b.is_on_edge_) {
                    h0OppositeNext = mesh_->NextHalfedge(h1);
                } else {
                    auto hn        = cacheHalfedges[(i + 1) % cacheHalfedges.size()];
                    h0OppositeNext = mesh_->OppositeHalfedge(hn);
                }

                /*
                 * H0OppositeNext    prev.
                 */
                Halfedge h0OppositePrev = {};
                if (a.is_on_edge_) {
                    h0OppositePrev = mesh_->PrevHalfedge(h2);
                } else {
                    auto hn =
                        cacheHalfedges[(i - 1 + cacheHalfedges.size()) % cacheHalfedges.size()];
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
        }

        Vertex currentVertex = {};
        for (const auto& v : newVertices) {
            if (v.v_align_ != currentVertex) {
                mesh_->AdjustOutgoingHalfedge(v.v_align_);
                currentVertex = v.v_align_;
            }
        }
    }

    return context.vs_.size() > previousCount;
}

}
