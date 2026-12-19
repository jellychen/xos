/**
 * @file surface-version-test.cc
 * @brief Stresses page isolation, multi-step undo, branch replay and malformed surface rejection.
 */

#include "surface-operator-rollback.h"

#include <surface/access-accelerator.h>
#include <surface/bean/status.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/face/op.h>

#include <array>
#include <cstdio>
#include <future>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Requires both the production validator and the independent test oracle to fail.
 * @param mesh Intentionally malformed mesh with addressable element storage.
 */
void ExpectInvalid(const Mesh& mesh) {
    bool diagnosed = false;
    bool detected  = false;
    try {
        mesh.InspectorTroubleshoot();
    } catch (const std::runtime_error&) {
        diagnosed = true;
    }
    try {
        CheckTopology(mesh);
    } catch (const std::runtime_error&) {
        detected = true;
    }
    RequireSurface(diagnosed && detected, "Corrupt surface escaped inspection");
}

/**
 * @brief Injects a second closed fan and bad loop links into independent branches.
 */
void CheckDiagnostics() {
    const auto root = MakeSample(SampleKind::TORUS, 12, 8, true, 0);
    LabelSurface(*root, 3);
    auto       broken = root->MakeSnapshot();
    const auto before = SurfaceState(*root);
    RequireSurface(root->IsManifoldSurface(true), "Closed torus rejected");
    const auto sheet = MakeSample(SampleKind::SHEET, 4, 5, false, 9);
    RequireSurface(
        sheet->IsManifoldSurface() && !root->TryCommit(*sheet, true),
        "Boundary rule was not enforced");
    const auto edge = Halfedge(0);
    broken->SetPosition(broken->ToVertex(edge), broken->GetPosition(broken->FromVertex(edge)));
    ExpectInvalid(*broken);
    RequireSurface(
        !root->TryCommit(*broken) && SurfaceState(*root) == before, "Collapsed side was published");
    *broken = *root;
    broken->SetNextHalfedge(Halfedge(0), Halfedge(0));
    ExpectInvalid(*broken);

    /*
     * Join two remote vertex handles without joining the incident cycles.
     * A traversal of either fan alone would report an ordinary interior vertex.
     */
    *broken = *root;
    const Vertex lost(51), kept(0);
    for (const auto side : root->Halfedges(lost)) {
        broken->SetVertex(root->OppositeHalfedge(side), kept);
    }
    broken->DeleteVertexUnchecked(lost);
    RequireSurface(
        !root->TryCommit(*broken) && SurfaceState(*root) == before,
        "Published two disjoint fans at one vertex");
    ExpectInvalid(*broken);

    *broken = *root;
    broken->SetFace(Halfedge(1), broken->GetFace(Halfedge(0)));
    ExpectInvalid(*broken);
    root->InspectorTroubleshoot();
    CheckTopology(*root, 0, 0);
}

/**
 * @brief Reproduces unsafe candidates found by comparison with the original surface kernel.
 */
