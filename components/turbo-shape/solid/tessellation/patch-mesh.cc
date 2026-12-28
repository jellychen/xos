/**
 * @file patch-mesh.cc
 * @brief Welds spline grids to planar fills and audits the actual packed solid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-tile.h"
#include "planar-mesh.h"
#include "profile-mesh.h"
#include "wall-grid.h"
#include "solid/topo/patch-shell.h"
#include "solid/topo/shell-audit.h"
#include "solid/topo/wall-trim.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point                 = glm::dvec3;
using Indices               = std::vector<std::uint32_t>;
constexpr unsigned kMissing = UINT32_MAX;

/**
 * @brief Evaluates a seam once and uses the exact topological vertices at both ends.
 * @param shell Immutable solid topology.
 * @param tiles Aligned sampling grids.
 * @param options Chord and allocation limits.
 * @param seams Output shared positions and edge indices.
 * @return False for a missing parameter or an unsupported seam.
 */
bool Trace(
    const Boundary&               shell,
    const std::vector<PatchTile>& tiles,
    const TessellationOptions&    options,
    Seams&                        seams) {
    const auto& g = *shell.geometry_;
    seams.points_ = shell.vertices_;
    seams.edges_.resize(shell.edges_.size());
    for (unsigned e = 0; e < shell.edges_.size(); ++e) {
        const auto pair = shell.edges_[e];
        const auto use  = g.sides_[pair.x] < 4 ? pair.x : pair.y;
        auto&      edge = seams.edges_[e];
        edge.push_back(shell.uses_[pair.x].vertex_);
        if (g.sides_[use] < 4) {
            const auto line = SideLine(shell, tiles, use);
            if (line.size() < 2) {
                return false;
            }
            const auto& map = g.maps_[use];
            const auto  a = map.nodes_.front(), b = map.nodes_.back();
            edge.reserve(line.size());
            for (std::size_t j = 1; j + 1 < line.size(); ++j) {
                const auto t = EdgeParameter(shell, use, line[b.y > a.y ? j : line.size() - 1 - j]);
                if (!t) {
                    return false;
                }
                const auto p = shell.EdgePoint(e, (*t - a.x) / (b.x - a.x));
                if (!p) {
                    return false;
                }
                edge.push_back(unsigned(seams.points_.size()));
                seams.points_.push_back(*p);
            }
        } else if (g.sides_[pair.x] == kProfileBase || g.sides_[pair.y] == kProfileBase) {
            if (std::min(g.sides_[pair.x], g.sides_[pair.y]) != 4) {
                return false;
            }
        } else if (g.curves_[e] && g.curves_[e]->Controls().size() != 2) {
            const bool planar = g.sides_[pair.x] == 4 && g.sides_[pair.y] == 4;
            if ((!planar && std::max(g.sides_[pair.x], g.sides_[pair.y]) < kProfileArc) ||
                !TraceProfile(*g.curves_[e], edge, seams, options)) {
                return false;
            }
        }
        edge.push_back(shell.uses_[pair.y].vertex_);
    }
    return true;
}

/**
 * @brief Maps one complete tensor side to its canonical seam indices.
 * @param tile Candidate tensor grid.
 * @param g Validated parameter maps.
 * @param use Directed edge on this side.
 * @param forward Whether its parameters increase with the shared edge.
 * @param edge Weld IDs of the edge.
 * @param ids Source ID of each canonical grid corner.
 * @return True if both ends and every shared station agree.
 */
bool BindSide(
    const PatchTile&    tile,
    const TrimGeometry& g,
    unsigned            use,
    bool                forward,
    const Indices&      edge,
    Indices&            ids) {
    const auto width = tile.lines_[0].size(), height = tile.lines_[1].size();
    const auto side     = g.sides_[use];
    const auto stations = tile.Stations(g, use);
    if (edge.size() != stations.size() || stations.size() < 2) {
        return false;
    }
    const auto offset = std::size_t(stations.data() - tile.lines_[side < 2 ? 0 : 1].data());
    const auto start  = (side == 1   ? width * (height - 1)
                         : side == 3 ? width - 1
                                     : 0) +
                        offset * (side < 2 ? 1 : width);
    for (std::size_t i = 0; i < edge.size(); ++i) {
        const auto local  = start + i * (side < 2 ? 1 : width);
        const auto id     = edge[forward ? i : edge.size() - 1 - i];
        auto&      target = ids[tile.mesh_.weld_[local]];
        if (target != kMissing && target != id) {
            return false;
        }
        target = id;
    }
    return true;
}

