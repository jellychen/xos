/**
 * @file surface-history-test.cc
 * @brief Tests operator isolation, exact rollback and branching on open and closed surfaces.
 */

#include "surface-history-effects.h"
#include "surface-operator-rollback.h"

#include <surface/algorithms/subdivision.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/edge/op-ringcut-context.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-center-split-context.h>
#include <surface/operator/face/op-haulout-context.h>
#include <surface/operator/face/op-extrude-context.h>
#include <surface/operator/vertex/op.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks atomic high-level deletion and separately replays the raw compatibility history.
 * @param mesh Test branch used for the legacy ordered state stream.
 * @param edit Checked operator, which may refuse a pinched result.
 * @param erase Low-level operation retaining the original split-fan semantics.
 * @param replay Optional output used only when reproducing Layer3D reference rows.
 * @return Public decision, or true for an explicitly requested reference reproduction.
 */
template <class Edit, class Erase>
bool CheckDeletion(
    std::shared_ptr<Mesh>& mesh,
    const Edit&            edit,
    const Erase&           erase,
    std::shared_ptr<Mesh>* replay) {
    if (!replay) {
        const bool accepted = edit();
        CheckManifold(*mesh);
        return accepted;
    }

    auto       raw      = mesh->MakeSnapshot();
    const auto original = SurfaceState(*mesh);
    const auto vertices = mesh->VerticesSize();
    erase(*raw);
    const bool accepted = edit();
    CheckManifold(*mesh);
    if (raw->VerticesSize() != vertices) {
        RequireSurface(
            !accepted && SurfaceState(*mesh) == original,
            "Pinched deletion changed the live version");

        /*
         * Only the Layer3D compatibility stream needs a copy of the split fan.
         * No split vertex is published by the operator.
         */
        *replay = raw;
    } else {
        RequireSurface(
            accepted && SurfaceState(*raw) == SurfaceState(*mesh),
            "Valid deletion diverged from the unmodified reference");
    }
    return true;
}

/**
 * @brief Evaluates a single edit on a fresh copy of the same labeled control mesh.
 * @param mesh Surface modified in place.
 * @param name Deterministic operation name.
 * @param seed Chooses the affected element and edit parameters.
 * @param target Records the chosen edge or halfedge for deterministic replay.
 * @param replay Optional output for compatibility comparisons on temporary copies.
 * @return False when the topology has no eligible element for the requested edit.
 */
