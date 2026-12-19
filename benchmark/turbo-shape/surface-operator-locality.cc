/**
 * @file surface-operator-locality.cc
 * @brief Keeps the edited cube identical while adding unrelated closed components.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>
#include <surface/operator/face/op-extract-context.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Compares every remote original slot with its position, owner and links after a local edit.
 * @param source First cube followed by zero or more disjoint cubes.
 * @param result Edited first cube with newly appended slots.
 */
void CheckRemote(const Mesh& source, const Mesh& result) {
    for (size_t i = 8; i < source.VerticesSize(); ++i) {
        const Vertex v(i);
        RequireSurface(
            result.Available(v) && source.GetPosition(v) == result.GetPosition(v) &&
                source.GetHalfedge(v) == result.GetHalfedge(v),
            "Remote vertex changed");
    }
    for (size_t i = 24; i < source.HalfedgesSize(); ++i) {
        const Halfedge h(i);
        RequireSurface(
            result.Available(h) && source.GetFace(h) == result.GetFace(h) &&
                source.ToVertex(h) == result.ToVertex(h) &&
                source.NextHalfedge(h) == result.NextHalfedge(h) &&
                source.PrevHalfedge(h) == result.PrevHalfedge(h),
            "Remote halfedge changed");
    }
    for (size_t i = 6; i < source.FacesSize(); ++i) {
        const Face f(i);
        RequireSurface(
            result.Available(f) && source.GetHalfedge(f) == result.GetHalfedge(f),
            "Remote face changed");
    }
}

/**
 * @brief Exercises every nonempty face subset, including touching islands and periodic seams.
 * @param input Manifold quad fixture with at most nine faces.
 */
void CheckPatches(const std::shared_ptr<Mesh>& input) {
    LabelSurface(*input, 6);
    const auto original = SurfaceState(*input);
    const auto faces    = input->FacesCount();
    RequireSurface(faces <= 9 && input->IsManifoldTopology(), "Invalid selection fixture");
    for (unsigned bits = 1; bits < (1U << faces); ++bits) {
        std::vector<Face> selected;
        const auto marked = [&](Face f) { return f.IsValid() && ((bits >> f.Index()) & 1U); };
        for (auto f : input->Faces()) {
            if (marked(f)) {
                selected.push_back(f);
            }
        }

        /*
         * Count exposed sides directly on the undirected input edges.
         * Two outgoing rim arcs at a vertex would pinch a retained disk.
         */
        size_t                               walls = 0;
        std::array<bool, 2>                  simple{true, true};
        std::array<std::vector<unsigned>, 2> rim;
        for (auto& degree : rim) {
            degree.resize(input->VerticesSize());
        }
        for (auto edge : input->Edges()) {
            const auto a     = input->GetHalfedge(edge, 0);
            const auto b     = input->OppositeHalfedge(a);
            const auto left  = input->GetFace(a);
            const auto right = input->GetFace(b);
            walls += marked(left) != marked(right);
            for (unsigned part : {0U, 1U}) {
                const bool ownsLeft  = left.IsValid() && marked(left) == (part == 1);
                const bool ownsRight = right.IsValid() && marked(right) == (part == 1);
                if (ownsLeft != ownsRight) {
                    const auto v = input->FromVertex(ownsLeft ? a : b);
                    simple[part] &= ++rim[part][v.Index()] == 1;
                }
            }
        }

        const auto count = selected.size();
        const auto data  = selected.data();
        const auto run   = [&](const char* name, bool expected, size_t goal, const auto& edit) {
            auto        mesh = input->MakeSnapshot();
            FaceOps::OP op(mesh);
            const bool  accepted = edit(mesh, op);
            RequireSurface(accepted == expected && SurfaceState(*input) == original, name);
            if (!accepted) {
                RequireSurface(
                    mesh->SharesStateWith(*input) && SurfaceState(*mesh) == original, name);
                return;
            }
            RequireSurface(mesh->FacesCount() == goal && mesh->IsManifoldTopology(), name);
        };
        /*
         * The independent Blender region fixtures establish one quad per exposed
         * edge, including reentrant corners. A complete open sheet also retains
         * its reversed base. No internal edge may become a wall.
         */
        const auto verify = [&](const Mesh& mesh) {
            for (auto face : selected) {
                RequireSurface(mesh.Valence(face) == 4, "Changed cap face degree");
                for (auto h : input->Halfedges(face)) {
                    const auto other = input->GetFace(input->OppositeHalfedge(h));
                    if (marked(other)) {
                        RequireSurface(
                            mesh.GetFace(h) == face &&
                                mesh.GetFace(mesh.OppositeHalfedge(h)) == other,
                            "Separated a selected internal edge");
                    } else {
                        const auto wall = mesh.GetFace(h);
                        RequireSurface(
                            wall.Index() >= faces && mesh.Valence(wall) == 4 &&
                                mesh.GetFace(mesh.OppositeHalfedge(
                                    mesh.NextHalfedge(mesh.NextHalfedge(h)))) == face,
                            "Expected exactly one quadrilateral wall from base to cap");
                    }
                }
            }
            return true;
        };
        const auto base = count == faces && walls ? faces : 0;
        run("Patch extrusion", walls > 0, faces + walls + base, [&](auto& m, auto& op) {
            auto ctx = std::make_shared<FaceOps::OPExtrudeContext>(m);
            return op.Extrude(data, count, ctx) && ctx->SetOffset(.05f) && verify(*m);
        });
        for (bool separate : {false, true}) {
            const auto added = separate ? 4 * count : walls;
            run("Patch inset", added > 0, faces + added, [&](auto& m, auto& op) {
                auto ctx = std::make_shared<FaceOps::OPHauloutContext>(m);
                return op.Inset(data, count, separate, ctx) && ctx->SetOffset(.05f) &&
                       (separate || verify(*m));
            });
        }
        run("Patch extraction", simple[1], faces + count, [&](auto& m, auto& op) {
            auto ctx = std::make_shared<FaceOps::OPExtractContext>(m);
            return op.Extract(data, count, ctx) && ctx->SetOffset(Point(1, 1, 1));
        });
        run("Patch deletion", simple[0], faces - count, [&](auto&, auto& op) {
            return op.Delete(data, count);
        });

        auto merged = input->MakeSnapshot();
        if (FaceOps::OP(merged).Merge(data, count, nullptr)) {
            const auto interior = (4 * count - walls) / 2;
            RequireSurface(
                interior && merged->FacesCount() + interior == faces &&
                    merged->IsManifoldTopology(),
                "Patch merge");
        } else {
            RequireSurface(merged->SharesStateWith(*input), "Rejected merge changed its source");
        }
        RequireSurface(SurfaceState(*input) == original, "Merge changed its parent");
    }
}

