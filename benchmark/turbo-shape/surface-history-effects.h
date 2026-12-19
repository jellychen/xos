/**
 * @file surface-history-effects.h
 * @brief Tests visible edit intent independently of rollback and cross-version agreement.
 */

#ifndef TS_TEST_SURFACE_HISTORY_EFFECTS_H
#define TS_TEST_SURFACE_HISTORY_EFFECTS_H

#include "surface-sample.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace XOS::TS::Test::Effects {

using namespace Surface;

/**
 * @brief Evaluates the fixture's authored position in double precision.
 * @param mesh Input or edited mesh.
 * @param vertex Live vertex.
 * @return Model-space coordinate.
 */
inline glm::dvec3 Position(const Mesh& mesh, Vertex vertex) {
    const auto& p = mesh.GetPosition(vertex);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Rejects any unexpected coordinate, including a wrong handle with the right counts.
 * @param mesh Edited mesh.
 * @param vertex Expected live slot.
 * @param expected Analytic coordinate before rounding to Surface scalar precision.
 */
inline void Expect(const Mesh& mesh, Vertex vertex, glm::dvec3 expected) {
    RequireSurface(
        mesh.Available(vertex) && glm::length(Position(mesh, vertex) - expected) <= 8.e-6,
        "Unexpected vertex position");
}

/**
 * @brief Computes the arithmetic mean of the original corners.
 * @param mesh Input mesh.
 * @param face Original polygon.
 * @return Center used by face and subdivision tools.
 */
inline glm::dvec3 Mean(const Mesh& mesh, Face face) {
    glm::dvec3 sum(0);
    for (auto v : mesh.Vertices(face)) {
        sum += Position(mesh, v);
    }
    return sum / double(mesh.Valence(face));
}

/**
 * @brief Computes a unit normal from a translated double-precision polygon fan.
 * @param mesh Input mesh.
 * @param face Oriented original polygon.
 * @return Expected outward displacement direction.
 */
inline glm::dvec3 Direction(const Mesh& mesh, Face face) {
    const auto center = Mean(mesh, face);
    glm::dvec3 area(0);
    for (auto h : mesh.Halfedges(face)) {
        area += glm::cross(
            Position(mesh, mesh.FromVertex(h)) - center, Position(mesh, mesh.ToVertex(h)) - center);
    }
    return glm::normalize(area);
}

/**
 * @brief Checks a deleted patch by the surviving labels, independent of slot compaction.
 * @param a Original mesh with identity labels.
 * @param b Deleted or compacted result.
 * @param op Vertex, edge, face or compacting face removal.
 * @param seed Determines the original selection.
 */
inline void Removal(const Mesh& a, const Mesh& b, std::string_view op, unsigned seed) {
    const Vertex      v(seed % a.VerticesSize());
    const Edge        e(seed % a.EdgesSize());
    const Face        f(seed % a.FacesSize());
    std::vector<bool> keep(a.FacesSize(), true);
    if (op == "vertex-delete") {
        for (auto face : a.Faces(v)) {
            keep[face.Index()] = false;
        }
    } else if (op == "edge-delete") {
        for (int i : {0, 1}) {
            auto face = a.GetFace(e, i);
            if (face.IsValid()) {
                keep[face.Index()] = false;
            }
        }
    } else {
        keep[f.Index()] = false;
    }
    const auto vertices = b.GetVertexProperty<uint32_t>("v:sample");
    const auto faces    = b.GetFaceProperty<uint32_t>("f:sample");
    const auto base     = (seed + 1) * 65537u;
    for (auto vertex : b.Vertices()) {
        const Vertex old(vertices[vertex] - base);
        RequireSurface(
            a.Available(old) && a.GetPosition(old) == b.GetPosition(vertex),
            "Deletion changed surviving point");
    }
    for (auto face : b.Faces()) {
        const Face old(faces[face] - base);
        RequireSurface(a.Available(old) && keep[old.Index()], "Deleted an unintended face");
        keep[old.Index()] = false;
        RequireSurface(a.Valence(old) == b.Valence(face), "Removal changed retained face valence");
        for (auto h : b.Halfedges(face)) {
            const Vertex u(vertices[b.FromVertex(h)] - base), w(vertices[b.ToVertex(h)] - base);
            const auto   prior = a.FindHalfedge(u, w);
            RequireSurface(
                prior.IsValid() && a.GetFace(prior) == old, "Removal changed retained winding");
        }
    }
    RequireSurface(
        std::none_of(keep.begin(), keep.end(), [](bool value) { return value; }),
        "Lost a retained face");
    if (op == "compact") {
        RequireSurface(
            b.VerticesCount() == b.VerticesSize() && b.EdgesCount() == b.EdgesSize() &&
                b.FacesCount() == b.FacesSize(),
            "Compaction left deleted slots");
    }
}

/**
 * @brief Predicts rail membership through opposite edges and checks midpoint attributes.
 * @param a Original cage.
 * @param b Cut result.
 * @param start Selected undirected edge.
 * @param ring Also expect the full opposite-edge strip and one chord per traversed face.
 */
inline void Rails(const Mesh& a, const Mesh& b, Edge start, bool ring) {
    const auto                         uv      = a.GetVertexProperty<glm::vec2>("v:topo:uv");
    const auto                         color   = a.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto                         corners = a.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto                         tex     = b.GetVertexProperty<glm::vec2>("v:topo:uv");
    const auto                         paint   = b.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto                         chart   = b.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto                         labels  = a.GetEdgeProperty<uint32_t>("e:sample");
    const auto                         result  = b.GetEdgeProperty<uint32_t>("e:sample");
    std::vector<Vertex>                mid(a.EdgesSize());
    std::vector<Edge>                  todo{start};
    std::vector<std::pair<Edge, Edge>> chords;
    size_t                             count = 0;
    while (!todo.empty()) {
        const auto e = todo.back();
        todo.pop_back();
        if (mid[e.Index()].IsValid()) {
            continue;
        }
        const auto u = a.GetVertex(e, 0), v = a.GetVertex(e, 1);
        Vertex     m;
        for (auto neighbor : b.Vertices(u)) {
            if (neighbor.Index() >= a.VerticesSize() && b.FindHalfedge(neighbor, v).IsValid()) {
                RequireSurface(!m.IsValid(), "Ambiguous midpoint");
                m = neighbor;
            }
        }
        RequireSurface(m.IsValid() && !b.FindHalfedge(u, v).IsValid(), "Wrong split rail");
        mid[e.Index()] = m;
        ++count;
        Expect(b, m, .5 * (Position(a, u) + Position(a, v)));
        RequireSurface(
            glm::length(tex[m] - .5f * (uv[u] + uv[v])) < 1.e-5f &&
                glm::length(paint[m] - .5f * (color[u] + color[v])) < 1.e-5f,
            "Incorrect midpoint UV or color");
        for (int i : {0, 1}) {
            const auto h     = a.GetHalfedge(e, i);
            const auto first = b.FindHalfedge(a.FromVertex(h), m);
            RequireSurface(
                first.IsValid() && result[b.GetEdge(first)] == labels[e], "Lost split edge tag");
            if (a.IsBoundary(h)) {
                continue;
            }
            const auto mean = .5f * (corners[h] + corners[a.PrevHalfedge(h)]);
            RequireSurface(
                glm::length(chart[first] - mean) < 1.e-5f, "Mixed the two sides of a UV seam");
            if (ring) {
                const auto other = a.GetEdge(a.NextHalfedge(a.NextHalfedge(h)));
                if (!mid[other.Index()].IsValid()) {
                    chords.emplace_back(e, other);
                    todo.push_back(other);
                }
            }
        }
    }
    for (const auto& [a0, a1] : chords) {
        RequireSurface(
            b.FindHalfedge(mid[a0.Index()], mid[a1.Index()]).IsValid(),
            "Chord not across opposite rails");
    }
    RequireSurface(
        b.VerticesCount() == a.VerticesCount() + count &&
            b.FacesCount() == a.FacesCount() + chords.size() &&
            b.EdgesCount() == a.EdgesCount() + count + chords.size(),
        "Unexpected strip length");
}

/**
 * @brief Measures the cap thickness against each original side support line.
 * @param a Source cage.
 * @param b Result with a cap and one quad per selected side.
 * @param face Single selected polygon.
 * @param inset True for inset, false for normal extrusion.
 */
inline void Cap(const Mesh& a, const Mesh& b, Face face, bool inset) {
    const auto n = Direction(a, face);
    RequireSurface(
        b.Available(face) && a.Valence(face) == b.Valence(face) &&
            b.FacesCount() == a.FacesCount() + a.Valence(face) &&
            b.VerticesCount() == a.VerticesCount() + a.Valence(face),
        "Wrong number of walls");
    for (auto h : a.Halfedges(face)) {
        const auto v = a.ToVertex(h);
        Vertex     moved;
        for (auto candidate : b.Vertices(v)) {
            if (candidate.Index() >= a.VerticesSize()) {
                RequireSurface(!moved.IsValid(), "Multiple cap spokes");
                moved = candidate;
            }
        }
        RequireSurface(
            moved.IsValid() && b.FindHalfedgePointTo(face, moved).IsValid(), "Missing cap spoke");
        const auto delta = Position(b, moved) - Position(a, v);
        if (inset) {
            RequireSurface(std::abs(glm::dot(delta, n)) < 8.e-6, "Inset left face plane");
            for (auto side : {h, a.NextHalfedge(h)}) {
                const auto edge   = Position(a, a.ToVertex(side)) - Position(a, a.FromVertex(side));
                const auto inward = glm::normalize(glm::cross(n, edge));
                RequireSurface(
                    std::abs(glm::dot(delta, inward) - .005) < 8.e-6, "Wrong inset width");
            }
        } else {
            RequireSurface(
                glm::length(delta - .0625 * n) < 8.e-6, "Wrong extrusion direction or height");
        }
    }
}

/**
 * @brief Verifies positions of all original, edge and face points against subdivision rules.
 * @param a Coarse input.
 * @param b Refined mesh.
 * @param smooth Catmull-Clark when enabled, otherwise piecewise linear.
 */
inline void Subdivision(const Mesh& a, const Mesh& b, bool smooth) {
    std::vector<glm::dvec3> centers(a.FacesSize());
    for (auto face : a.Faces()) {
        centers[face.Index()] = Mean(a, face);
    }
    for (auto v : a.Vertices()) {
        auto p = Position(a, v);
        if (smooth && a.IsBoundary(v)) {
            const auto h = a.GetHalfedge(v);
            p            = .75 * p +
                .125 * (Position(a, a.ToVertex(h)) + Position(a, a.FromVertex(a.PrevHalfedge(h))));
        } else if (smooth) {
            glm::dvec3   f(0), r(0);
            const double n = a.Valence(v);
            for (auto face : a.Faces(v)) {
                f += centers[face.Index()] / n;
            }
            for (auto w : a.Vertices(v)) {
                r += (p + Position(a, w)) / (2 * n);
            }
            p = (f + 2. * r + (n - 3.) * p) / n;
        }
        Expect(b, v, p);
    }
    size_t slot = a.VerticesSize(), faces = 0;
    for (auto edge : a.Edges()) {
        const auto u = a.GetVertex(edge, 0), v = a.GetVertex(edge, 1);
        auto       p = .5 * (Position(a, u) + Position(a, v));
        if (smooth && !a.IsBoundary(edge)) {
            p = .5 * p +
                .25 * (centers[a.GetFace(edge, 0).Index()] + centers[a.GetFace(edge, 1).Index()]);
        }
        const Vertex m(slot++);
        Expect(b, m, p);
        RequireSurface(
            b.FindHalfedge(u, m).IsValid() && b.FindHalfedge(v, m).IsValid(),
            "Wrong subdivision edge");
    }
    for (auto face : a.Faces()) {
        if (!smooth && a.Valence(face) == 3) {
            faces += 4;
        } else {
            const Vertex c(slot++);
            Expect(b, c, centers[face.Index()]);
            for (auto h : a.Halfedges(face)) {
                const Vertex mid(a.VerticesSize() + a.GetEdge(h).Index());
                RequireSurface(b.FindHalfedge(mid, c).IsValid(), "Missing subdivision spoke");
            }
            faces += a.Valence(face);
        }
    }
    RequireSurface(b.VerticesCount() == slot && b.FacesCount() == faces, "Wrong refinement counts");
}

/**
 * @brief Checks the triangle partition of each original polygon without prescribing diagonals.
 * @param a Original polygon surface.
 * @param b Triangular result.
 */
inline void Triangles(const Mesh& a, const Mesh& b) {
    std::vector<unsigned> children(a.FacesSize());
    for (auto f : b.Faces()) {
        RequireSurface(b.Valence(f) == 3, "Unsplit polygon");
        const auto h = b.GetHalfedge(f);
        Face       owner;
        for (auto candidate : a.Faces(b.ToVertex(h))) {
            if (a.FindHalfedgePointTo(candidate, b.FromVertex(h)).IsValid() &&
                a.FindHalfedgePointTo(candidate, b.ToVertex(b.NextHalfedge(h))).IsValid()) {
                RequireSurface(!owner.IsValid(), "Ambiguous child triangle");
                owner = candidate;
            }
        }
        RequireSurface(owner.IsValid(), "Triangle bridges different parent polygons");
        ++children[owner.Index()];
    }
    for (auto face : a.Faces()) {
        RequireSurface(
            children[face.Index()] + 2 == a.Valence(face), "Wrong triangle count in polygon");
        for (auto h : a.Halfedges(face)) {
            const auto retained = b.FindHalfedge(a.FromVertex(h), a.ToVertex(h));
            RequireSurface(
                retained.IsValid() && !b.IsBoundary(retained), "Triangulation lost a side");
        }
    }
}

/**
 * @brief Checks the effect of the exact selection used by the 23 history operations.
 * @param a Original mesh.
 * @param b Result after the public edit.
 * @param name Operation name in the deterministic corpus.
 * @param seed Fixture and selection seed.
 * @param target Explicit halfedge or edge for operations choosing a legal candidate.
 */
inline void
Verify(const Mesh& a, const Mesh& b, std::string_view name, unsigned seed, uint32_t target) {
    const Vertex   v(seed % a.VerticesSize());
    const Edge     e(seed % a.EdgesSize());
    const Halfedge h(seed % a.HalfedgesSize());
    const Face     f(seed % a.FacesSize());
    if (name == "delete" || name == "compact" || name == "vertex-delete" || name == "edge-delete") {
        return Removal(a, b, name, seed);
    }
    if (name == "catmull" || name == "linear") {
        return Subdivision(a, b, name == "catmull");
    }
    const Halfedge collapsed(target);
    const bool     contraction = name == "collapse";
    const auto     shift       = glm::dvec3(.001, -.002, .003);
    for (auto item : a.Vertices()) {
        if (contraction && item == a.FromVertex(collapsed)) {
            RequireSurface(b.IsDeleted(item), "Wrong collapse endpoint");
            continue;
        }
        auto expected = Position(a, item);
        if (name == "transform") {
            expected += glm::dvec3(.125, -.25, .5);
        } else if (name == "move" && item == v) {
            expected += glm::dvec3(.002, -.003, .001);
        } else if (
            (name == "vertex-transform" && item == v) ||
            (name == "edge-transform" &&
             (item == a.GetVertex(e, 0) || item == a.GetVertex(e, 1)))) {
            expected += shift;
        }
        Expect(b, item, expected);
    }

    if (name == "edge-split" || name == "slant-split" || name == "ring-cut") {
        Rails(a, b, name == "slant-split" ? a.GetEdge(h) : e, name == "ring-cut");
    } else if (name == "extrude" || name == "inset") {
        Cap(a, b, f, name == "inset");
    } else if (name == "triangulate") {
        Triangles(a, b);
    } else if (name == "face-split" || name == "center-offset") {
        const Vertex center(a.VerticesSize());
        auto         p = Mean(a, f);
        if (name == "center-offset") {
            p += .03125 * Direction(a, f);
        }
        Expect(b, center, p);
        RequireSurface(
            b.FacesCount() + 1 == a.FacesCount() + a.Valence(f) &&
                b.Valence(center) == a.Valence(f),
            "Unexpected fan size");
        for (auto corner : a.Vertices(f)) {
            RequireSurface(b.FindHalfedge(corner, center).IsValid(), "Missing fan spoke");
        }
    } else if (name == "connect") {
        const auto side = a.GetHalfedge(f);
        const auto to   = a.ToVertex(a.NextHalfedge(a.NextHalfedge(side)));
        RequireSurface(
            b.FindHalfedge(a.ToVertex(side), to).IsValid() && b.FacesCount() == a.FacesCount() + 1,
            "Missing selected diagonal");
    } else if (contraction) {
        const auto from = a.FromVertex(collapsed), to = a.ToVertex(collapsed);
        RequireSurface(
            b.VerticesCount() + 1 == a.VerticesCount() && b.FacesCount() + 2 == a.FacesCount(),
            "Wrong contraction size");
        for (auto neighbor : a.Vertices(from)) {
            RequireSurface(
                neighbor == to || b.FindHalfedge(to, neighbor).IsValid(),
                "Lost collapsed neighbor");
        }
    } else if (name == "flip" || name == "dissolve") {
        const auto side = a.GetHalfedge(Edge(target), 0);
        const auto w    = a.ToVertex(a.NextHalfedge(side));
        const auto u    = a.ToVertex(a.NextHalfedge(a.OppositeHalfedge(side)));
        RequireSurface(
            !b.FindHalfedge(a.FromVertex(side), a.ToVertex(side)).IsValid(),
            "Old diagonal remained");
        if (name == "flip") {
            RequireSurface(
                b.FindHalfedge(w, u).IsValid() && a.EdgesCount() == b.EdgesCount(),
                "Wrong flipped diagonal");
        } else {
            const auto boundary = b.FindHalfedge(a.ToVertex(side), w);
            RequireSurface(
                boundary.IsValid() && b.Valence(b.GetFace(boundary)) == 4 &&
                    b.FacesCount() + 1 == a.FacesCount(),
                "Dissolve missed the selected pair");
        }
    } else {
        RequireSurface(
            a.VerticesSize() == b.VerticesSize() && a.FacesSize() == b.FacesSize() &&
                a.HalfedgesSize() == b.HalfedgesSize(),
            "Fixed-topology edit changed element counts");
        for (auto side : a.Halfedges()) {
            RequireSurface(
                a.ToVertex(side) == b.ToVertex(side) && a.GetFace(side) == b.GetFace(side) &&
                    a.NextHalfedge(side) == b.NextHalfedge(side),
                "Fixed-topology edit changed connections");
        }
        if (name == "attributes") {
            RequireSurface(
                b.GetVertexProperty<uint32_t>("v:sample")[v] == 17 &&
                    b.GetEdgeProperty<uint32_t>("e:sample")[e] == 23 &&
                    b.GetHalfedgeProperty<uint32_t>("h:sample")[h] == 29 &&
                    b.GetFaceProperty<uint32_t>("f:sample")[f] == 31,
                "Changed wrong properties");
        } else {
            RequireSurface(
                name == "move" || name == "transform" || name == "vertex-transform" ||
                    name == "edge-transform",
                "History effect missing");
        }
    }
}

}

#endif