bool ApplyEdit(
    std::shared_ptr<Mesh>& mesh,
    std::string_view       name,
    unsigned               seed,
    uint32_t&              target,
    std::shared_ptr<Mesh>* replay) {
    const Vertex   v(seed % mesh->VerticesSize());
    const Edge     e(seed % mesh->EdgesSize());
    const Halfedge h(seed % mesh->HalfedgesSize());
    const Face     f(seed % mesh->FacesSize());

    /*
     * Exercise both selection transforms and full-mesh transforms. A small offset
     * keeps the local winding unchanged on the finest sampled grid.
     */
    if (name == "vertex-transform" || name == "edge-transform") {
        glm::mat4 shift(1);
        shift[3] = glm::vec4(0.001f, -0.002f, 0.003f, 1);
        return name == "vertex-transform" ? VertexOps::OP(mesh).Transform(&v, 1, shift)
                                          : EdgeOps::OP(mesh).Transform(&e, 1, shift);
    }
    if (name == "vertex-delete") {
        return CheckDeletion(
            mesh,
            [&] { return VertexOps::OP(mesh).Delete(v); },
            [&](Mesh& raw) { raw.DeleteVertex(v); },
            replay);
    }
    if (name == "edge-delete") {
        return CheckDeletion(
            mesh,
            [&] { return EdgeOps::OP(mesh).Delete(e); },
            [&](Mesh& raw) { raw.DeleteEdge(e); },
            replay);
    }
    if (name == "slant-split") {
        return EdgeOps::OP(mesh).CenterSplitSlant(h).IsValid();
    }
    if (name == "center-offset") {
        auto context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
        if (!FaceOps::OP(mesh).CenterSplit(f, context)) {
            return false;
        }
        CheckManifold(*mesh);
        return context->SetOffset(0.03125f);
    }
    if (name == "inset") {
        auto context = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        if (!FaceOps::OP(mesh).Inset(&f, 1, false, context)) {
            return false;
        }
        CheckManifold(*mesh);
        return context->SetOffset(0.005f);
    }
    if (name == "connect") {
        if (mesh->Valence(f) < 4) {
            return false;
        }
        const auto start    = mesh->GetHalfedge(f);
        const auto opposite = mesh->NextHalfedge(mesh->NextHalfedge(start));
        return VertexOps::OP(mesh)
            .Connect(mesh->ToVertex(start), mesh->ToVertex(opposite))
            .IsValid();
    }
    if (name == "ring-cut") {
        if (!mesh->IsQuadMesh()) {
            return false;
        }
        auto context = std::make_shared<EdgeOps::OPRingcutContext>(mesh);
        return EdgeOps::OP(mesh).RingCut(e, context).IsValid();
    }

    if (name == "attributes") {
        mesh->GetVertexProperty<uint32_t>("v:sample").Set(v, 17);
        mesh->GetEdgeProperty<uint32_t>("e:sample").Set(e, 23);
        mesh->GetHalfedgeProperty<uint32_t>("h:sample").Set(h, 29);
        mesh->GetFaceProperty<uint32_t>("f:sample").Set(f, 31);
        return true;
    }
    if (name == "move") {
        const auto point = mesh->GetPosition(v);
        mesh->SetPosition(v, point + Point(0.002f, -0.003f, 0.001f));
        return true;
    }
    if (name == "transform") {
        glm::mat4 matrix(1);
        matrix[3] = glm::vec4(0.125f, -0.25f, 0.5f, 1);
        return VertexOps::OP(mesh).Transform(matrix);
    }
    if (name == "edge-split") {
        return EdgeOps::OP(mesh).CenterSplit(e).IsValid();
    }
    if (name == "face-split") {
        Point center(0);
        int   count = 0;
        for (const auto vertex : mesh->Vertices(f)) {
            center += mesh->GetPosition(vertex);
            ++count;
        }
        return mesh->Split(f, center / Scalar(count)).IsValid();
    }
    if (name == "extrude") {
        auto context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        if (!FaceOps::OP(mesh).Extrude(&f, 1, context)) {
            return false;
        }
        CheckManifold(*mesh);
        return context->SetOffset(0.0625f);
    }
    if (name == "delete" || name == "compact") {
        const bool accepted = CheckDeletion(
            mesh,
            [&] { return FaceOps::OP(mesh).Delete(f); },
            [&](Mesh& raw) { raw.DeleteFace(f); },
            replay);
        if (accepted && name == "compact") {
            (replay && *replay ? *replay : mesh)->GarbageCollection();
        }
        return accepted;
    }
    if (name == "catmull") {
        CatmullClarkSubdivision(*mesh);
        return true;
    }
    if (name == "linear") {
        LinearSubdivision(*mesh);
        return true;
    }
    if (name == "triangulate") {
        return !mesh->IsTriangleMesh() && FaceOps::OP(mesh).Triangulate();
    }

    /*
     * Prefer an interior edge that can be removed without changing the boundary.
     * A flip additionally needs a legal opposite diagonal in two triangular faces.
     */
    if (!mesh->IsTriangleMesh()) {
        return false;
    }
    for (size_t i = 0; i < mesh->EdgesSize(); ++i) {
        const Edge candidate((seed + i) % mesh->EdgesSize());
        if (mesh->IsBoundary(candidate)) {
            continue;
        }
        const auto side = mesh->GetHalfedge(candidate, 0);
        if (name == "flip" && mesh->IsFlipOk(candidate)) {
            const auto a = mesh->ToVertex(mesh->NextHalfedge(side));
            const auto b = mesh->ToVertex(mesh->NextHalfedge(mesh->OppositeHalfedge(side)));
            const auto d = mesh->GetPosition(a) - mesh->GetPosition(b);
            const auto length =
                mesh->GetPosition(mesh->ToVertex(side)) - mesh->GetPosition(mesh->FromVertex(side));
            if (Dot(d, d) > 1.8 * Dot(length, length)) {
                continue;
            }
            target = candidate.Index();
            mesh->Flip(candidate);
            return true;
        }
        if (name == "collapse" && !mesh->IsBoundary(mesh->FromVertex(side)) &&
            !mesh->IsBoundary(mesh->ToVertex(side)) && mesh->IsCollapseOk(side)) {
            target = side.Index();
            mesh->Collapse(side);
            return true;
        }
        if (name == "dissolve" && mesh->IsRemovalOk(candidate)) {
            target = candidate.Index();
            return mesh->RemoveEdge(candidate);
        }
    }
    return false;
}

/**
 * @brief Verifies a base version, an edited version and an independent sibling branch.
 * @param root Initial surface retained throughout all edits for this fixture.
 * @param saved Exact unmodified state of the base version.
 * @param name Operation to apply.
 * @param seed Fixture identifier used for reproduction.
 * @param output Whether to write the complete comparison digest stream.
 * @return One for an executed edit or zero when it is inapplicable.
 */