/**
 * @brief Times first application on independent COW branches and checks retained versions.
 * @param boxes Number of closed components, including the active one.
 * @param passes Timed trials following one unreported warmup.
 */
void Measure(size_t boxes, size_t passes) {
    auto source = std::make_shared<Mesh>();
    for (size_t i = 0; i < boxes; ++i) {
        const float x = static_cast<float>(i * 2);
        Solids::Box(*source, {x, 0, 0}, {x + 1, 1, 1});
    }
    LabelSurface(*source, 19);
    const auto original = SurfaceState(*source);
    const Face face(0);
    const auto edge = source->GetEdge(source->GetHalfedge(face));
    const auto run  = [&](const char* name, int delta, const auto& edit) {
        for (size_t pass = 0; pass <= passes; ++pass) {
            auto       mesh     = source->MakeSnapshot();
            const auto begin    = std::chrono::steady_clock::now();
            const bool accepted = edit(mesh);
            const auto elapsed  = std::chrono::steady_clock::now() - begin;
            RequireSurface(
                accepted && static_cast<int64_t>(mesh->FacesCount()) ==
                                static_cast<int64_t>(boxes * 6) + delta,
                name);
            if (pass) {
                const auto ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
                std::printf("%zu,%s,%zu,%lld\n", boxes * 6, name, pass, static_cast<long long>(ns));
            }
            if (pass == 0 || pass == passes) {
                CheckRemote(*source, *mesh);
                CheckTopology(*mesh, 0, static_cast<int>(boxes * 2));
                const auto result = SurfaceState(*mesh);
                const auto redo   = mesh->MakeSnapshot();
                *mesh             = *source;
                RequireSurface(SurfaceState(*mesh) == original, "Changed parent or undo state");
                *mesh = *redo;
                RequireSurface(SurfaceState(*mesh) == result, "Changed redo state");
            }
        }
    };
    run("VertexOps.Connect", 1, [](auto& mesh) {
        return VertexOps::OP(mesh).Connect(Vertex(0), Vertex(2)).IsValid();
    });
    run("VertexOps.Chamfer.2", 1, [](auto& mesh) {
        return VertexOps::OP(mesh).Chamfer(Vertex(0), nullptr, .125f);
    });
    run("VertexOps.Merge", 0, [](auto& mesh) {
        const std::array selected{Vertex(0), Vertex(1)};
        return VertexOps::OP(mesh).Merge(selected) == mesh;
    });
    run("EdgeOps.RingCut", 4, [&](auto& mesh) {
        return EdgeOps::OP(mesh).RingCut(edge, nullptr).IsValid();
    });
    run("FaceOps.Merge", -1, [](auto& mesh) {
        const Face selected[] = {Face(0), Face(1)};
        return FaceOps::OP(mesh).Merge(selected, 2, nullptr);
    });
    run("FaceOps.Extrude.1", 4, [&](auto& mesh) {
        auto tool = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        return FaceOps::OP(mesh).Extrude(&face, 1, tool) && tool->SetOffset(.125f);
    });
    run("FaceOps.Inset", 4, [&](auto& mesh) {
        auto tool = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        return FaceOps::OP(mesh).Inset(&face, 1, false, tool) && tool->SetOffset(.125f);
    });
}

}

/**
 * @brief Runs a small locality regression or the full three-size performance sweep.
 * @param argc Optional --measure argument.
 * @param argv Command line arguments.
 * @return Zero when every branch has valid local and remote connectivity.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 2 || (argc == 2 && std::string(argv[1]) != "--measure")) {
            return 2;
        }
        std::puts("faces,entry,sample,ns");
        if (argc == 1) {
            Measure(17, 2);
            auto box = std::make_shared<Mesh>();
            Solids::Box(*box);
            CheckPatches(box);
            for (auto kind : {SampleKind::SHEET, SampleKind::TUBE, SampleKind::TORUS}) {
                CheckPatches(MakeSample(kind, 3, 3, false, static_cast<unsigned>(kind)));
            }
        } else {
            for (size_t n : {1, 171, 17067}) {
                Measure(n, 71);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
