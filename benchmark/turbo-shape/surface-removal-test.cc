/**
 * @file surface-removal-test.cc
 * @brief Checks local removals against the boundary of the retained face set.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Model = std::shared_ptr<Mesh>;

/**
 * @brief Checks all custom columns and coordinates, including the deleted slots.
 * @param source Labeled original model.
 * @param result Edited branch, before compaction.
 */
void CheckValues(const Mesh& source, const Mesh& result) {
    const auto check = [](auto left, auto right, const auto& elements) {
        for (auto handle : elements) {
            RequireSurface(left[handle] == right[handle], "Changed property");
        }
    };
    check(
        source.GetVertexProperty<uint32_t>("v:sample"),
        result.GetVertexProperty<uint32_t>("v:sample"),
        source.Vertices());
    check(
        source.GetEdgeProperty<uint32_t>("e:sample"),
        result.GetEdgeProperty<uint32_t>("e:sample"),
        source.Edges());
    check(
        source.GetHalfedgeProperty<uint32_t>("h:sample"),
        result.GetHalfedgeProperty<uint32_t>("h:sample"),
        source.Halfedges());
    check(
        source.GetFaceProperty<uint32_t>("f:sample"),
        result.GetFaceProperty<uint32_t>("f:sample"),
        source.Faces());
    for (auto vertex : source.Vertices()) {
        RequireSurface(source.GetPosition(vertex) == result.GetPosition(vertex), "Moved vertex");
    }
}

/**
 * @brief Verifies atomic failure or exact undo and redo of a published branch.
 * @param source Immutable parent.
 * @param before Original serialized state.
 * @param branch Candidate after the operation.
 * @param accepted Actual decision.
 * @return Digest of the resulting state for comparison across builds.
 */
uint64_t
CheckHistory(const Mesh& source, const std::vector<uint32_t>& before, Mesh& branch, bool accepted) {
    RequireSurface(SurfaceState(source) == before, "Parent was modified");
    CheckManifold(branch);
    if (!accepted) {
        RequireSurface(
            branch.SharesStateWith(source) && SurfaceState(branch) == before,
            "Rejected edit changed its input");
        return 0;
    }

    CheckValues(source, branch);
    const auto after = SurfaceState(branch);
    const auto redo  = branch.MakeSnapshot();
    CheckManifold(*redo);
    branch = source;
    CheckManifold(branch);
    RequireSurface(SurfaceState(branch) == before, "Undo mismatch");
    branch = *redo;
    CheckManifold(branch);
    RequireSurface(SurfaceState(branch) == after, "Redo mismatch");
    return SurfaceDigest(after);
}

/**
 * @brief Computes the boundary graph independently of halfedge fan traversal.
 * @param source Original manifold.
 * @param removed Face membership by slot.
 * @param result Result of deleting the selected elements.
 * @param accepted Actual decision to compare with the boundary degrees.
 */
void CheckPatch(
    const Mesh&              source,
    const std::vector<bool>& removed,
    const Mesh&              result,
    bool                     accepted) {
    std::vector<unsigned> degree(source.VerticesSize());
    std::vector<bool>     live(source.VerticesSize());
    const auto            kept = [&](Face f) { return f.IsValid() && !removed[f.Index()]; };
    for (auto edge : source.Edges()) {
        const bool a = kept(source.GetFace(edge, 0)), b = kept(source.GetFace(edge, 1));
        if (accepted) {
            RequireSurface(result.Available(edge) == (a || b), "Wrong retained edge");
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto v = source.GetVertex(edge, i).Index();
            degree[v] += a != b;
            if (a || b) {
                live[v] = true;
            }
        }
    }
    const bool legal =
        std::all_of(degree.begin(), degree.end(), [](unsigned n) { return n == 0 || n == 2; });
    RequireSurface(accepted == legal, "Boundary degree and deletion decision disagree");
    if (!accepted) {
        return;
    }

    for (auto vertex : source.Vertices()) {
        RequireSurface(result.Available(vertex) == live[vertex.Index()], "Wrong retained vertex");
    }
    for (auto face : source.Faces()) {
        RequireSurface(result.Available(face) == kept(face), "Wrong retained face");
        if (kept(face)) {
            for (auto h : source.Halfedges(face)) {
                RequireSurface(
                    result.GetFace(h) == face && result.ToVertex(h) == source.ToVertex(h) &&
                        result.NextHalfedge(h) == source.NextHalfedge(h),
                    "Changed face winding");
            }
        }
    }
}

