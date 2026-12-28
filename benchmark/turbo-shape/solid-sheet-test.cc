/**
 * @file solid-sheet-test.cc
 * @brief Verifies independent sheet incidence, welds, reversal and exact source ownership.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <source_location>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Ids    = std::vector<std::size_t>;
using Kernel = HeldKernel;

/**
 * @brief Diagnoses the first violated invariant.
 * @param ok Test result.
 * @param site Location of the assertion.
 */
void Require(bool ok, std::source_location site = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("sheet invariant at line " + std::to_string(site.line()));
    }
}

/**
 * @brief Checks one connected incident face fan at every vertex by traversing the retained face
 * graph.
 * @param body Original manifold.
 * @param selected Retained native faces.
 * @return True for a locally connected selection.
 */
bool ConnectedFans(const Body& body, const Ids& selected) {
    for (std::size_t v = 0; v < body.Counts().vertices_; ++v) {
        std::map<std::size_t, Ids> star;
        for (auto f : selected) {
            for (auto e : body.FaceEdgeIndices(f)) {
                const auto ends = *body.EdgeVertices(e);
                if (ends.x == v || ends.y == v) {
                    const auto pair = *body.EdgeFaces(e);
                    star[f].push_back(pair.x == f ? pair.y : pair.x);
                }
            }
        }
        if (star.empty()) {
            continue;
        }
        Ids work{star.begin()->first};
        while (!work.empty()) {
            const auto f = work.back();
            work.pop_back();
            if (auto it = star.find(f); it != star.end()) {
                work.insert(work.end(), it->second.begin(), it->second.end());
                star.erase(it);
            }
        }
        if (!star.empty()) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks triangle winding, packed attributes, weld leaders and free cycles independently.
 * @param mesh Rendered subset.
 * @param rims Number of exact free cycles.
 * @param faces Local face count.
 */
void InspectMesh(const RenderMesh& mesh, std::size_t rims, std::size_t faces) {
    Require(mesh && mesh.triangle_faces_.size() == mesh.triangles_.size());
    using Index = std::uint32_t;
    std::map<std::pair<Index, Index>, int> uses;
    std::set<Index>                        visited;
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto t = mesh.triangles_[i];
        Require(mesh.triangle_faces_[i] < faces);
        const auto n = glm::cross(
            Point(mesh.positions_[t.y] - mesh.positions_[t.x]),
            Point(mesh.positions_[t.z] - mesh.positions_[t.x]));
        for (unsigned j = 0; j < 3; ++j) {
            const auto v = t[j], a = mesh.weld_[v], b = mesh.weld_[t[(j + 1) % 3]];
            Require(a != b && mesh.weld_[a] == a && mesh.positions_[a] == mesh.positions_[v]);
            Require(glm::dot(n, Point(mesh.normals_[v])) > 0.);
            Require(std::isfinite(glm::length(mesh.uvs_[v])));
            Require(++uses[{a, b}] == 1);
            visited.insert(v);
        }
    }
    Require(visited.size() == mesh.positions_.size());
    std::map<Index, Index> free;
    for (const auto& item : uses) {
        const auto [a, b] = item.first;
        if (!uses.contains({b, a})) {
            Require(free.emplace(a, b).second);
        }
    }
    std::size_t cycles = 0;
    while (!free.empty()) {
        const auto start = free.begin()->first;
        auto       v     = start;
        do {
            const auto next = free.at(v);
            free.erase(v);
            v = next;
        } while (v != start);
        ++cycles;
    }
    Require(cycles == rims);
}

/**
 * @brief Cross-checks source indices, exact curves, rim incidence, rendering and double reversal.
 * @param sheet Checked subset.
 * @param selected Expected set of original faces.
 */
void Inspect(const HeldSheet& sheet, Ids selected) {
    const auto& topology = sheet.Incidence();
    const auto& body     = sheet.Source().Native();
    const auto  ids      = topology.Faces().Ids();
    Require(topology.CheckStructure() && ids.size() == selected.size());
    std::ranges::sort(selected);
    std::set<std::size_t> actual(ids.begin(), ids.end());
    Require(std::ranges::equal(selected, actual));
    std::set<std::size_t> free, vertices;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        Require(sheet.ExactFace(i).has_value() && sheet.Reversed(i) == false);
        Require(body.FaceLoops(ids[i]).size() == topology.FaceLoops(i)->size());
    }
    for (std::size_t i = 0; i < topology.Edges().Ids().size(); ++i) {
        const auto id = topology.Edges().Ids()[i];
        const auto a = sheet.EdgeCurve(i), b = body.EdgeCurve(id);
        Require(a && b && a->Interval() == b->Interval());
        const auto uv  = a->Interval();
        const auto mid = .5 * (uv.x + uv.y);
        Require(a->Point(mid) == b->Point(mid) && a->Point(mid).has_value());
        const auto owners = *body.EdgeFaces(id);
        const auto count  = actual.count(owners.x) + actual.count(owners.y);
        Require(count > 0 && topology.EdgeUses(i)->size() == count);
        if (count == 1) {
            free.insert(i);
        }
    }
    for (const auto& rim : sheet.Rims()) {
        Require(!rim.empty());
        const auto [last, forward] = rim.back();
        auto end                   = (*topology.EdgeVertices(last))[forward];
        for (const auto& [edge, sense] : rim) {
            const auto pair = *topology.EdgeVertices(edge);
            Require(free.erase(edge) == 1 && pair[!sense] == end && vertices.insert(end).second);
            end = pair[sense];
        }
    }
    Require(free.empty());
    Require(
        !sheet.Reversed(ids.size()) && !sheet.ExactFace(ids.size()) &&
        !sheet.EdgeCurve(topology.Edges().Ids().size()));
    Require(bool(sheet.ClosedBody()) == (ids.size() == body.Counts().faces_));

    const auto turned = Kernel::ReverseFaces(sheet);
    Require(turned && !turned->ClosedBody() && turned->Incidence().CheckStructure());
    Require(
        std::ranges::equal(ids, turned->Incidence().Faces().Ids()) &&
        std::ranges::equal(topology.Edges().Ids(), turned->Incidence().Edges().Ids()) &&
        std::ranges::equal(topology.Vertices().Ids(), turned->Incidence().Vertices().Ids()));
    Require(sheet.Rims().size() == turned->Rims().size());
    for (std::size_t i = 0; i < sheet.Rims().size(); ++i) {
        const auto& a = sheet.Rims()[i];
        const auto& b = turned->Rims()[i];
        Require(a.size() == b.size());
        for (std::size_t j = 0; j < a.size(); ++j) {
            const auto& opposite = b[a.size() - 1 - j];
            Require(a[j].first == opposite.first && a[j].second != opposite.second);
        }
    }
    const auto twice = Kernel::ReverseFaces(*turned);
    Require(twice && twice->Incidence().CheckStructure());
    const auto m = sheet.Triangulate(.08), r = turned->Triangulate(.08),
               s = twice->Triangulate(.08);
    InspectMesh(m, sheet.Rims().size(), ids.size());
    InspectMesh(r, sheet.Rims().size(), ids.size());
    Require(
        m.triangles_ == s.triangles_ && m.positions_ == s.positions_ && m.normals_ == s.normals_ &&
        m.uvs_ == s.uvs_ && m.weld_ == s.weld_ && m.triangle_faces_ == s.triangle_faces_);
    Require(m.positions_ == r.positions_ && m.uvs_ == r.uvs_ && m.weld_ == r.weld_);
    for (std::size_t i = 0; i < m.normals_.size(); ++i) {
        Require(m.normals_[i] == -r.normals_[i]);
    }
}

