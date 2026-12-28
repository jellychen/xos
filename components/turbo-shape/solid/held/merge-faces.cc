/**
 * @file merge-faces.cc
 * @brief Removes selected coplanar divisions and joins straight boundary chains.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-body.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Index           = std::uint32_t;
using Point           = glm::dvec3;
using Ring            = std::vector<Index>;
constexpr Index kGone = MergeHistory::removed_;

/**
 * @brief Returns the face of one directed occurrence.
 * @param shell Original incidence.
 * @param use Source directed edge id.
 * @return Source face id.
 */
Index Owner(const Boundary& shell, Index use) noexcept {
    return shell.loops_[shell.uses_[use].loop_].face_;
}

/**
 * @brief Tests the paired UV trims at the three native continuity samples.
 * @param shell Original incidence with straight edges.
 * @param edge Two opposite uses.
 * @param zone Model zone tolerance.
 * @return True when normals and positions agree at all three samples.
 */
bool Coincident(const Boundary& shell, glm::uvec2 edge, double zone) noexcept {
    const auto  first = Owner(shell, edge.x), second = Owner(shell, edge.y);
    const auto& a  = shell.faces_[first].plane_;
    const auto& b  = shell.faces_[second].plane_;
    const auto  na = glm::normalize(glm::cross(a.du_, a.dv_));
    const auto  nb = glm::normalize(glm::cross(b.du_, b.dv_));
    if (first == second || std::abs(glm::dot(na, nb)) < 1. - 1.e-6) {
        return false;
    }
    for (double t : {.37, .57, .82}) {
        const auto u = shell.TrimPoint(edge.x, t);
        const auto v = shell.TrimPoint(edge.y, 1. - t);
        if (!u || !v) {
            return false;
        }
        const auto p = shell.FacePoint(first, *u), q = shell.FacePoint(second, *v);
        if (!p || !q || glm::distance(*p, *q) > zone + zone) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Accumulates the retained surface domain in its own plane coordinates.
 */
struct Domain {
    glm::dvec2 low_, high_;

    /**
     * @brief Tries the four-corner bilinear branch of the native covering test.
     * @param plane Retained support.
     * @param other Support to absorb.
     * @param range Current domain of the absorbed face.
     * @param tolerance Native plane approximation limit.
     * @return Whether the retained chart covers the entire second chart.
     */
    bool Cover(
        const PlaneForm& plane,
        const PlaneForm& other,
        const Domain&    range,
        double           tolerance) noexcept {
        auto combined = *this;
        for (double u : {range.low_.x, range.high_.x}) {
            for (double v : {range.low_.y, range.high_.y}) {
                const auto       p = other.origin_ + u * other.du_ + v * other.dv_;
                const auto       d = p - plane.origin_;
                const glm::dvec2 uv{glm::dot(d, plane.du_), glm::dot(d, plane.dv_)};
                const auto       projected = plane.origin_ + uv.x * plane.du_ + uv.y * plane.dv_;
                if (!(glm::distance(p, projected) <= tolerance)) {
                    return false;
                }
                combined.low_  = glm::min(combined.low_, uv);
                combined.high_ = glm::max(combined.high_, uv);
            }
        }
        *this = combined;
        return true;
    }
};

/**
 * @brief Combines selected faces in native edge order, tracking the surviving chart.
 * @param shell Input shell.
 * @param zone Model zone tolerance.
 * @param remove Selected edges, reduced to edges that actually disappear.
 * @param map Destination face numbers indexed by source face.
 * @param faces Output supports before loop construction.
 * @return False for no edit or a retained edge with the same face on both sides.
 */
bool JoinPlanes(
    const Boundary&             shell,
    double                      zone,
    std::vector<unsigned char>& remove,
    Ring&                       map,
    std::vector<PlanarFace>&    faces) {
    Ring parent(shell.faces_.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Index f) {
        while (parent[f] != f) {
            parent[f] = parent[parent[f]];
            f         = parent[f];
        }
        return f;
    };
    std::vector<Domain> ranges;
    ranges.reserve(parent.size());
    for (const auto& face : shell.faces_) {
        const auto& loop  = shell.loops_[face.first_];
        const auto  uv    = shell.uses_[loop.first_].uv_;
        auto&       range = ranges.emplace_back(Domain{uv, uv});
        for (Index j = 1; j < loop.size_; ++j) {
            const auto p = shell.uses_[loop.first_ + j].uv_;
            range.low_   = glm::min(range.low_, p);
            range.high_  = glm::max(range.high_, p);
        }
    }
    const double tolerance = (.5 * zone) / 10000.;
    Index        count     = 0;
    for (Index i = 0; i < remove.size(); ++i) {
        if (!remove[i]) {
            continue;
        }
        const auto pair = shell.edges_[i];
        const auto a = root(Owner(shell, pair.x)), b = root(Owner(shell, pair.y));
        if (a == b) {
            continue;
        }
        const auto& first  = shell.faces_[a].plane_;
        const auto& second = shell.faces_[b].plane_;
        if (!Coincident(shell, pair, zone)) {
            remove[i] = 0;
        } else if (ranges[a].Cover(first, second, ranges[b], tolerance)) {
            parent[b] = a;
            ++count;
        } else if (ranges[b].Cover(second, first, ranges[a], tolerance)) {
            parent[a] = b;
            ++count;
        } else {
            remove[i] = 0;
        }
    }
    if (!count) {
        return false;
    }
    faces.reserve(parent.size() - count);
    map.resize(parent.size());
    for (Index i = 0; i < parent.size(); ++i) {
        if (root(i) == i) {
            map[i]                      = Index(faces.size());
            faces.emplace_back().plane_ = shell.faces_[i].plane_;
        }
    }
    for (Index i = 0; i < parent.size(); ++i) {
        map[i] = map[root(i)];
    }
    for (Index i = 0; i < remove.size(); ++i) {
        const auto pair = shell.edges_[i];
        if (!remove[i] && map[Owner(shell, pair.x)] == map[Owner(shell, pair.y)]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Retains one analytic line while progressively eliminating degree-two vertices.
 */
class Chains {
public:

    /**
     * @brief Allocates scratch indices only for straight edges affected by the edit.
     * @param shell Original boundary.
     */
    explicit Chains(const Boundary& shell)
        : shell_(shell),
          parent_(
              shell.seams_ && !shell.seams_->Corners().empty() ? shell.edges_.size() : 0,
              kGone) {
    }

    /**
     * @brief Returns the owning line id, compressing links between already joined runs.
     * @param edge Source edge id.
     * @return Index into the joined line table or the missing marker.
     */
    Index Root(Index edge) {
        Index id = parent_[edge];
        if (id == kGone) {
            return kGone;
        }
        while (links_[id] != id) {
            links_[id] = links_[links_[id]];
            id         = links_[id];
        }
        return id;
    }

    /**
     * @brief Finds the original edge carrying the spatial support after all joins.
     * @param edge Original id.
     * @return Corresponding survivor.
     */
    Index Survivor(Index edge) {
        const auto id = Root(edge);
        return id == kGone ? edge : source_[id];
    }

    /**
     * @brief Returns a retained spatial interval after vertex elimination.
     * @param edge Source edge id.
     * @return Extended straight support or null for an unchanged segment.
     */
    const Detail::SeamLine* Span(Index edge) {
        const auto id = Root(edge);
        return id == kGone ? nullptr : &lines_[id];
    }

    /**
     * @brief Projects the other far end onto the surviving line in STEP parameters.
     * @param edges Two surviving original incidences at this vertex.
     * @param vertex Removed vertex.
     * @param gap Maximum allowed join gap.
     * @return False if the native straight-line join would require a composite curve.
     */
    bool Join(glm::uvec2 edges, Index vertex, double gap) {
        auto first = Read(edges.x), second = Read(edges.y);
        if (first == second) {
            return false;
        }
        const auto p    = shell_.vertices_[vertex];
        const auto ends = [](const Detail::SeamLine& line) {
            return std::array{line.At(line.native_.x), line.At(line.native_.y)};
        };
        auto a = ends(lines_[first]), b = ends(lines_[second]);
        /*
         * SmVertex::GetEdges visits the retained vertex's own incidence
         * before attachments. At equal lengths the first edge is deleted.
         * Compare both trim corners since the surviving spatial line can
         * belong to the opposite face of a welded edge.
         */
        const auto original = [&](Index edge) {
            const auto pair = shell_.edges_[edge];
            for (auto id : {pair.x, pair.y}) {
                const auto& use    = shell_.uses_[id];
                const auto  corner = use.vertex_ == vertex ? id : use.next_;
                if (shell_.seams_->Corners()[corner] == p) {
                    return true;
                }
            }
            return false;
        };
        const double la = glm::distance(a[0], a[1]), lb = glm::distance(b[0], b[1]);
        bool         swap = la < lb;
        if (la == lb) {
            const bool x = original(edges.x), y = original(edges.y);
            swap = x != y ? x : glm::dot(a[0] - b[0], lines_[first].axis_) > 0.;
        }
        if (swap) {
            std::swap(first, second);
            std::swap(a, b);
        }
        const unsigned i = glm::distance(p, a[0]) > glm::distance(p, a[1]);
        const unsigned j = glm::distance(p, b[0]) > glm::distance(p, b[1]);
        if (glm::distance(a[i], b[j]) > gap) {
            return false;
        }
        const auto chord  = a[1 - i] - b[1 - j];
        const auto square = glm::dot(chord, chord);
        if (!(square > 0.)) {
            return false;
        }
        for (const auto q : {a[i], b[j]}) {
            const auto s = glm::clamp(glm::dot(q - b[1 - j], chord) / square, 0., 1.);
            if (!(glm::distance(b[1 - j] + s * chord, q) < gap)) {
                return false;
            }
        }

        auto&      line      = lines_[first];
        const auto direction = line.scale_ * line.axis_;
        line.step_[i] =
            glm::dot(b[1 - j] - line.origin_, direction) / glm::dot(direction, direction);
        const auto width = line.step_.y - line.step_.x;
        if (!(width > 0.)) {
            return false;
        }
        const auto   start  = line.origin_ + line.axis_ * (line.scale_ * line.step_.x);
        const auto   run    = (width * line.scale_) * line.axis_;
        const double length = glm::length(run);
        line.origin_        = start - line.step_.x * (run / width);
        line.axis_          = run / length;
        line.scale_         = length / width;
        line.native_        = line.step_;
        links_[second]      = first;
        return true;
    }

private:

    /**
     * @brief Materializes the analytic interval on first participation in a join.
     * @param edge Original edge id.
     * @return Index of the current surviving segment.
     */
    Index Read(Index edge) {
        if (const auto id = Root(edge); id != kGone) {
            return id;
        }
        const auto pair = shell_.edges_[edge];
        const auto id   = Index(lines_.size());
        parent_[edge]   = id;
        links_.push_back(id);
        source_.push_back(edge);
        if (const auto* span = shell_.seams_->Span(pair)) {
            lines_.push_back(*span);
        } else {
            auto [a, b]  = shell_.seams_->Line(shell_, pair);
            const auto d = b - a;
            if ((d.x == 0. && d.y == 0. && d.z < 0.) || (d.x == 0. && d.z == 0. && d.y < 0.) ||
                (d.y == 0. && d.z == 0. && d.x < 0.)) {
                std::swap(a, b);
            }
            const auto length = glm::distance(a, b);
            lines_.push_back({
                a, (b - a) / length, length, {0.,     1.},
                       {0., length}
            });
        }
        return id;
    }

    /**
     * @brief Original shell, lazy edge indices, union links and surviving source ids.
     */
    const Boundary& shell_;
    Ring            parent_, links_, source_;

    /**
     * @brief Native spans materialized only for degree-two joins.
     */
    std::vector<Detail::SeamLine> lines_;
};

/**
 * @brief Identifies isolated vertices and degree-two straight continuations.
 * @param shell Source shell.
 * @param remove Edges erased by the face pass.
 * @param map Source vertex to compact destination id.
 * @param points Retained positions, in original order.
 * @param chains Records the surviving spatial intervals.
 * @return False if a joined edge cannot be represented as one line.
 */
bool Compact(
    const Boundary&                shell,
    std::span<const unsigned char> remove,
    Ring&                          map,
    std::vector<Point>&            points,
    Chains&                        chains) {
    std::vector<glm::uvec2> neighbors(shell.vertices_.size(), glm::uvec2{kGone});
    map.assign(shell.vertices_.size(), 0);
    for (const auto& use : shell.uses_) {
        if (!remove[use.edge_]) {
            auto& degree = map[use.vertex_];
            if (degree < 2) {
                neighbors[use.vertex_][degree] = use.edge_;
            }
            ++degree;
        }
    }
    const auto& vertices = shell.vertices_;
    points.reserve(vertices.size());
    for (Index i = 0; i < map.size(); ++i) {
        bool discard = map[i] == 0;
        if (map[i] == 2) {
            const auto tangent = [&](Index edge) {
                const auto pair  = shell.edges_[edge];
                const auto start = shell.uses_[pair.x].vertex_;
                const auto end   = shell.uses_[pair.y].vertex_;
                if (shell.seams_) {
                    const auto line = shell.seams_->Line(shell, pair);
                    return start == i ? line[1] - line[0] : line[0] - line[1];
                }
                return vertices[start == i ? end : start] - vertices[i];
            };
            const auto   a = -tangent(neighbors[i].x), b = tangent(neighbors[i].y);
            const double angle = std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
            discard            = angle <= .5 * std::numbers::pi / 180.;
            if (discard && shell.seams_ && !shell.seams_->Corners().empty()) {
                const auto&  seams = *shell.seams_;
                const auto   pair  = neighbors[i];
                const double gap   = std::max(
                    {seams.Radii()[i],
                       seams.EdgeZone(shell.edges_[pair.x]),
                       seams.EdgeZone(shell.edges_[pair.y])});
                if (!chains.Join(pair, i, gap)) {
                    return false;
                }
            } else if (
                discard &&
                glm::length(glm::cross(a, b)) > 1.e-11 * glm::length(a) * glm::length(b)) {
                return false;
            }
        }
        if (discard) {
            map[i] = kGone;
        } else {
            map[i] = Index(points.size());
            points.push_back(vertices[i]);
        }
    }
    return true;
}

/**
 * @brief Walks surviving directed uses, crossing a deleted edge through its twin.
 * @param shell Input shell.
 * @param remove Deleted source edges.
 * @param history Compact face and vertex ids.
 * @param faces Destination trims, initially expressed in source uses.
 * @param next Successor of every surviving use before collinear compression.
 * @return False on disconnected exterior rings, short or degenerate loops.
 */
bool TraceRings(
    const Boundary&                shell,
    std::span<const unsigned char> remove,
    const MergeHistory&            history,
    std::vector<PlanarFace>&       faces,
    Ring&                          next) {
    const auto& uses = shell.uses_;
    next.assign(uses.size(), kGone);
    Ring ring;
    for (Index i = 0; i < uses.size(); ++i) {
        if (remove[uses[i].edge_] || next[i] != kGone) {
            continue;
        }
        ring.clear();
        auto& face = faces[history.faces_[Owner(shell, i)]];
        Index id   = i;
        do {
            if (next[id] != kGone) {
                return false;
            }
            if (history.vertices_[uses[id].vertex_] != kGone) {
                ring.push_back(id);
            }
            auto j = uses[id].next_;
            while (remove[uses[j].edge_]) {
                j = uses[uses[j].twin_].next_;
            }
            next[id] = j;
            id       = j;
        } while (id != i);
        if (ring.size() < 3) {
            return false;
        }
        const auto position = [&](Index use) { return shell.vertices_[uses[use].vertex_]; };
        const auto start    = position(ring.front());
        Point      area{};
        for (std::size_t j = 2; j < ring.size(); ++j) {
            area += glm::cross(position(ring[j - 1]) - start, position(ring[j]) - start);
        }
        const auto&  plane   = *face.plane_;
        const double winding = glm::dot(area, glm::cross(plane.du_, plane.dv_));
        if (winding > 0. && face.outer_.empty()) {
            face.outer_ = ring;
        } else if (winding < 0.) {
            face.holes_.push_back(ring);
        } else {
            return false;
        }
    }
    return std::ranges::none_of(faces, [](const PlanarFace& f) { return f.outer_.empty(); });
}
}

/**
 * @brief Rebuilds the retained shell and publishes lineage only after verification.
 * @param edges Local edge ids to dissolve.
 * @param history Optional destination for original-to-result ids.
 * @return Verified independent body or no value without changing the input.
 */
std::optional<HeldBody> HeldBody::MergeFaces(
    std::span<const std::size_t> edges,
    MergeHistory*                history) const {
    const auto& shell = body_.Shell();
    if (shell.geometry_ || edges.empty()) {
        return {};
    }
    std::vector<unsigned char> remove(shell.edges_.size());
    for (auto edge : edges) {
        if (edge >= remove.size()) {
            return {};
        }
        remove[edge] = 1;
    }
    const auto   zone = body_.placement_zone_ > 0. ? body_.placement_zone_ : ZoneTolerance();
    MergeHistory map;
    std::vector<PlanarFace> faces;
    if (!JoinPlanes(shell, zone, remove, map.faces_, faces)) {
        return {};
    }
    std::vector<Point> points;
    Chains             chains(shell);
    if (!Compact(shell, remove, map.vertices_, points, chains)) {
        return {};
    }
    Ring next;
    if (!TraceRings(shell, remove, map, faces, next)) {
        return {};
    }

    /*
     * Use the new ring order to remap both sides of each surviving segment.
     * A collapsed chain shares one destination use, including in its reverse walk.
     */
    const auto& old      = shell.seams_;
    const bool  detailed = old && !old->Corners().empty();
    auto        seams    = old ? std::make_shared<Detail::PlanarSeams>() : nullptr;
    const auto& uses     = shell.uses_;
    Ring        target(uses.size(), kGone);
    Index       cursor = 0;
    if (detailed) {
        seams->radii_.reserve(points.size());
        for (Index i = 0; i < map.vertices_.size(); ++i) {
            if (map.vertices_[i] != kGone) {
                seams->radii_.push_back(old->radii_[i]);
            }
        }
        seams->corners_.reserve(uses.size());
        /*
         * The native eligibility pass materializes UV trims even on kept edges.
         * Grow the original endpoints before dissolving any degree-two vertex.
         */
        for (const auto pair : shell.edges_) {
            const auto radius = std::max(
                old->ProjectionRadius(shell, pair.x), old->ProjectionRadius(shell, pair.y));
            if (radius <= ZoneTolerance()) {
                continue;
            }
            for (const auto use : {pair.x, pair.y}) {
                const auto v = map.vertices_[uses[use].vertex_];
                if (v != kGone) {
                    seams->radii_[v] = std::max(seams->radii_[v], radius);
                }
            }
        }
    }
    for (auto& face : faces) {
        for (std::size_t h = 0; h <= face.holes_.size(); ++h) {
            auto& ring = h ? face.holes_[h - 1] : face.outer_;
            for (auto& id : ring) {
                if (detailed) {
                    seams->corners_.push_back(old->corners_[id]);
                }
                Index piece = id;
                do {
                    target[piece] = cursor;
                    piece         = next[piece];
                } while (map.vertices_[uses[piece].vertex_] == kGone);
                ++cursor;
                id = map.vertices_[uses[id].vertex_];
            }
        }
    }
    if (detailed) {
        seams->primary_.resize(cursor);
    }
    std::vector<glm::uvec2> order;
    order.reserve(cursor / 2);
    Ring edgeIds(cursor, kGone);
    map.edges_.assign(remove.size(), kGone);
    for (Index i = 0; i < remove.size(); ++i) {
        if (remove[i]) {
            continue;
        }
        const auto pair = shell.edges_[i];
        const auto a = target[pair.x], b = target[pair.y];
        if (a == kGone || b == kGone || a == b || edgeIds[a] != edgeIds[b]) {
            return {};
        }
        if (edgeIds[a] == kGone) {
            edgeIds[a] = edgeIds[b] = Index(order.size());
            order.emplace_back(a, b);
            if (detailed) {
                const auto keep          = shell.edges_[chains.Survivor(i)];
                const auto primary       = target[old->primary_[keep.x] ? keep.x : keep.y];
                seams->primary_[primary] = 1;
                const double radius      = std::max(
                    {old->EdgeZone(keep),
                          old->ProjectionRadius(shell, keep.x),
                          old->ProjectionRadius(shell, keep.y)});
                if (radius != ZoneTolerance()) {
                    seams->zones_.emplace_back(std::min(a, b), radius);
                }
                const auto* span = chains.Span(i);
                if (!span) {
                    span = old->Span(pair);
                }
                if (span) {
                    seams->lines_.emplace_back(primary, *span);
                }
            }
        }
        map.edges_[i] = edgeIds[a];
    }
    if (detailed) {
        std::ranges::sort(seams->lines_, {}, &decltype(seams->lines_)::value_type::first);
        std::ranges::sort(seams->zones_);
    }
    auto result = Body::BuildFaces(points, faces, order, std::move(seams));
    if (!result || !result.Check()) {
        return {};
    }
    result.placement_zone_ = body_.placement_zone_;
    HeldBody held(std::move(result));
    if (!old && tolerances_) {
        auto retained = std::make_shared<std::vector<double>>();
        retained->reserve(points.size());
        for (Index i = 0; i < map.vertices_.size(); ++i) {
            if (map.vertices_[i] != kGone) {
                retained->push_back((*tolerances_)[i]);
            }
        }
        held.tolerances_ = std::move(retained);
    }
    if (history) {
        *history = std::move(map);
    }
    return held;
}
}