size_t Trial(
    const std::shared_ptr<Mesh>& root,
    const HistoryEvidence&       saved,
    std::string_view             name,
    unsigned                     seed,
    bool                         output) {
    const bool extended = !saved.attributes_.empty();
    auto       current  = root->MakeSnapshot();
    saved.Verify(*current);
    uint32_t              target = 0;
    std::shared_ptr<Mesh> replay;
    if (!ApplyEdit(current, name, seed, target, extended ? nullptr : &replay)) {
        saved.Verify(*current);
        saved.Verify(*root);
        return 0;
    }
    if (replay) {
        saved.Verify(*current);
        saved.Verify(*root);
        current = replay;
    }
    CheckManifold(*current);
    if (extended) {
        Effects::Verify(*root, *current, name, seed, target);
    }
    const HistoryEvidence changed(*current, extended);
    RequireSurface(changed.state_ != saved.state_, "Successful operation had no effect");
    saved.Verify(*root);

    /*
     * Restore through assignment so all built-in handles must rebind. Mutate the restored
     * version before redo to catch delayed writes through stale page pointers.
     */
    auto redo = current->MakeSnapshot();
    changed.Verify(*redo);
    *current = *root;
    saved.Verify(*current);
    const Vertex first(0);
    current->SetPosition(first, current->GetPosition(first) + Point(0, 0, 0.0005f));
    current->GetVertexProperty<uint32_t>("v:sample").Set(first, 0);
    if (extended) {
        current->GetVertexProperty<glm::vec3>("v:topo:color").Set(first, {1, -1, -0.0f});
        const auto h = current->GetHalfedge(first);
        current->GetHalfedgeProperty<glm::vec2>("h:topo:uv").Set(h, {-1, -2});
    }
    CheckManifold(*current);
    const HistoryEvidence branch(*current, extended);
    const auto            sibling = current->MakeSnapshot();
    branch.Verify(*sibling);
    RequireSurface(branch.state_ != saved.state_, "Missing sibling change");
    saved.Verify(*root);

    *current = *redo;
    changed.Verify(*current);
    current->MakeIndependent();
    changed.Verify(*current);
    *current = *root;
    saved.Verify(*current);
    branch.Verify(*sibling);
    changed.Verify(*redo);
    if (output) {
        std::printf(
            "%u,%.*s,%u,%016llx,%016llx,%016llx",
            seed,
            int(name.size()),
            name.data(),
            target,
            static_cast<unsigned long long>(SurfaceDigest(saved.state_)),
            static_cast<unsigned long long>(SurfaceDigest(changed.state_)),
            static_cast<unsigned long long>(SurfaceDigest(branch.state_)));
        if (extended) {
            std::printf(
                ",%016llx,%016llx,%016llx",
                static_cast<unsigned long long>(SurfaceDigest(saved.attributes_)),
                static_cast<unsigned long long>(SurfaceDigest(changed.attributes_)),
                static_cast<unsigned long long>(SurfaceDigest(branch.attributes_)));
        }
        std::putchar('\n');
    }
    return 1;
}
}

/**
 * @brief Exercises every applicable edit on a deterministic range of surface fixtures.
 * @param argc Number of command-line arguments including the program name.
 * @param argv Optional sample count, initial seed and operation filter or --attributes.
 * @return Nonzero on the first snapshot or topology mismatch.
 */
int main(int argc, char** argv) {
    const unsigned count = argc > 1 ? std::stoul(argv[1]) : 32;
    const unsigned start = argc > 2 ? std::stoul(argv[2]) : 0;
    const bool extended  = argc == 1 || (argc > 3 && std::string_view(argv[3]) == "--attributes");
    constexpr std::array kOperations{
        "attributes",     "move",          "transform",   "edge-split",  "face-split",
        "extrude",        "delete",        "compact",     "catmull",     "linear",
        "triangulate",    "flip",          "collapse",    "dissolve",    "vertex-transform",
        "edge-transform", "vertex-delete", "edge-delete", "slant-split", "center-offset",
        "inset",          "connect",       "ring-cut"};
    constexpr std::array kBoundaries{1, 2, 0, 0};
    constexpr std::array kEuler{1, 0, 0, 2};
    size_t               edits = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned seed    = start + i;
        const auto     kind    = static_cast<SampleKind>(seed % 4);
        const unsigned columns = 7 + (seed * 17) % 13, rows = 6 + (seed * 31) % 9;
        const bool     triangles = (seed / 4) % 2;
        auto           root      = MakeSample(kind, columns, rows, triangles, seed);
        LabelSurface(*root, seed);
        if (extended) {
            AddHistoryAttributes(*root);
        }
        CheckManifold(*root, kBoundaries[seed % 4], kEuler[seed % 4]);
        const HistoryEvidence saved(*root, extended);

        for (std::string_view name : kOperations) {
            if (!extended && argc > 3 && name != argv[3]) {
                continue;
            }
            try {
                edits += Trial(root, saved, name, seed, argc > 1);
            } catch (const std::exception& error) {
                std::fprintf(
                    stderr,
                    "Surface %u %.*s failed with %s\n",
                    seed,
                    int(name.size()),
                    name.data(),
                    error.what());
                return 1;
            }
        }
    }
    std::fprintf(stderr, "Checked %u surfaces and %zu edit histories\n", count, edits);
    return edits == 0;
}