void CheckRejections() {
    for (const unsigned seed : {12u, 69u, 204u, 0u}) {
        const auto kind = static_cast<SampleKind>(seed % 4);
        const auto root =
            MakeSample(kind, 7 + (seed * 17) % 13, 6 + (seed * 31) % 9, (seed / 4) % 2, seed);
        LabelSurface(*root, seed);
        const auto saved = SurfaceState(*root);
        auto       mesh  = root->MakeSnapshot();

        if (seed == 204) {
            /*
             * Deletion touches the existing rim in just one vertex. Keep the selected
             * face deleted and preserve every attribute on the duplicated rim corner.
             */
            const Face face(seed % mesh->FacesSize());
            mesh->DeleteFace(face);
            RequireSurface(
                mesh->VerticesCount() > root->VerticesCount() &&
                    mesh->FacesCount() + 1 == root->FacesCount(),
                "Missing boundary split");
            const auto labels = mesh->GetVertexProperty<uint32_t>("v:sample");
            for (size_t i = root->VerticesSize(); i < mesh->VerticesSize(); ++i) {
                const Vertex duplicate(i);
                const Vertex source(labels[duplicate] - (seed + 1) * 65537u);
                RequireSurface(
                    root->Available(source) &&
                        mesh->GetPosition(duplicate) == root->GetPosition(source),
                    "Split vertex lost its source attributes");
            }
            mesh->InspectorTroubleshoot();
            CheckTopology(*mesh);
            mesh->GarbageCollection();
            mesh->InspectorTroubleshoot();
            CheckTopology(*mesh);
            *mesh = *root;
        } else if (seed == 69) {
            const Halfedge side(138);
            RequireSurface(!mesh->IsCollapseOk(side), "Collapsed triangle accepted");
            mesh->Collapse(side);
            RequireSurface(
                EdgeOps::OP(mesh).Collapse(side, nullptr) && mesh->IsManifoldTopology() &&
                    mesh->VerticesCount() + 1 == root->VerticesCount() &&
                    !Doctor::Inspect(*mesh).IsCleanSurface(),
                "Local contraction changed connectivity or escaped diagnosis");
            *mesh = *root;
        } else {
            const Edge edge(seed == 12 ? 13 : 1);
            RequireSurface(!mesh->IsFlipOk(edge), "Degenerate or polygonal flip accepted");
            mesh->Flip(edge);
        }
        mesh->Flip(Edge());
        mesh->Collapse(Halfedge());
        mesh->DeleteFace(Face());
        RequireSurface(!mesh->RemoveEdge(Edge()), "Invalid edge removal succeeded");
        RequireSurface(
            SurfaceState(*mesh) == saved && SurfaceState(*root) == saved,
            "Rejected operation or rollback changed a retained version");
    }
}

/**
 * @brief Tests snapshot sharing, same-value assignments and independent writes on page boundaries.
 */
void CheckPages() {
    const auto root = MakeSample(SampleKind::TORUS, 64, 49, true, 27);
    LabelSurface(*root, 27);
    const auto saved   = SurfaceState(*root);
    auto       current = root->MakeSnapshot();
    CheckManifold(*current, 0, 0);
    AccessAccelerator cache(current.get());
    cache.Build();
    const Vertex last(kSegmentCellSize - 1), next(kSegmentCellSize), far(2 * kSegmentCellSize);
    Status       edits;
    current->SetPosition(last, root->GetPosition(last));
    RequireSurface(
        !edits.HasDataChanged() && &current->GetPosition(last) == &root->GetPosition(last),
        "A read or unchanged assignment detached a page");
    current->SetPosition(last, root->GetPosition(last) + Point(0, 0, 0.125f));
    RequireSurface(
        edits.HasDataChanged() && &current->GetPosition(last) != &root->GetPosition(last) &&
            &current->GetPosition(next) == &root->GetPosition(next),
        "Wrong detached page");
    auto sibling = current->MakeSnapshot();
    CheckManifold(*sibling, 0, 0);
    current->SetPosition(next, root->GetPosition(next) + Point(0, 0, 0.25f));
    RequireSurface(
        &current->GetPosition(next) != &sibling->GetPosition(next) &&
            &current->GetPosition(far) == &sibling->GetPosition(far),
        "Sibling page sharing failed");
    cache.Release();
    CheckManifold(*current, 0, 0);

    /*
     * A property schema belongs to one version. Test removal, recreation with
     * another type, restoration and cached reads of the original page.
     */
    auto label = current->GetVertexProperty<uint32_t>("v:sample");
    current->RemoveVertexProperty(label);
    auto text  = current->AddVertexProperty<std::string>("v:sample", "old");
    auto named = current->MakeSnapshot();
    CheckManifold(*named, 0, 0);
    text.Set(next, "new");
    RequireSurface(
        named->GetVertexProperty<std::string>("v:sample")[next] == "old",
        "String property leaked through shared storage");
    *current = *root;
    CheckManifold(*current, 0, 0);
    RequireSurface(
        SurfaceState(*current) == saved && SurfaceState(*root) == saved, "Schema rollback failed");
    current->MakeIndependent();
    CheckManifold(*current, 0, 0);
    RequireSurface(
        &current->GetPosition(far) != &root->GetPosition(far) && SurfaceState(*current) == saved,
        "Explicit detachment changed values or kept shared pages");

    /*
     * Independent writers may share an immutable parent. Each writer takes a
     * different branch and repeatedly touches the same physical source page.
     */
    const auto write = [root](unsigned index) {
        auto branch = root->MakeSnapshot();
        auto values = branch->GetVertexProperty<uint32_t>("v:sample");
        for (unsigned i = 0; i < kSegmentCellSize; ++i) {
            values.Set(Vertex(i), index + i);
        }
        return branch;
    };
    std::vector<std::future<std::shared_ptr<Mesh>>> tasks;
#ifdef TS_SERIAL
    constexpr auto kPolicy = std::launch::deferred;
#else
    constexpr auto kPolicy = std::launch::async;
#endif
    for (unsigned i = 0; i < 8; ++i) {
        tasks.push_back(std::async(kPolicy, write, i));
    }
    for (unsigned i = 0; i < tasks.size(); ++i) {
        const auto branch = tasks[i].get();
        CheckManifold(*branch, 0, 0);
        const auto values = branch->GetVertexProperty<uint32_t>("v:sample");
        for (unsigned j = 0; j < kSegmentCellSize; ++j) {
            RequireSurface(values[Vertex(j)] == i + j, "Sibling property write raced");
        }
    }
    RequireSurface(SurfaceState(*root) == saved, "Independent writers changed the retained root");
}

