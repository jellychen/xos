/**
 * @file knife-embed.cc
 * @brief Inserts shared edge crossings, planar junctions and interpolated face attributes.
 */

#include "knife-plan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps::Detail {

namespace {

using Vector  = glm::dvec3;
using Network = std::vector<FaceEdgeNetEdge>;

/**
 * @brief Computes the signed squared-unit area in the source face plane.
 * @param a First direction.
 * @param b Second direction.
 * @param normal Unit face normal.
 * @return Oriented parallelogram area.
 */
double Cross(Vector a, Vector b, Vector normal) {
    return glm::dot(glm::cross(a, b), normal);
}

/**
 * @brief Tests whether a point projects onto a finite segment within the weld distance.
 * @param p Test point.
 * @param a First endpoint.
 * @param b Last endpoint.
 * @param tolerance Absolute model-space distance.
 * @return True inside the closed segment neighborhood.
 */
bool OnSegment(Vector p, Vector a, Vector b, double tolerance) {
    const Vector edge = b - a;
    const double t    = std::clamp(glm::dot(edge, p - a) / glm::dot(edge, edge), 0., 1.);
    return glm::length(p - a - t * edge) <= tolerance;
}

/**
 * @brief Inserts a point on a boundary once, including on the opposite face of a seam.
 * @param mesh Private version.
 * @param face Face ring to search.
 * @param point Desired intersection.
 * @param tolerance Coincidence distance.
 * @param precise Original double positions of vertices appended in this transaction.
 * @param inside Interior nodes created for this polygon.
 * @return Handle shared by all segments meeting at this location.
 */
Vertex Node(
    Mesh&                mesh,
    Face                 face,
    Vector               point,
    double               tolerance,
    std::vector<Vector>& precise,
    std::vector<Vertex>& inside) {
    /*
     * A shared crossing is computed in double but stored once in Scalar.
     * On a fine grid its rounding error can exceed a face-relative weld
     * distance. Reuse exactly equal stored positions without enlarging
     * the tolerance for distinct representable corners.
     */
    const auto base     = mesh.VerticesSize() - precise.size();
    const auto position = [&](Vertex v) {
        return v.Index() < base ? Position(mesh, v) : precise[v.Index() - base];
    };
    const auto stored = Vector(glm::vec<3, Scalar>(point));
    const auto same   = [&](Vertex v) {
        const auto difference = point - position(v);
        return glm::dot(difference, difference) <= tolerance * tolerance ||
               Position(mesh, v) == stored;
    };
    Halfedge split;
    for (auto side : mesh.Halfedges(face)) {
        const auto v = mesh.ToVertex(side);
        if (same(v)) {
            return v;
        }
        if (OnSegment(point, position(mesh.FromVertex(side)), position(v), tolerance)) {
            split = side;
        }
    }
    for (auto v : inside) {
        if (same(v)) {
            return v;
        }
    }
    if (split.IsValid()) {
        const auto a    = position(mesh.FromVertex(split));
        const auto edge = position(mesh.ToVertex(split)) - a;
        const auto t = glm::dot(point - a, edge) / glm::dot(edge, edge);
        if (!(t > 0 && t < 1)) return {};
        point = a + edge * t;
        // A rounded endpoint must reuse the existing fan, never split a zero-length edge.
        const auto rounded = Vector(glm::vec<3, Scalar>(point));
        for (auto v : {mesh.FromVertex(split), mesh.ToVertex(split)}) {
            if (Position(mesh, v) == rounded) return v;
        }
    }
    const auto vertex = mesh.AddVertex(Point(point.x, point.y, point.z));
    if (vertex.Index() != base + precise.size()) {
        return {};
    }
    precise.push_back(point);
    if (split.IsValid()) {
        if (!mesh.InsertVertex(split, vertex).IsValid()) return {};
    } else {
        inside.push_back(vertex);
    }
    return vertex;
}

/**
 * @brief Transfers a source chart at an interior point to every incident corner.
 * @param source Unmodified input with the original triangulation.
 * @param mesh Candidate with all new halfedges linked.
 * @param v Interior intersection vertex.
 * @param triangles Triangles of its original polygon.
 * @return True when a containing triangle is found.
 */
bool Interpolate(const Mesh& source, Mesh& mesh, Vertex v, std::span<const Triangle> triangles) {
    const auto p = Position(mesh, v);
    for (const auto& triangle : triangles) {
        const auto [i, j, k] = triangle.vertices_;
        const auto   a       = Position(source, i);
        const auto   u = Position(source, j) - a, w = Position(source, k) - a;
        const auto   n       = glm::cross(u, w);
        const double squared = glm::dot(n, n);
        const double y       = Cross(p - a, w, n) / squared;
        const double z       = Cross(u, p - a, n) / squared;
        const double x       = 1 - y - z;
        if (!(std::min({x, y, z}) >= -2.e-5)) {
            continue;
        }
        const auto nearest = x >= y && x >= z ? i : (y >= z ? j : k);
        mesh.CopyVertexCustomProperties(nearest, v);
        if (auto origins = mesh.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil)) {
            const std::array<Base::VertexStencil, 3> corners{origins[i], origins[j], origins[k]};
            const std::array factors{std::max(0.0, x), std::max(0.0, y), std::max(0.0, z)};
            origins.Set(v, Base::VertexStencil::Blend(corners, factors));
        }
        const auto blend = [&](auto a, auto b, auto c) {
            return a * float(x) + b * float(y) + c * float(z);
        };
        if (auto uv = mesh.GetVertexProperty<glm::vec2>("v:topo:uv")) {
            uv.Set(v, blend(uv[i], uv[j], uv[k]));
        }
        if (auto color = mesh.GetVertexProperty<glm::vec3>("v:topo:color")) {
            color.Set(v, blend(color[i], color[j], color[k]));
        }
        if (auto uv = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv")) {
            const auto original = source.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
            const auto value    = [&](Vertex corner) {
                for (auto h : source.Halfedges(triangle.owner_)) {
                    if (source.ToVertex(h) == corner) {
                        return original[h];
                    }
                }
                return glm::vec2(0);
            };
            const auto valueAtPoint = blend(value(i), value(j), value(k));
            for (auto h : mesh.Halfedges(v)) {
                uv.Set(mesh.OppositeHalfedge(h), valueAtPoint);
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Completes a stroke ending inside the face with a visible chord to the perimeter.
 * @param mesh Candidate geometry before edge insertion.
 * @param face Original face ring with boundary points already inserted.
 * @param vertex Dangling end of the drawn stroke.
 * @param normal Unit face normal.
 * @param network Existing segments, extended on success.
 * @param outward Optional half-plane constraint for one end of a closed island.
 * @return False when no crossing-free continuation exists.
 */
bool Connect(
    const Mesh& mesh,
    Face        face,
    Vertex      vertex,
    Vector      normal,
    Network&    network,
    Vector      outward = Vector(0)) {
    const auto p    = Position(mesh, vertex);
    double     best = std::numeric_limits<double>::infinity();
    Vertex     target;
    for (auto corner : mesh.Vertices(face)) {
        const auto   d      = Position(mesh, corner) - p;
        const double square = glm::dot(d, d);
        if (square >= best || glm::dot(d, outward) < 0) {
            continue;
        }
        const auto blocked = [&](Vertex a, Vertex b) {
            if (a == vertex || b == vertex) {
                return a == corner || b == corner;
            }
            if (a == corner || b == corner) {
                return false;
            }
            const auto   q = Position(mesh, a) - p, e = Position(mesh, b) - Position(mesh, a);
            const double det = Cross(d, e, normal);
            if (det == 0) {
                return Cross(q, d, normal) == 0;
            }
            const double t = Cross(q, e, normal) / det, u = Cross(q, d, normal) / det;
            return t >= 0 && t <= 1 && u >= 0 && u <= 1;
        };
        bool valid = true;
        for (auto h : mesh.Halfedges(face)) {
            if (blocked(mesh.FromVertex(h), mesh.ToVertex(h))) {
                valid = false;
                break;
            }
        }
        if (valid && std::none_of(network.begin(), network.end(), [&](auto edge) {
                return blocked(edge.first_, edge.second_);
            })) {
            target = corner;
            best   = square;
        }
    }
    if (!target.IsValid()) {
        return false;
    }
    network.push_back({vertex, target});
    return true;
}

/**
 * @brief Resolves crossings into common nodes and joins simple interior endpoints.
 * @param mesh Candidate surface.
 * @param face Current polygon.
 * @param segments Clipped centerlines.
 * @param normal Unit face normal.
 * @param tolerance Absolute welding tolerance.
 * @param precise Unrounded positions shared by adjacent polygons in this transaction.
 * @param inside Interior points that need attribute interpolation.
 * @param network Unique segments to insert.
 * @return False on a collapsed segment or an unreachable endpoint.
 */
bool Arrange(
    Mesh&                    mesh,
    Face                     face,
    std::span<const Segment> segments,
    Vector                   normal,
    double                   tolerance,
    std::vector<Vector>&     precise,
    std::vector<Vertex>&     inside,
    Network&                 network,
    CutEdges*                edges) {
    /*
     * Split retraced segments at both overlap endpoints. Duplicate subedges
     * must be removed before counting degrees of interior stroke endpoints.
     */
    std::vector<double> knots;
    knots.reserve(segments.size() + 1);
    for (const auto& line : segments) {
        const auto   direction = line[1] - line[0];
        const double length    = glm::length(direction);
        if (!(length > tolerance)) {
            return false;
        }
        knots = {0, 1};
        for (const auto& other : segments) {
            const auto   offset = other[0] - line[0], delta = other[1] - other[0];
            const double det = Cross(direction, delta, normal);
            if (&other == &line) {
                continue;
            }
            if (std::abs(det) <= tolerance * length &&
                std::abs(Cross(offset, direction, normal)) <= tolerance * length) {
                for (auto endpoint : other) {
                    const double t = glm::dot(endpoint - line[0], direction) / (length * length);
                    if (t > 0 && t < 1) {
                        knots.push_back(t);
                    }
                }
                continue;
            }
            if (det == 0) {
                continue;
            }
            const double t = Cross(offset, delta, normal) / det,
                         u = Cross(offset, direction, normal) / det;
            if (t > 0 && t < 1 && u >= 0 && u <= 1) {
                knots.push_back(t);
            }
        }
        std::sort(knots.begin(), knots.end());
        Vertex previous;
        double last = -1;
        for (const double t : knots) {
            if ((t - last) * length <= tolerance) {
                continue;
            }
            const auto v = Node(mesh, face, line[0] + t * direction, tolerance, precise, inside);
            if (!v.IsValid()) {
                return false;
            }
            if (previous.IsValid()) {
                if (previous == v) {
                    return false;
                }
                if (!mesh.FindHalfedge(previous, v).IsValid()) {
                    network.push_back({previous, v});
                }
            }
            last     = t;
            previous = v;
        }
    }
    if (network.size() > 1) {
        const auto key = [](const FaceEdgeNetEdge& edge) {
            return std::minmax(edge.first_, edge.second_);
        };
        std::sort(network.begin(), network.end(), [&](const auto& a, const auto& b) {
            return key(a) < key(b);
        });
        network.erase(
            std::unique(
                network.begin(),
                network.end(),
                [&](const auto& a, const auto& b) { return key(a) == key(b); }),
            network.end());
    }
    // Record after crossing subdivision and deduplication, before adding support chords.
    if (edges) {
        for (const auto& edge : network) {
            edges->push_back({edge.first_.Index(), edge.second_.Index()});
        }
    }
    bool island = inside.size() >= 3 && inside.size() == network.size();
    for (auto v : inside) {
        const auto degree = std::count_if(network.begin(), network.end(), [&](auto edge) {
            return edge.first_ == v || edge.second_ == v;
        });
        island            = island && degree == 2;
        if (degree == 1 && !Connect(mesh, face, v, normal, network)) {
            return false;
        }
    }
    /*
     * Connect opposite extremes of an isolated outline. The second axis is
     * oriented by the source face so equal horizontal coordinates break ties
     * consistently when the wire is projected through the back of a solid.
     */
    if (island) {
        const Vector seed = std::abs(normal.x) < .9 ? Vector(1, 0, 0) : Vector(0, 1, 0);
        const Vector x    = glm::normalize(seed - normal * glm::dot(seed, normal));
        const Vector y    = glm::cross(normal, x);
        const auto [low, high] =
            std::minmax_element(inside.begin(), inside.end(), [&](Vertex a, Vertex b) {
                const auto   d    = Position(mesh, a) - Position(mesh, b);
                const double span = glm::dot(d, x);
                return span == 0 ? glm::dot(d, y) < 0 : span < 0;
            });
        const size_t original = network.size();
        if (!Connect(mesh, face, *low, normal, network, -x) ||
            !Connect(mesh, face, *high, normal, network, x)) {
            network.resize(original);
        }
    }
    return true;
}

}

/**
 * @brief Stages all cuts using each original face's chart and directed perimeter.
 * @param source Unmodified mesh.
 * @param candidate Private candidate.
 * @param plan Intervals indexed by owning polygon.
 * @param triangles Original triangulation before any edge splits.
 * @return True only when all requested segments are embedded and at least one face split.
 */
bool Embed(
    const Mesh&               source,
    Mesh&                     candidate,
    const Plan&               plan,
    std::span<const Triangle> triangles,
    CutEdges* edges) {
    /*
     * Contact tessellation emits one contiguous run per live face. Search only
     * for affected charts and reuse staging buffers across the stroke.
     */
    Network             network;
    std::vector<Segment> interior;
    std::vector<Vertex> inside;
    std::vector<Vector> precise;
    precise.reserve(plan.size() + 1);
    for (const auto& [index, segments] : plan) {
        const Face face(index);
        const auto first = std::lower_bound(
            triangles.begin(), triangles.end(), face, [](const Triangle& triangle, Face key) {
                return triangle.owner_ < key;
            });
        if (first == triangles.end() || first->owner_ != face) {
            return false;
        }
        auto last = first + 1;
        while (last != triangles.end() && last->owner_ == face) {
            ++last;
        }
        const std::span<const Triangle> chart(first, last);
        const auto [i, j, k] = chart.front().vertices_;
        const auto a         = Position(source, i);
        const auto normal =
            glm::normalize(glm::cross(Position(source, j) - a, Position(source, k) - a));
        double scale = 0, deviation = 0;
        for (auto v : source.Vertices(face)) {
            const auto d = Position(source, v) - a;
            scale        = std::max(scale, glm::length(d));
            deviation    = std::max(deviation, std::abs(glm::dot(normal, d)));
        }
        const double tolerance =
            scale * std::max(1.e-10, 4. * std::numeric_limits<Scalar>::epsilon());
        if (deviation > tolerance) {
            return false;
        }
        // A projected stroke can clip to just a fraction of a coincident side.
        // Compare against the immutable ring before Node splits any shared edge.
        // Keep the adjoining interior chord: it owns the actual landing point.
        interior.clear();
        for (const auto& line : segments) {
            bool onRim = false;
            for (auto side : source.Halfedges(face)) {
                const auto start = Position(source, source.FromVertex(side));
                const auto end   = Position(source, source.ToVertex(side));
                if (OnSegment(line[0], start, end, tolerance) &&
                    OnSegment(line[1], start, end, tolerance)) {
                    onRim = true;
                    break;
                }
            }
            if (!onRim) {
                interior.push_back(line);
            }
        }
        if (interior.empty()) {
            continue;
        }
        network.clear();
        inside.clear();
        if (!Arrange(candidate, face, interior, normal, tolerance, precise, inside, network, edges)) {
            return false;
        }
        if (network.empty()) {
            continue;
        }
        /*
         * A single clipped chord between two perimeter corners has exactly
         * two children. InsertEdge transfers both face and seam properties.
         */
        if (inside.empty() && network.size() == 1) {
            const auto& chord  = network.front();
            const auto  before = candidate.FacesCount();
            if (chord.first_ == chord.second_ ||
                candidate.FindEdge(chord.first_, chord.second_).IsValid() ||
                !candidate.InsertEdge(face, chord.first_, chord.second_).IsValid() ||
                candidate.FacesCount() != before + 1) {
                return false;
            }
            continue;
        }
        if (!StageNet(&candidate, face, network)) {
            return false;
        }
        for (const auto& edge : network) {
            if (!candidate.FindHalfedge(edge.first_, edge.second_).IsValid()) {
                return false;
            }
        }
        for (auto v : inside) {
            if (!Interpolate(source, candidate, v, chart)) {
                return false;
            }
        }
    }
    return candidate.FacesCount() > source.FacesCount();
}

}