/**
 * @brief Exercises every nonempty subset, its complement, separate pieces and exact reunion.
 * @param body Closed source fixture.
 * @return Number of accepted and rejected selections.
 */
std::pair<unsigned, unsigned> Exhaust(const Body& body) {
    const auto source = Kernel::Hold(body);
    Require(bool(source));
    const auto n = body.Counts().faces_;
    Require(n > 0 && n <= 12);
    const auto saved = source->Export();
    unsigned   good = 0, bad = 0;
    for (unsigned mask = 1; mask < (1u << n); ++mask) {
        Ids kept, lost;
        for (unsigned f = 0; f < n; ++f) {
            ((mask >> f) & 1 ? kept : lost).push_back(f);
        }
        const auto result = Kernel::CopyFacesByIndex(*source, kept);
        const bool valid  = ConnectedFans(body, kept);
        Require(bool(result) == valid);
        const auto remaining = Kernel::RemoveFaces(*source, lost);
        Require(bool(remaining) == (!lost.empty() && valid));
        const auto pieces = Kernel::UnstitchFaces(*source, lost);
        Require(bool(pieces) == (n > 1 && valid));
        if (!valid) {
            ++bad;
            continue;
        }
        ++good;
        Inspect(*result, kept);
        if (remaining) {
            Require(std::ranges::equal(
                remaining->Incidence().Faces().Ids(), result->Incidence().Faces().Ids()));
        }
        if (pieces) {
            Require(pieces->pieces_.size() == (lost.empty() ? n : lost.size()));
            Require(bool(pieces->rest_) == !lost.empty());
            const auto joined = Kernel::Stitch(*pieces);
            Require(
                joined && joined->ClosedBody() &&
                &joined->Source().Native().Shell() == &body.Shell());
        }
    }
    Require(
        body.Check() && body.Shell().vertices_ == saved.shell_.vertices_ &&
        body.Shell().edges_ == saved.shell_.edges_ &&
        body.Shell().geometry_ == saved.shell_.geometry_);
    return {good, bad};
}

/**
 * @brief Creates a closed octahedron where leaving opposite sectors creates a point contact.
 * @return Oriented triangular solid.
 */
Body Octahedron() {
    const std::array vertices{
        Point{ 2,  0,  0},
        Point{ 0,  2,  0},
        Point{-2,  0,  0},
        Point{ 0, -2,  0},
        Point{ 0,  0,  2},
        Point{ 0,  0, -2}
    };
    std::vector<PlanarFace> faces;
    for (unsigned i = 0; i < 4; ++i) {
        faces.emplace_back().outer_ = {i, (i + 1) % 4, 4};
        faces.emplace_back().outer_ = {(i + 1) % 4, i, 5};
    }
    return Body::FromFaces(vertices, faces);
}