/**
 * @brief Enumerates nonempty selections and derives the deleted faces from original corners.
 * @tparam Handle Face, edge or vertex selected by the caller.
 * @param name Fixture identifier.
 * @param source Fresh sample without tombstones.
 * @param stress Enables exhaustive enumeration instead of a deterministic subset.
 */
template <typename Handle>
void Exercise(const char* name, const Model& source, bool stress) {
    LabelSurface(*source, 27);
    const auto            before = SurfaceState(*source);
    std::vector<uint32_t> masks(source->FacesSize());
    unsigned              slots = 0;
    for (auto f : source->Faces()) {
        for (auto h : source->Halfedges(f)) {
            unsigned index = f.Index();
            if constexpr (std::is_same_v<Handle, Edge>) {
                index = source->GetEdge(h).Index();
            } else if constexpr (std::is_same_v<Handle, Vertex>) {
                index = source->ToVertex(h).Index();
            }
            RequireSurface(index < 24, "Fixture too large for exhaustive enumeration");
            masks[f.Index()] |= 1u << index;
            slots = std::max(slots, index + 1);
        }
    }

    const unsigned      limit  = (1u << slots) - 1;
    const unsigned      trials = stress ? limit : std::min(512u, limit);
    std::vector<bool>   removed(masks.size());
    std::vector<Handle> selection;
    unsigned            successes = 0;
    uint64_t            digest    = 0;
    for (unsigned i = 1; i <= trials; ++i) {
        const unsigned mask = static_cast<uint64_t>(i) * limit / trials;
        selection.clear();
        for (unsigned j = 0; j < slots; ++j) {
            if (mask & (1u << j)) {
                selection.emplace_back(j);
            }
        }
        for (size_t j = 0; j < masks.size(); ++j) {
            removed[j] = (masks[j] & mask) != 0;
        }
        auto branch = source->MakeSnapshot();
        bool accepted;
        if constexpr (std::is_same_v<Handle, Face>) {
            accepted = FaceOps::OP(branch).Delete(selection.data(), selection.size());
        } else if constexpr (std::is_same_v<Handle, Edge>) {
            accepted = EdgeOps::OP(branch).Delete(selection.data(), selection.size());
        } else {
            accepted = VertexOps::OP(branch).Delete(selection.data(), selection.size());
        }
        try {
            CheckPatch(*source, removed, *branch, accepted);
            const auto value = CheckHistory(*source, before, *branch, accepted);
            digest           = (digest ^ value ^ mask) * 1099511628211ull;
        } catch (...) {
            std::fprintf(stderr, "%s selection %#x\n", name, mask);
            throw;
        }
        successes += accepted;
    }
    std::printf(
        "%s,%u,%u,%llu\n",
        name,
        successes,
        trials - successes,
        static_cast<unsigned long long>(digest));
}

/**
 * @brief Compares both dissolve overloads with the union of the original oriented rings.
 * @param source Labeled model, possibly containing existing tombstones.
 * @param name Fixture identifier.
 */
void CheckDissolve(const Model& source, const char* name) {
    const auto before = SurfaceState(*source);
    unsigned   count = 0, successes = 0;
    uint64_t   digest = 0;
    for (auto edge : source->Edges()) {
        const auto a = source->GetFace(edge, 0), b = source->GetFace(edge, 1);
        unsigned   common = 0;
        if (a.IsValid() && b.IsValid()) {
            for (auto x : source->Vertices(a)) {
                for (auto y : source->Vertices(b)) {
                    common += x == y;
                }
            }
        }
        for (unsigned mode = 0; mode < 3; ++mode) {
            auto        branch = source->MakeSnapshot();
            EdgeOps::OP op(branch);
            const bool  ok =
                mode == 2 ? op.Dissolve(edge) : op.Dissolve(source->GetHalfedge(edge, mode));
            RequireSurface(ok == (common == 2), "Wrong dissolve decision");
            if (ok) {
                RequireSurface(
                    !branch->Available(edge) && !branch->Available(a) &&
                        branch->FacesCount() + 1 == source->FacesCount() &&
                        branch->EdgesCount() + 1 == source->EdgesCount() &&
                        branch->VerticesCount() == source->VerticesCount(),
                    "Wrong dissolve counts");
                for (auto h : source->Halfedges()) {
                    if (source->GetEdge(h) == edge) {
                        continue;
                    }
                    const auto face = source->GetFace(h);
                    RequireSurface(
                        branch->Available(h) && branch->ToVertex(h) == source->ToVertex(h) &&
                            branch->GetFace(h) == (face == a ? b : face),
                        "Wrong joined path");
                }
            }
            digest = (digest ^ CheckHistory(*source, before, *branch, ok)) * 1099511628211ull;
            successes += ok;
            ++count;
        }
    }
    std::printf(
        "%s,%u,%u,%llu\n",
        name,
        successes,
        count - successes,
        static_cast<unsigned long long>(digest));
}