/**
 * @brief Appends a tensor tile, reversing normals and triangles together when necessary.
 * @param shell Exact boundary.
 * @param face Source face.
 * @param tile Aligned native grid.
 * @param seams Shared edge positions.
 * @param mesh Output mesh with provisional weld indices.
 * @param next Next available interior weld index.
 * @return False for incompatible pole connectivity.
 */
bool AppendPatch(
    const Boundary&  shell,
    unsigned         face,
    const PatchTile& tile,
    const Seams&     seams,
    RenderMesh&      mesh,
    unsigned&        next) {
    const auto& g    = *shell.geometry_;
    const auto& src  = tile.mesh_;
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    Indices     ids(src.positions_.size(), kMissing);
    for (unsigned i = 0; i < loop.size_; ++i) {
        const auto  use   = loop.first_ + i;
        const auto& nodes = g.maps_[use].nodes_;
        if (!BindSide(
                tile,
                g,
                use,
                nodes.back().y > nodes.front().y,
                seams.edges_[shell.uses_[use].edge_],
                ids)) {
            return false;
        }
    }
    const bool flip = g.reversed_[face];
    const auto base = unsigned(mesh.positions_.size());
    double     snap = 0.;
    for (unsigned i = 0; i < ids.size(); ++i) {
        auto& id = ids[src.weld_[i]];
        if (id == kMissing) {
            id = next++;
        }
        auto point = src.positions_[i];
        if (id < seams.points_.size()) {
            point = glm::vec3(seams.points_[id] - mesh.origin_);
            snap  = std::max(snap, glm::length(Point(point) - Point(src.positions_[i])));
        }
        mesh.positions_.push_back(point);
        mesh.normals_.push_back(flip ? -src.normals_[i] : src.normals_[i]);
        mesh.uvs_.push_back(src.uvs_[i]);
        mesh.weld_.push_back(id);
    }
    mesh.deviation_ = std::max(mesh.deviation_, src.deviation_ + snap);
    for (auto t : src.triangles_) {
        if (flip) {
            std::swap(t.y, t.z);
        }
        mesh.triangles_.push_back(t + base);
        mesh.triangle_faces_.push_back(face);
    }
    return true;
}

/**
 * @brief Restores straight boundary stations by splitting only their incident triangles.
 * @details Each recursive call consumes one original triangle side. At most three
 * sides need splitting, even when thousands of points lie on a single straight edge.
 * @param mesh Target render buffers.
 * @param face Plane index.
 * @param base First plane vertex.
 * @param links Next retained corner and next original vertex along each ring.
 * @param t Current triangle in plane-local numbering.
 */
void ExpandBoundary(
    RenderMesh&                 mesh,
    unsigned                    face,
    unsigned                    base,
    std::span<const glm::uvec2> links,
    glm::uvec3                  t) {
    for (int j = 0; j < 3; ++j) {
        const auto a = t[j], b = t[(j + 1) % 3], c = t[(j + 2) % 3];
        if (links[a].x == b && links[a].y != b) {
            for (auto k = a; k != b; k = links[k].y) {
                ExpandBoundary(mesh, face, base, links, {k, links[k].y, c});
            }
            return;
        }
    }
    mesh.triangles_.push_back(t + base);
    mesh.triangle_faces_.push_back(face);
}

/**
 * @brief Removes exactly straight packed stations from a failed fill's constraint list.
 * @details A curved trim can round onto the tangent line at the preceding edge.
 * Projection into a rotated UV frame can then produce a spurious narrow ear.
 * Keep all original boundary links so ExpandBoundary restores every station.
 * @param positions Packed positions of this plane, in local numbering.
 * @param loops Projected rings to compact in place.
 * @param anchors Retained corners in ring order.
 * @param links Retained and original successor indices.
 * @return True when at least one forward collinear station could be omitted.
 */
bool CompactStraight(
    std::span<const glm::vec3>            positions,
    std::vector<std::vector<glm::dvec2>>& loops,
    Indices&                              anchors,
    std::span<glm::uvec2>                 links) {
    const auto old = anchors;
    anchors.clear();
    std::size_t start = 0;
    for (auto& ring : loops) {
        const auto first = anchors.size(), n = ring.size();
        if (n < 3) {
            return false;
        }
        auto        previous = Point(positions[old[start + n - 1]]);
        std::size_t kept     = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const auto id      = old[start + i];
            const auto current = Point(positions[id]);
            const auto next    = Point(positions[old[start + (i + 1) % n]]);
            const auto a = current - previous, b = next - current;
            previous    = current;
            links[id].x = kMissing;
            if (glm::dot(a, b) > 0. && glm::cross(a, b) == Point(0.)) {
                continue;
            }
            if (kept) {
                links[anchors.back()].x = id;
            }
            anchors.push_back(id);
            ring[kept++] = ring[i];
        }
        if (kept < 3) {
            return false;
        }
        ring.resize(kept);
        links[anchors.back()].x = anchors[first];
        start += n;
    }
    return old.size() != anchors.size();
}