/**
 * @brief Exercises point selection, atomic refusals and version ownership.
 */
void Guards() {
    const auto source = Kernel::Hold(Box({3., 3., 3.}));
    Require(bool(source));
    const std::array picks{
        Point{1, 1, 0},
        Point{2, 2, 3},
        Point{1, 1, 0}
    };
    const auto selected = Kernel::CopyFaces(*source, picks);
    Require(
        selected && selected->Incidence().Faces().Ids().size() == 2 &&
        selected->Rims().size() == 2);
    const std::array first{picks.front()};
    const auto       side = Kernel::ReverseFaces(*selected, first);
    Require(side && side->Reversed(0) == true && side->Reversed(1) == false);
    const auto part = Kernel::Unstitch(*selected, first);
    Require(part && part->rest_ && part->pieces_.size() == 1);
    const auto sub = Kernel::RemoveFaces(*selected, Ids{1, 1});
    Require(sub && sub->Incidence().IsSheet());
    const auto local = Kernel::CopyFaces(*selected, first);
    Require(local && local->Incidence().Faces().Ids()[0] == selected->Incidence().Faces().Ids()[0]);

    const auto all = Kernel::Unstitch(*source);
    Require(all && all->pieces_.size() == 6 && !all->rest_);
    const auto whole = Kernel::Stitch(*all);
    Require(whole && whole->ClosedBody() && !Kernel::ReverseFacesByIndex(*whole, Ids{0}));
    const std::array duplicate{all->pieces_[0], all->pieces_[0]};
    Require(!Kernel::Stitch(duplicate));
    const auto other = Kernel::Hold(Box({3., 3., 3.}));
    Require(bool(other));
    const auto second = Kernel::CopyFacesByIndex(*other, Ids{1});
    Require(bool(second));
    const std::array mixed{all->pieces_[0], *second};
    Require(
        !Kernel::Stitch(mixed) && !Kernel::Stitch(*all, std::numeric_limits<double>::quiet_NaN()));
    Require(
        !Kernel::CopyFaces(*source, {}) && !Kernel::RemoveFaces(*source, {}) &&
        !Kernel::RemoveFaces(*source, Ids{0, 1, 2, 3, 4, 5}));
    Require(
        !Kernel::CopyFacesByIndex(*source, Ids{6}) && !Kernel::UnstitchFaces(*source, Ids{0, 7}));
    const std::array invalid{
        Point{0, 0, std::numeric_limits<double>::infinity()}
    };
    Require(
        !Kernel::CopyFaces(*source, invalid) && !Kernel::Unstitch(*source, invalid) &&
        !Kernel::ReverseFaces(*selected, invalid));
    Require(!selected->Triangulate(0.) && !selected->Triangulate(-1.));
    Require(!Kernel::CopyFaces(*source, std::vector<Point>(10001)));
    BodyHistory history(3);
    Require(
        history.Commit(source->Native()) && history.Commit(Box({2, 5, 3})) && history.Undo() &&
        &history.Current().Shell() == &selected->Source().Native().Shell() && history.Redo() &&
        &history.Current().Shell() != &selected->Source().Native().Shell());
    Require(bool(selected->Triangulate()));
}
}

/**
 * @brief Runs independent manifold, rendering and source preservation checks.
 * @return Zero after all fixtures pass.
 */
int main() {
    Guards();
    Region region;
    region.outer_ = {
        {0, 0},
        {9, 0},
        {9, 7},
        {0, 7}
    };
    region.holes_ = {
        {{1, 1}, {1, 3}, {3, 3}, {3, 1}}
    };
    unsigned good = 0, bad = 0;
    for (const auto& body :
         {Box({2, 3, 4}),
          Cylinder(2., 3.),
          Frustum(3., 1., 4.),
          Tube(3., 1., 4.),
          Ball({1, 2, 3}, 2.),
          Octahedron(),
          Extrude(region, 4.)}) {
        const auto [passed, refused] = Exhaust(body);
        std::cout << body.Counts().faces_ << " faces: " << passed << " manifold selections, "
                  << refused << " pinches rejected\n";
        good += passed;
        bad += refused;
    }
    Require(bad == 120 && good == 1315);
    region.holes_.push_back({
        {5, 1},
        {5, 3},
        {7, 3},
        {7, 1}
    });
    const auto drilled = Kernel::Hold(Extrude(region, 4.));
    Require(bool(drilled));
    const auto caps = Kernel::CopyFacesByIndex(*drilled, Ids{0, 1});
    Require(caps && caps->Rims().size() == 6);
    Inspect(*caps, Ids{0, 1});
    const auto rest = Kernel::UnstitchFaces(*drilled, Ids{0, 1});
    Require(rest && rest->rest_ && rest->rest_->Rims().size() == 6);
    const auto closed = Kernel::Stitch(*rest);
    Require(
        closed && closed->ClosedBody() &&
        closed->ClosedBody()->Native().Volume() == drilled->Native().Volume());
    return 0;
}