/**
 * @brief Splits an n-gon and removes consecutive and separated wedges around the new center.
 * @param sides Valence of the new vertex.
 */
void CheckFan(unsigned sides) {
    const auto source = MakeSample(SampleKind::PRISM, sides, 3, false, 11);
    LabelSurface(*source, 11);
    const auto                                     before = SurfaceState(*source);
    const Face                                     cap(source->FacesSize() - 1);
    const Vertex                                   center(source->VerticesSize());
    auto                                           fan = source->MakeSnapshot();
    std::shared_ptr<FaceOps::OPCenterSplitContext> context;
    RequireSurface(FaceOps::OP(fan).CenterSplit(cap, context), "Rejected a convex cap");
    RequireSurface(
        fan->VerticesCount() == source->VerticesCount() + 1 &&
            fan->EdgesCount() == source->EdgesCount() + sides &&
            fan->FacesCount() + 1 == source->FacesCount() + sides,
        "Wrong fan counts");
    CheckTopology(*fan, 0, 2);
    std::vector<Face> triangles;
    glm::dvec3        sum(0);
    for (auto h : source->Halfedges(cap)) {
        const auto p = source->ToVertexPosition(h);
        sum += glm::dvec3(p[0], p[1], p[2]);
        const auto spoke = fan->NextHalfedge(h);
        RequireSurface(
            fan->FromVertex(h) == source->FromVertex(h) &&
                fan->ToVertex(h) == source->ToVertex(h) && fan->ToVertex(spoke) == center &&
                fan->NextHalfedge(fan->NextHalfedge(spoke)) == h,
            "Wrong triangle winding");
        triangles.push_back(fan->GetFace(h));
    }
    for (int axis = 0; axis < 3; ++axis) {
        RequireSurface(
            std::abs(fan->GetPosition(center)[axis] - sum[axis] / sides) < 1.e-5,
            "Wrong split center");
    }
    auto       digest    = CheckHistory(*source, before, *fan, true);
    const auto split     = SurfaceState(*fan);
    unsigned   successes = 1;
    for (unsigned width = 1; width <= sides; ++width) {
        auto              branch = fan->MakeSnapshot();
        std::vector<Face> patch(triangles.begin(), triangles.begin() + width);
        if (width + 2 < sides && width % 2) {
            patch.push_back(triangles[width + 1]);
        }
        std::vector<bool> removed(fan->FacesSize());
        for (auto f : patch) {
            removed[f.Index()] = true;
        }
        std::reverse(patch.begin(), patch.end());
        const bool ok = FaceOps::OP(branch).Delete(patch.data(), patch.size());
        CheckPatch(*fan, removed, *branch, ok);
        digest = (digest ^ CheckHistory(*fan, split, *branch, ok)) * 1099511628211ull;
        successes += ok;
    }
    std::printf(
        "cap-%u,%u,%u,%llu\n",
        sides,
        successes,
        sides + 1 - successes,
        static_cast<unsigned long long>(digest));
}

/**
 * @brief Rejects a broken selected ring and incompatible attributes without publishing a fan.
 */