/**
 * @brief Records an edit chain and jumps between nonadjacent versions in both directions.
 */
void CheckChain() {
    auto mesh = MakeSample(SampleKind::TORUS, 38, 31, true, 3);
    LabelSurface(*mesh, 3);
    std::vector<std::shared_ptr<Mesh>> versions;
    AddHistoryAttributes(*mesh);
    std::vector<HistoryEvidence> words;
    for (unsigned step = 0; step < 64; ++step) {
        words.emplace_back(*mesh);
        versions.push_back(mesh->MakeSnapshot());
        words.back().Verify(*versions.back());
        if (step % 4 == 0) {
            const Edge edge((step * 167u) % mesh->EdgesSize());
            RequireSurface(EdgeOps::OP(mesh).CenterSplit(edge).IsValid(), "Chain split rejected");
        } else if (step % 4 == 1) {
            mesh->DeleteFace(Face((step * 79u) % mesh->FacesSize()));
        } else if (step % 4 == 2) {
            mesh->GarbageCollection();
        } else {
            const Vertex vertex((step * 101u) % mesh->VerticesSize());
            mesh->SetPosition(vertex, mesh->GetPosition(vertex) + Point(0.0001f, 0, 0));
            mesh->GetVertexProperty<uint32_t>("v:sample").Set(vertex, step);
        }
        CheckManifold(*mesh);
    }

    const auto restore = [&](size_t i) {
        *mesh = *versions[i];
        words[i].Verify(*mesh);
        auto branch = mesh->MakeSnapshot();
        branch->GetVertexProperty<uint32_t>("v:sample").Set(Vertex(0), 0);
        CheckManifold(*branch);
        words[i].Verify(*versions[i]);
    };
    for (size_t i = versions.size(); i > 0; --i) {
        restore(i - 1);
    }
    for (size_t i = 0; i < versions.size(); ++i) {
        restore(i);
        restore((i * 37) % versions.size());
    }
}

/**
 * @brief Tests full-slot compaction with user properties named like former temporary columns.
 */
void CheckCompaction() {
    auto mesh = MakeSample(SampleKind::SHEET, 8, 8, false, 11);
    LabelSurface(*mesh, 11);
    auto       vertex  = mesh->AddVertexProperty<uint32_t>("v:garbage-collection", 31);
    auto       side    = mesh->AddHalfedgeProperty<uint32_t>("h:garbage-collection", 32);
    auto       face    = mesh->AddFaceProperty<uint32_t>("f:garbage-collection", 33);
    const auto saved   = SurfaceState(*mesh);
    auto       root    = mesh->MakeSnapshot();
    const Face patch[] = {Face(0), Face(1), Face(8), Face(9)};
    RequireSurface(FaceOps::OP(mesh).Delete(patch, 4), "Patch deletion failed");
    CheckManifold(*mesh, 1, 1);
    mesh->GarbageCollection();
    CheckManifold(*mesh, 1, 1);
    RequireSurface(
        vertex[Vertex(0)] == 31 && side[Halfedge(0)] == 32 && face[Face(0)] == 33,
        "Compaction overwrote a user column");
    std::vector<Face> remaining;
    for (const auto f : mesh->Faces()) {
        remaining.push_back(f);
    }
    mesh->DeleteFaces(remaining);
    CheckManifold(*mesh);
    mesh->GarbageCollection();
    RequireSurface(
        !mesh->VerticesSize() && !mesh->FacesSize() && !mesh->EdgesSize(),
        "Empty mesh retained tombstones");
    CheckManifold(*mesh);
    *mesh = *root;
    CheckManifold(*mesh, 1, 1);
    RequireSurface(SurfaceState(*mesh) == saved, "Compaction rollback lost the original mesh");
    const auto verify = [](const auto& column, const auto& elements, unsigned expected) {
        RequireSurface(bool(column), "Compaction lost a user column");
        for (auto item : elements) {
            RequireSurface(column[item] == expected, "Compaction changed an attribute");
        }
    };
    verify(mesh->GetVertexProperty<uint32_t>("v:garbage-collection"), mesh->Vertices(), 31);
    verify(mesh->GetHalfedgeProperty<uint32_t>("h:garbage-collection"), mesh->Halfedges(), 32);
    verify(mesh->GetFaceProperty<uint32_t>("f:garbage-collection"), mesh->Faces(), 33);
}

