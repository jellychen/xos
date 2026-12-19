/**
 * @file collapse-guard.cc
 * @brief Rejects self-contact before a simplification changes connectivity.
 */

#include "collapse-guard.h"
#include "base/math/spatial/triangle-contact.h"

#include <algorithm>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Indexes the live oriented faces without renumbering their vertices.
 * @param mesh Valid triangle surface.
 */
CollapseGuard::CollapseGuard(const Mesh& mesh)
    : positions_(mesh.VerticesSize()), triangles_(mesh.FacesSize()), leaves_(mesh.FacesSize(), -1) {
    for (auto v : mesh.Vertices()) {
        const auto& p         = mesh.GetPosition(v);
        positions_[v.Index()] = {p[0], p[1], p[2]};
    }
    for (auto f : mesh.Faces()) {
        const auto h = mesh.GetHalfedge(f);
        auto&      t = triangles_[f.Index()];
        t.owner_     = f;
        t.edges_     = 7;
        t.vertices_  = {mesh.FromVertex(h), mesh.ToVertex(h), mesh.ToVertex(mesh.NextHalfedge(h))};
        leaves_[f.Index()] = tree_.Add(BoundsOf(t), static_cast<long>(f.Index()));
    }
}

/**
 * @brief Bounds exactly the float endpoints used by the quad builder.
 * @param triangle Indexed triangle on the original or proposed surface.
 * @return Inclusive bounds for overlap testing.
 */
Math3D::AABB::Box CollapseGuard::BoundsOf(const ContactTriangle& triangle) const {
    const auto [a, b, c] = triangle.vertices_;
    const auto x = positions_[a.Index()], y = positions_[b.Index()], z = positions_[c.Index()];
    return {glm::vec3(glm::min(x, glm::min(y, z))), glm::vec3(glm::max(x, glm::max(y, z)))};
}

/**
 * @brief Skips the complete outgoing fan because it will be replaced atomically.
 * @param triangle Candidate face.
 * @param removed Vertex to be eliminated.
 * @return True on first contact outside an allowed shared edge or vertex.
 */
bool CollapseGuard::Intersects(const ContactTriangle& triangle, Vertex removed) {
    const auto position = [&](Vertex v) { return positions_[v.Index()]; };
    const auto bounds   = BoundsOf(triangle);
    stack_.clear();
    stack_.push_back(tree_.GetRootNode());
    while (!stack_.empty()) {
        const auto* node = stack_.back();
        stack_.pop_back();
        if (glm::any(glm::greaterThan(bounds.GetMin(), node->aabb_.GetMax())) ||
            glm::any(glm::lessThan(bounds.GetMax(), node->aabb_.GetMin()))) {
            continue;
        }
        if (!node->IsLeaf()) {
            stack_.push_back(tree_.GetNode(node->children_[0]));
            stack_.push_back(tree_.GetNode(node->children_[1]));
            continue;
        }
        const auto& other    = triangles_[node->handle_];
        const auto [a, b, c] = other.vertices_;
        if (a != removed && b != removed && c != removed &&
            XOS::TS::Detail::TriangleContact::InvalidContact(triangle, other, position)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tests the proposed fan before changing any leaf.
 * @param mesh Surface matching the current tree.
 * @param edge Topologically admissible oriented edge.
 * @return True after committing the exact replacement geometry to the index.
 */
bool CollapseGuard::Accept(const Mesh& mesh, Halfedge edge) {
    const auto from = mesh.FromVertex(edge), to = mesh.ToVertex(edge);
    const auto left = mesh.GetFace(edge), right = mesh.GetFace(mesh.OppositeHalfedge(edge));
    const auto position = [&](Vertex v) { return positions_[v.Index()]; };
    pending_.clear();
    for (auto face : mesh.Faces(from)) {
        if (face == left || face == right) {
            continue;
        }
        auto triangle = triangles_[face.Index()];
        std::replace(triangle.vertices_.begin(), triangle.vertices_.end(), from, to);
        const auto [a, b, c] = triangle.vertices_;
        const auto u = position(b) - position(a), v = position(c) - position(a),
                   w                   = position(c) - position(b);
        const auto       normal        = glm::cross(u, v);
        const double     lengthSquared = std::max({glm::dot(u, u), glm::dot(v, v), glm::dot(w, w)});
        constexpr double kMinSquaredAltitudeRatio = .00005;
        if (!(glm::dot(normal, normal) >=
              kMinSquaredAltitudeRatio * lengthSquared * lengthSquared) ||
            !(lengthSquared > 0) || Intersects(triangle, from)) {
            return false;
        }
        for (const auto& other : pending_) {
            if (XOS::TS::Detail::TriangleContact::InvalidContact(triangle, other, position)) {
                return false;
            }
        }
        pending_.push_back(triangle);
    }

    for (auto face : {left, right}) {
        if (face.IsValid()) {
            tree_.Remove(leaves_[face.Index()]);
        }
    }
    for (const auto& triangle : pending_) {
        const auto id  = triangle.owner_.Index();
        triangles_[id] = triangle;
        tree_.Update(leaves_[id], BoundsOf(triangle));
    }
    return true;
}

}