/**
 * @brief Fills a planar neighbor using the very same edge samples as the incident grids.
 * @param shell Native geometry.
 * @param face Plane index.
 * @param seams Shared edge stations.
 * @param mesh Output with provisional weld IDs.
 * @return True for a simple outer loop with separated holes.
 */
bool AppendPlane(const Boundary& shell, unsigned face, const Seams& seams, RenderMesh& mesh) {
    const auto&                          f      = shell.faces_[face];
    const auto&                          plane  = f.plane_;
    const auto                           normal = glm::cross(plane.du_, plane.dv_);
    const auto                           base   = unsigned(mesh.positions_.size());
    std::vector<std::vector<glm::dvec2>> loops(f.size_);
    std::vector<glm::dvec2>              coordinates;
    std::vector<glm::uvec2>              links;
    Indices                              anchors;
    for (unsigned i = 0; i < f.size_; ++i) {
        const auto& loop  = shell.loops_[f.first_ + i];
        const auto  start = unsigned(coordinates.size());
        const auto  begin = anchors.size();
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto  use     = loop.first_ + j;
            const auto  e       = shell.uses_[use].edge_;
            const auto& edge    = seams.edges_[e];
            const bool  forward = shell.edges_[e].x == use;
            for (std::size_t k = 0; k + 1 < edge.size(); ++k) {
                const auto id = edge[forward ? k : edge.size() - 1 - k];
                const auto p  = seams.points_[id];
                // Triangulate the actual float outline. Nearly tangent arcs
                // can change local orientation during packing.
                const auto      local = p - mesh.origin_;
                const glm::vec3 packed(local);
                const auto      delta = Point(packed) + (mesh.origin_ - plane.origin_);
                const auto&     curve = shell.geometry_->curves_[e];
                const auto      n     = unsigned(coordinates.size());
                coordinates.emplace_back(glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_));
                links.emplace_back(kMissing, n + 1);
                bool anchor = !k || (curve && curve->Controls().size() > 2);
                if (anchor && k && edge.size() == 3) {
                    // Very short circular spans can pack to a straight chain.
                    // ExpandBoundary restores every station after filling.
                    const auto next   = edge[forward ? 2 : 0];
                    const auto before = Point(packed) - Point(mesh.positions_.back());
                    const auto after =
                        Point(glm::vec3(seams.points_[next] - mesh.origin_)) - Point(packed);
                    const auto     area       = glm::cross(before, after);
                    const auto     chord      = before + after;
                    constexpr auto resolution = 8. * std::numeric_limits<double>::epsilon();
                    const auto     scale = std::max(glm::dot(delta, delta), glm::dot(local, local));
                    anchor =
                        !(glm::dot(before, after) > 0. &&
                          glm::dot(area, area) <=
                              resolution * resolution * scale * glm::dot(chord, chord));
                }
                if (anchor) {
                    if (anchors.size() > begin) {
                        links[anchors.back()].x = n;
                    }
                    anchors.push_back(n);
                    loops[i].push_back(coordinates.back());
                }
                const auto error = glm::length(local - Point(packed));
                mesh.deviation_  = std::max(mesh.deviation_, error + seams.deviation_);
                mesh.positions_.push_back(packed);
                mesh.normals_.push_back(normal);
                mesh.weld_.push_back(id);
            }
        }
        links[anchors.back()].x = start;
        links.back().y          = start;
    }
    auto fill = TriangulatePlanar(loops);
    if (fill.status_ == BodyStatus::TOPOLOGY &&
        CompactStraight(std::span(mesh.positions_).subspan(base), loops, anchors, links)) {
        fill = TriangulatePlanar(loops);
    }
    if (!fill || fill.points_.size() != anchors.size()) {
        return false;
    }
    auto lo = fill.points_.front(), hi = lo;
    for (const auto uv : coordinates) {
        lo = glm::min(lo, uv);
        hi = glm::max(hi, uv);
    }
    for (const auto uv : coordinates) {
        mesh.uvs_.push_back((uv - lo) / (hi - lo));
    }
    for (const auto t : fill.triangles_) {
        ExpandBoundary(mesh, face, base, links, {anchors[t.x], anchors[t.y], anchors[t.z]});
    }
    return true;
}

}