/**
 * @brief Checks one large labeled surface across a split, deletion, compaction and redo.
 * @param seed Selects topology and grid size, with more than 100000 faces in each sample.
 * @param report Emit the three state fingerprints for the independent reference checker.
 * @return Number of control faces checked.
 */
size_t CheckLarge(unsigned seed, bool report) {
    const auto     kind      = static_cast<SampleKind>(seed % 4);
    const bool     triangles = (seed / 4) % 2 == 0;
    const unsigned width     = 256 + seed % 13;
    const unsigned height    = (triangles ? 208 : 400) + seed % 17;
    auto           root      = MakeSample(kind, width, height, triangles, seed);
    LabelSurface(*root, seed);
    RequireSurface(root->FacesCount() > 100000, "Stress mesh too small");
    const auto before = SurfaceState(*root);

    auto current = root->MakeSnapshot();
    CheckManifold(*current);
    const Edge e((seed * 1543u) % current->EdgesSize());
    RequireSurface(EdgeOps::OP(current).CenterSplit(e).IsValid(), "Large split rejected");
    CheckManifold(*current);
    const auto split  = SurfaceState(*current);
    auto       middle = current->MakeSnapshot();
    current->DeleteFace(Face((seed * 577u) % current->FacesSize()));
    CheckManifold(*current);
    current->GarbageCollection();
    CheckManifold(*current);
    const auto after = SurfaceState(*current);
    const auto redo  = current->MakeSnapshot();
    *current         = *middle;
    CheckManifold(*current);
    RequireSurface(SurfaceState(*current) == split, "Large intermediate undo failed");
    *current = *root;
    CheckManifold(*current);
    RequireSurface(SurfaceState(*current) == before, "Large root undo failed");
    *current = *redo;
    CheckManifold(*current);
    RequireSurface(
        SurfaceState(*current) == after && SurfaceState(*root) == before, "Large redo failed");
    if (report) {
        std::printf(
            "%u,%zu,%016llx,%016llx,%016llx\n",
            seed,
            size_t(root->FacesCount()),
            static_cast<unsigned long long>(SurfaceDigest(before)),
            static_cast<unsigned long long>(SurfaceDigest(split)),
            static_cast<unsigned long long>(SurfaceDigest(after)));
    }
    return root->FacesCount();
}
}

/**
 * @brief Runs the normal regression suite and optional six-figure surface stress cases.
 * @param argc Number of command-line arguments.
 * @param argv Optional model count followed by "reference" to print the state table.
 * @return Nonzero when an invariant fails in any build configuration.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            CheckDiagnostics();
            CheckRejections();
        }
        CheckPages();
        CheckChain();
        CheckCompaction();
        const auto count  = argc > 1 ? std::stoul(argv[1]) : 1;
        const bool report = argc > 2 && std::string_view(argv[2]) == "reference";
        if (report) {
            std::puts("seed,faces,original,split,compact");
        }
        size_t faces = 0;
        for (unsigned i = 0; i < count; ++i) {
            faces += CheckLarge(i, report);
        }
        std::fprintf(
            report ? stderr : stdout,
            "Verified 64 versions, 192 restores and %zu large models with %zu faces\n",
            size_t(count),
            faces);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Surface history error: %s\n", error.what());
        return 1;
    }
}