void CheckRejectedSplits() {
    const auto source = MakeSample(SampleKind::SHEET, 4, 4, false, 13);
    LabelSurface(*source, 13);
    const Face face(5);
    const auto reject = [&](Model& mesh) {
        const auto                                     saved  = mesh->MakeSnapshot();
        const auto                                     before = SurfaceState(*mesh);
        std::shared_ptr<FaceOps::OPCenterSplitContext> context;
        RequireSurface(
            !FaceOps::OP(mesh).CenterSplit(face, context) && mesh->SharesStateWith(*saved) &&
                SurfaceState(*mesh) == before,
            "Failed center split published a partial edit");
    };

    auto       broken = source->MakeSnapshot();
    const auto h      = broken->GetHalfedge(face);
    broken->SetNextHalfedge(h, h);
    reject(broken);
    const auto saved = broken->MakeSnapshot();
    RequireSurface(
        !FaceOps::OP(broken).Delete(face) && broken->SharesStateWith(*saved),
        "Broken ring was deleted");

    for (const auto* name : {"v:tex", "h:tex", "v:topo:color", "h:topo:color", "v:normal"}) {
        auto mesh = source->MakeSnapshot();
        if (name[0] == 'v') {
            mesh->AddVertexProperty<uint32_t>(name, 7);
        } else {
            mesh->AddHalfedgeProperty<uint32_t>(name, 7);
        }
        reject(mesh);
    }
    CheckTopology(*source, 1, 1);
}

/**
 * @brief Covers duplicate handles, intermediate pinches, stale selections and existing holes.
 */
void CheckSequence() {
    auto mesh = MakeSample(SampleKind::SHEET, 8, 8, false, 73);
    LabelSurface(*mesh, 73);
    const auto parent  = mesh->MakeSnapshot();
    const Face patch[] = {
        Face(18), Face(27), Face(19), Face(19), Face(18), Face(19), Face(27), Face(18), Face(18)};
    RequireSurface(
        !FaceOps::OP(mesh).Delete(patch, 2) && mesh->SharesStateWith(*parent),
        "Accepted a permanent pinch");
    RequireSurface(FaceOps::OP(mesh).Delete(patch, std::size(patch)), "Rejected a connected patch");
    CheckTopology(*mesh, 2);
    const auto after   = mesh->MakeSnapshot();
    const Face stale[] = {Face(20), Face(18)};
    RequireSurface(
        !FaceOps::OP(mesh).Delete(stale, 2) && !EdgeOps::OP(mesh).Delete(Edge()) &&
            !VertexOps::OP(mesh).Delete(Vertex()) && !EdgeOps::OP(mesh).Dissolve(Halfedge()) &&
            mesh->SharesStateWith(*after),
        "Changed mesh for a stale selection");
    CheckDissolve(mesh, "sheet-hole");
    CheckTopology(*parent, 1);

    auto closed = MakeSample(SampleKind::PRISM, 5, 3, false, 3, true);
    LabelSurface(*closed, 3);
    CheckDissolve(closed, "mixed-prism");
    RequireSurface(EdgeOps::OP(closed).Dissolve(Edge(0)), "First dissolve failed");
    CheckDissolve(closed, "merged-prism");

    auto prism = MakeSample(SampleKind::PRISM, 4, 3, false, 17);
    LabelSurface(*prism, 17);
    RequireSurface(EdgeOps::OP(prism).Dissolve(Edge(0)), "Cap dissolve failed");
    CheckDissolve(prism, "shared-path");
}

}

/**
 * @brief Checks removals on open meshes and periodic manifolds.
 * @param argc Argument count.
 * @param argv Optional --stress for every selection of each fixture.
 * @return Nonzero if any independently computed result disagrees.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--stress")) {
            return 2;
        }
        const bool stress = argc == 2;
        std::puts("fixture,accepted,rejected,digest");
        CheckRejectedSplits();
        CheckSequence();
        for (unsigned sides : {3, 4, 5, 17, 257}) {
            CheckFan(sides);
        }
        Exercise<Face>("sheet-quad", MakeSample(SampleKind::SHEET, 4, 4, false, 5), stress);
        Exercise<Face>("sheet-tri", MakeSample(SampleKind::SHEET, 3, 3, true, 6), stress);
        Exercise<Face>("torus-quad", MakeSample(SampleKind::TORUS, 3, 3, false, 7), stress);
        Exercise<Edge>("torus-edge", MakeSample(SampleKind::TORUS, 3, 3, false, 8), stress);
        Exercise<Vertex>("torus-vertex", MakeSample(SampleKind::TORUS, 3, 3, false, 9), stress);
        Exercise<Vertex>("sheet-vertex", MakeSample(SampleKind::SHEET, 3, 3, true, 10), stress);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