/**
 * @brief Checks welded vertex fans, connectivity and geometric contacts after float rounding.
 * @param mesh Complete provisional buffers. Weld indices become actual vertex indices.
 * @param count Number of canonical positions.
 * @return True only for an oriented and embedded packed triangle boundary.
 */
bool AuditPackedShell(RenderMesh& mesh, unsigned count) {
    if (mesh.weld_.size() != mesh.positions_.size() ||
        mesh.normals_.size() != mesh.positions_.size() ||
        mesh.uvs_.size() != mesh.positions_.size() ||
        mesh.triangle_faces_.size() != mesh.triangles_.size()) {
        return false;
    }
    Indices            first(count, kMissing);
    std::vector<Point> points(count);
    for (unsigned i = 0; i < mesh.weld_.size(); ++i) {
        const auto id = mesh.weld_[i];
        if (id >= count) {
            return false;
        }
        if (first[id] == kMissing) {
            first[id]  = i;
            points[id] = mesh.positions_[i];
        } else if (mesh.positions_[i] != mesh.positions_[first[id]]) {
            return false;
        }
    }
    if (std::ranges::find(first, kMissing) != first.end()) {
        return false;
    }
    std::vector<glm::uvec3> triangles;
    triangles.reserve(mesh.triangles_.size());
    for (const auto t : mesh.triangles_) {
        if (std::max({t.x, t.y, t.z}) >= mesh.weld_.size()) {
            return false;
        }
        const glm::uvec3 v{mesh.weld_[t.x], mesh.weld_[t.y], mesh.weld_[t.z]};
        const auto       n = glm::cross(points[v.y] - points[v.x], points[v.z] - points[v.x]);
        if (!(glm::dot(n, Point(mesh.normals_[t.x] + mesh.normals_[t.y] + mesh.normals_[t.z])) >
              0.)) {
            return false;
        }
        triangles.push_back(v);
    }
    if (!ClosedTriangleFans(count, triangles)) {
        return false;
    }
    for (auto& id : mesh.weld_) {
        id = first[id];
    }
    return SeparatedShell(points, triangles, {}, 0.);
}

/**
 * @brief Tessellates an exact shell without exposing any incomplete result.
 * @param shell Parametric boundary.
 * @param tolerance Maximum sampled error including edge snapping and packing.
 * @param origin World origin of the float buffers.
 * @return A verified mesh or a failure with no buffers.
 */
RenderMesh MeshPatches(const Boundary& shell, double tolerance, const Point& origin) {
    const auto fail = [](MeshStatus reason) {
        RenderMesh rejected;
        rejected.status_ = reason;
        return rejected;
    };
    const auto&         g = *shell.geometry_;
    TessellationOptions options;
    options.origin_    = origin;
    options.tolerance_ = tolerance - g.gap_;
    if (!(options.tolerance_ > 0.)) {
        return fail(MeshStatus::PRECISION);
    }
    std::vector<PatchTile> tiles;
    const auto             status = AlignTiles(shell, options, tiles);
    if (status != MeshStatus::SUCCESS) {
        return fail(status);
    }
    Seams seams;
    if (!Trace(shell, tiles, options, seams)) {
        return fail(MeshStatus::TOPOLOGY);
    }
    RenderMesh mesh;
    mesh.origin_ = origin;

    for (unsigned i = 0; i < tiles.size(); ++i) {
        const auto first = shell.loops_[shell.faces_[i].first_].first_;
        if (g.sides_[first] >= kProfileBase) {
            const auto result = MeshProfile(shell, i, seams, options, mesh);
            if (result != MeshStatus::SUCCESS) {
                return fail(result);
            }
        }
    }
    unsigned next = unsigned(seams.points_.size());
    for (unsigned i = 0; i < tiles.size(); ++i) {
        const auto first = shell.loops_[shell.faces_[i].first_].first_;
        if (g.sides_[first] >= kProfileBase) {
            continue;
        }
        if (!(tiles[i].lines_[0].empty() ? AppendPlane(shell, i, seams, mesh)
                                         : AppendPatch(shell, i, tiles[i], seams, mesh, next))) {
            return fail(MeshStatus::TOPOLOGY);
        }
        if (mesh.triangles_.size() > options.max_triangles_) {
            return fail(MeshStatus::BUDGET);
        }
    }
    if (!(mesh.deviation_ <= tolerance)) {
        return fail(MeshStatus::PRECISION);
    }
    if (!AuditPackedShell(mesh, next)) {
        return fail(MeshStatus::TOPOLOGY);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}
}

}
