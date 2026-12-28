/**
 * @file manifold-soup.cc
 * @brief Publishes welded exact-body tessellations only after checking polygon incidence and
 * contact.
 */

#include "manifold-soup.h"
#include "facets.h"
#include "solid/topo/body.h"
#include "soup/packed-contact.h"
#include "soup/soup.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

namespace XOS::TS::Solid {
namespace {

using Point    = glm::dvec3;
using Index    = std::uint32_t;
using Triangle = glm::uvec3;
using Quad     = std::array<Index, 4>;

/**
 * @brief A removable tessellation diagonal with its original incident triangles.
 */
struct Pairing {
    Index  first_, second_;
    Quad   loop_;
    double score_;
};

/**
 * @brief Rejects a component completely enclosed in another body's material.
 * @details After contact rejection a connected component has constant winding relative
 * to all other closed bodies. Sample one vertex per component, including cavity shells.
 * @param points Welded polygon positions.
 * @param triangles Modeling triangulation from the contact audit.
 * @param ends Exclusive vertex limits in input body order.
 * @return True if every component lies outside all other material.
 */
bool Disjoint(
    std::span<const glm::vec3> points,
    std::span<const Index>     triangles,
    std::span<const Index>     ends) {
    std::vector<Index> parent(points.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Index v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v         = parent[v];
        }
        return v;
    };
    for (std::size_t k = 0; k < triangles.size(); k += 3) {
        const auto a                   = root(triangles[k]);
        parent[root(triangles[k + 1])] = a;
        parent[root(triangles[k + 2])] = a;
    }
    for (Index id = 0; id < points.size(); ++id) {
        if (parent[id] != id) {
            continue;
        }
        const auto  end   = std::ranges::upper_bound(ends, id);
        const auto  first = end == ends.begin() ? 0u : end[-1];
        const Point p(points[id]);
        double      sum = 0.;
        for (std::size_t k = 0; k < triangles.size(); k += 3) {
            if (k % 12288 == 0 && WorkScope::Cancelled()) {
                return false;
            }
            if (triangles[k] >= first && triangles[k] < *end) {
                continue;
            }
            const auto a = Point(points[triangles[k]]) - p, b = Point(points[triangles[k + 1]]) - p,
                       c   = Point(points[triangles[k + 2]]) - p;
            const double x = glm::length(a), y = glm::length(b), z = glm::length(c);
            sum += std::atan2(
                glm::dot(a, glm::cross(b, c)),
                x * y * z + glm::dot(a, b) * z + glm::dot(b, c) * x + glm::dot(c, a) * y);
        }
        if (!(std::abs(sum) < 1.e-5)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Scores convex pairs and preserves the source diagonal on nonplanar quads.
 * @param points Welded coordinates at publication precision.
 * @param loop Perimeter starting at the first endpoint of the shared diagonal.
 * @return Positive rectangularity score or zero to retain both triangles.
 */
double Quality(std::span<const glm::vec3> points, const Quad& loop) {
    const Point  a(points[loop[0]]), b(points[loop[1]]), c(points[loop[2]]), d(points[loop[3]]);
    const auto   left = glm::cross(b - a, c - a), right = glm::cross(c - a, d - a);
    const double alignment = glm::dot(left, right);
    if (!(alignment > 0.98 * glm::length(left) * glm::length(right))) {
        return 0.;
    }
    const auto                 n         = left + right;
    const double               magnitude = glm::length(n);
    double                     score     = 1.;
    const std::array<Point, 4> sides{b - a, c - b, d - c, a - d};
    for (unsigned i = 0; i < 4; ++i) {
        const auto   u = sides[i], v = sides[(i + 1) % 4];
        const double sine =
            glm::dot(glm::cross(u, v), n) / (magnitude * glm::length(u) * glm::length(v));
        if (!(sine > .15)) {
            return 0.;
        }
        score = std::min(score, sine);
    }
    Index split[6];
    if (XOS::TS::Detail::SplitQuad(
            points[loop[0]],
            points[loop[1]],
            points[loop[2]],
            points[loop[3]],
            loop.data(),
            split) != 6 ||
        (split[2] != loop[2] && glm::dot(left, d - a) != 0.)) {
        return 0.;
    }
    return score;
}

/**
 * @brief Pairs triangles within each face after proving every directed edge has exactly one twin.
 * @param tris Welded triangles of one source.
 * @param labels Face ancestry, when supplied by the body.
 * @param points All welded coordinates.
 * @param quads Accumulated four-corner polygons.
 * @param singles Unpaired triangles.
 * @return False for nonmanifold incidence or cancellation.
 */
bool PairFaces(
    std::span<const Triangle>  tris,
    std::span<const Index>     labels,
    std::span<const glm::vec3> points,
    std::vector<Quad>&         quads,
    std::vector<Triangle>&     singles) {
    if (tris.size() % 2 || (!labels.empty() && labels.size() != tris.size())) {
        return false;
    }
    auto                 sides = Detail::Fit::Sides(tris);
    std::vector<Pairing> candidates;
    candidates.reserve(tris.size() / 2);
    for (std::size_t i = 0; i < sides.size(); i += 2) {
        if ((i % 4096 == 0 && WorkScope::Cancelled()) || sides[i].edge_ != sides[i + 1].edge_ ||
            (i && sides[i - 1].edge_ == sides[i].edge_)) {
            return false;
        }
        const auto x = sides[i].use_, y = sides[i + 1].use_;
        const auto a = tris[x / 3], b = tris[y / 3];
        if (a[x % 3] != b[(y + 1) % 3] || b[y % 3] != a[(x + 1) % 3]) {
            return false;
        }
        if (!labels.empty() && labels[x / 3] != labels[y / 3]) {
            continue;
        }
        const Quad loop{a[x % 3], b[(y + 2) % 3], b[y % 3], a[(x + 2) % 3]};
        if (labels.empty()) {
            const Point p(points[loop[0]]);
            if (glm::dot(
                    glm::cross(Point(points[loop[1]]) - p, Point(points[loop[2]]) - p),
                    Point(points[loop[3]]) - p) != 0.) {
                continue;
            }
        }
        const double score = Quality(points, loop);
        if (score > 0.) {
            candidates.push_back({x / 3, y / 3, loop, score});
        }
    }
    std::vector<Detail::Fit::Side>().swap(sides);
    std::sort(candidates.begin(), candidates.end(), [](const Pairing& a, const Pairing& b) {
        if (a.score_ != b.score_) {
            return a.score_ > b.score_;
        }
        return a.first_ != b.first_ ? a.first_ < b.first_ : a.second_ < b.second_;
    });
    std::vector<unsigned char> used(tris.size());
    for (const auto& pair : candidates) {
        if (!used[pair.first_] && !used[pair.second_]) {
            quads.push_back(pair.loop_);
            used[pair.first_] = used[pair.second_] = 1;
        }
    }
    for (std::size_t i = 0; i < tris.size(); ++i) {
        if (!used[i]) {
            singles.push_back(tris[i]);
        }
    }
    return !WorkScope::Cancelled();
}

/**
 * @brief Uses only canonical weld IDs, never proximity, to join charts and pole copies.
 * @param body Exact source.
 * @param points Accumulated packed coordinates.
 * @param quads Accumulated quad loops.
 * @param singles Remaining triangles.
 * @return False if a stream is incomplete, collapsed or inconsistently oriented.
 */
bool Append(
    const Body&             body,
    std::vector<glm::vec3>& points,
    std::vector<Quad>&      quads,
    std::vector<Triangle>&  singles) {
    if (!body || WorkScope::Cancelled()) {
        return false;
    }
    const auto bounds = body.Bounds();
    if (!bounds) {
        return false;
    }
    const double tolerance = std::min(.01, glm::distance(bounds->first, bounds->second) * .0002);
    auto         mesh      = body.Triangulate(tolerance);
    if (!mesh || mesh.triangles_.empty() || mesh.positions_.size() != mesh.weld_.size() ||
        mesh.positions_.size() >= UINT32_MAX - points.size() || !(mesh.deviation_ <= tolerance) ||
        mesh.triangles_.size() > UINT32_MAX / 3 || WorkScope::Cancelled()) {
        return false;
    }
    std::vector<Index> remap(mesh.weld_.size(), UINT32_MAX);
    const auto         center    = body.Centroid();
    double             volume    = 0.;
    std::size_t        processed = 0;
    for (auto& tri : mesh.triangles_) {
        if (processed++ % 4096 == 0 && WorkScope::Cancelled()) {
            return false;
        }
        for (unsigned k = 0; k < 3; ++k) {
            const auto index = tri[k];
            if (index >= mesh.weld_.size() || mesh.weld_[index] >= remap.size()) {
                return false;
            }
            auto&      id = remap[mesh.weld_[index]];
            const auto p  = mesh.positions_[index];
            if (id == UINT32_MAX) {
                id = Index(points.size());
                points.push_back(p);
            } else if (points[id] != p) {
                return false;
            }
            tri[k] = id;
        }
        const Point  a(points[tri.x]), b(points[tri.y]), c(points[tri.z]);
        const auto   n    = glm::cross(b - a, c - a);
        const double area = glm::dot(n, n);
        if (!(area > 0.) || !std::isfinite(area)) {
            return false;
        }
        volume += glm::dot(a - center, n);
    }
    if (!(volume > 0.) || !std::isfinite(volume)) {
        return false;
    }
    std::vector<Index>().swap(remap);
    std::vector<Index>().swap(mesh.weld_);
    std::vector<glm::vec3>().swap(mesh.positions_);
    std::vector<glm::vec3>().swap(mesh.normals_);
    std::vector<glm::vec2>().swap(mesh.uvs_);
    const auto labels = mesh.triangle_faces_.empty() ? body.TriangleFaces()
                                                     : std::span<const Index>(mesh.triangle_faces_);
    return PairFaces(mesh.triangles_, labels, points, quads, singles);
}

}

/**
 * @brief Forwards a single immutable body without copying it.
 * @param body Exact geometry.
 * @param stop Caller cancellation.
 * @return Validated editable mesh or an empty pointer.
 */
std::shared_ptr<Soup> MakeManifoldSoup(const Body& body, std::stop_token stop) {
    return MakeManifoldSoup(std::span(&body, 1), stop);
}

/**
 * @brief Checks the detached polygon candidate in the same precision and diagonal policy as Soup.
 * @param bodies Exact input components.
 * @param stop Caller cancellation.
 * @return All components together or no result.
 */
std::shared_ptr<Soup> MakeManifoldSoup(std::span<const Body> bodies, std::stop_token stop) {
    if (bodies.empty() || stop.stop_requested()) {
        return {};
    }
    try {
        CancelToken            token;
        std::stop_callback     cancel(stop, [&] { token.Cancel(); });
        WorkScope              scope(token);
        std::vector<glm::vec3> points;
        std::vector<Quad>      quads;
        std::vector<Triangle>  singles;
        std::vector<Index>     ends;
        for (const auto& body : bodies) {
            if (!Append(body, points, quads, singles)) {
                return {};
            }
            ends.push_back(Index(points.size()));
        }
        const auto faces   = quads.size() + singles.size();
        const auto corners = 4 * quads.size() + 3 * singles.size();
        if (corners > UINT32_MAX || WorkScope::Cancelled()) {
            return {};
        }
        auto soup = std::make_shared<Soup>(points.size(), 0, 0, 0, 0, corners, faces, faces, 0);
        std::copy(points.begin(), points.end(), soup->Vertices().Data());
        Index next = 0;
        for (std::size_t i = 0; i < faces; ++i) {
            const bool     quad           = i < quads.size();
            const unsigned size           = quad ? 4 : 3;
            soup->FacesVerticesStart()[i] = next;
            soup->FacesVerticesCount()[i] = size;
            for (unsigned j = 0; j < size; ++j) {
                soup->FacesIndices()[next++] = quad ? quads[i][j] : singles[i - quads.size()][j];
            }
        }
        const auto quadCount = quads.size();
        std::vector<Quad>().swap(quads);
        std::vector<Triangle>().swap(singles);
        std::vector<glm::vec3>().swap(points);
        const std::span<const glm::vec3> positions(
            soup->Vertices().Data(), soup->Vertices().Count());
        std::vector<Index> triangles;
        if (WorkScope::Cancelled() || !soup->IsManifoldSurface(true) || WorkScope::Cancelled() ||
            !XOS::TS::Detail::EmbeddedPolygons(
                positions,
                {soup->FacesIndices().Data(), corners},
                quadCount,
                bodies.size() > 1 ? &triangles : nullptr) ||
            (bodies.size() > 1 && !Disjoint(positions, triangles, ends)) ||
            WorkScope::Cancelled()) {
            return {};
        }
        return soup;
    } catch (...) {
        return {};
    }
}

}
