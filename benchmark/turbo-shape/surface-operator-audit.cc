/**
 * @file surface-operator-audit.cc
 * @brief Times individual Surface calls and checks their observable effects outside the clock.
 */

#include "doctor-fixtures.h"
#include "surface-operator-evidence.h"
#include "surface-state.h"
#include "surface-topology.h"

#if !defined(TS_BENCH_LEGACY)
#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/chamfer/e/bevel-session.h>
#include <surface/operator/chamfer/v/non-manifold.h>
#include <surface/operator/chamfer/v/op-bevel-context.h>
#include <surface/operator/deformation/planar-shell.h>
#include <surface/operator/deformation/shell-validation.h>
#include <surface/operator/deformation/solidify.h>
#include <surface/operator/edge/op-cut-performer.h>
#include <surface/operator/edge/op-pullout-context.h>
#include <surface/operator/face/face-edgenet.h>
#include <surface/operator/face/grid-fill.h>
#include <surface/operator/face/knife-preview.h>
#include <surface/operator/face/op-center-split-context.h>
#include <surface/operator/face/weighted-subdivision.h>
#include <surface/operator/operator.h>
#include <surface/operator/parameterization/op.h>
#else
#include <surface/embedded/shapes.h>
#include <surface/operator/chamfer/e/bevel-session.h>
#include <surface/operator/chamfer/v/non_manifold.h>
#include <surface/operator/chamfer/v/op_bevel_context.h>
#include <surface/operator/edge/op_cut_performer.h>
#include <surface/operator/edge/op_pullout_context.h>
#include <surface/operator/face/face-edgenet.h>
#include <surface/operator/face/grid-fill.h>
#include <surface/operator/face/op_center_split_context.h>
#include <surface/operator/operator.h>
#include <surface/operator/parameterization/op.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <exception>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;
using Model = std::shared_ptr<Mesh>;

/**
 * @brief Requests the additional geometry check outside the timed region.
 * @param mesh Candidate whose topology is also checked by the shared fixture.
 * @param closed Whether a closed solid is required.
 * @return True if the result passes the applicable independent checks.
 */
bool AuditGeometry(const Mesh& mesh, bool closed = true) {
#if defined(TS_BENCH_PAIR)
    CheckTopology(mesh, closed ? 0 : 2, 2);
    return true;
#else
    const auto report = Doctor::Inspect(mesh);
    return closed ? report.IsClean() : report.IsCleanSurface();
#endif
}

/**
 * @brief Collects raw clock ticks for one pass through the independent fixtures.
 */
class Audit {
public:

    /**
     * @brief Measures a single mutating call or a batch of read-only queries.
     * @param name Stable group and method, followed by the overload in header order.
     * @param call Operation on the prepared fixture. Its return value is checked by the caller.
     * @return The last call's result, or nothing for a void operation.
     */
    template <int Batch = 1, class Call>
    auto Time(std::string_view name, const Call& call) {
        current_         = name;
        auto [it, fresh] = samples_.try_emplace(name);
        RequireSurface(fresh, "Duplicate audit entry");
#if defined(TS_BENCH_PAIR)
        order_.push_back(name);
#endif
        auto& sample     = it->second;
        sample.first     = Batch;
        const auto start = Clock::now();
        if constexpr (std::is_void_v<decltype(call())>) {
            static_assert(Batch == 1);
            call();
            sample.second = Clock::now() - start;
        } else {
            auto result = call();
            for (int i = 1; i < Batch; ++i) {
                std::atomic_signal_fence(std::memory_order_seq_cst);
                result = call();
            }
            sample.second = Clock::now() - start;
            return result;
        }
    }

    /**
     * @brief Writes elapsed nanoseconds and any failed reference checks for the completed pass.
     * @param stream Destination for one row per entry.
     * @param pass Measured iteration within this process.
     */
    void Write(std::ostream& stream, int pass) const {
        for (const auto& [key, sample] : samples_) {
            stream << pass << ',' << key << ',' << sample.first << ','
                   << std::chrono::duration_cast<std::chrono::nanoseconds>(sample.second).count();
#if defined(TS_BENCH_PAIR)
            const auto found = evidence_.find(key);
            if (found == evidence_.end()) {
                stream << ",checked,,";
            } else {
                stream << ',' << found->second;
            }
#endif
            stream << '\n';
        }
    }

    /**
     * @brief Identifies the most recent operation in a failure report.
     * @return Stable name of the last measured method.
     */
    std::string_view Current() const noexcept {
        return current_;
    }

    /**
     * @brief Associates a verified output with a timed operation outside its clock interval.
     * @param name Entry key of a completed call.
     * @param source Input to the edit.
     * @param result Validated output.
     * @param problem Optional failed reference assertion. Current results must always pass.
     */
    void Observe(
        std::string_view name,
        const Mesh&      source,
        const Mesh&      result,
        const char*      problem = nullptr) {
#if !defined(TS_BENCH_LEGACY)
        if (problem) {
            throw std::runtime_error(problem);
        }
#endif
#if defined(TS_BENCH_PAIR)
        evidence_[name] = std::string(problem ? problem : "checked") + "," +
                          OperatorGeometry(source) + "," + OperatorGeometry(result);
#else
        (void)name;
        (void)source;
        (void)result;
#endif
    }

    /**
     * @brief Checks an edit on an independent branch and records all calls in that fixture.
     * @param source Fresh input, also retained as an independent undo state.
     * @param edit Performs the timed call and checks its effect.
     * @param rims Expected number of boundary cycles.
     * @param euler Expected Euler characteristic.
     */
    void Edit(Model source, const auto& edit, int rims = 0, int euler = 2);

private:

#if defined(TS_BENCH_PAIR)
    /** @brief Ordered calls used to group setup and drag operations on one branch. */
    std::vector<std::string_view> order_;

    /** @brief Outcome and mesh records, captured after the timer stops. */
    std::map<std::string_view, std::string> evidence_;
#endif

    /**
     * @brief Name used for diagnostics if a test throws.
     */
    std::string_view current_ = "fixture";

    /**
     * @brief Calls and elapsed ticks, keyed by method and overload.
     */
    std::map<std::string_view, std::pair<int, Clock::duration>> samples_;
};

/** @brief Number of independently prepared states for mutations near the clock resolution. */
#if defined(TS_BENCH_PAIR)
constexpr size_t kActionBatch = 32;
#else
constexpr size_t kActionBatch = 1;
#endif

/**
 * @brief Times tiny mutations on independent tools, never repeating an already applied change.
 * @tparam Tool Operator, chart or preview under test.
 * @param run Timer that owns the measurement.
 * @param name Entry in the overload inventory.
 * @param first Original tool, also used by the rest of the fixture.
 * @param prepare Constructs an equivalent tool in a fresh optional slot.
 * @param action Applies one change. A false result fails the entire batch.
 * @param verify Checks each tool after timing has stopped.
 */
template <class Tool>
void TimeActions(
    Audit&           run,
    std::string_view name,
    Tool&            first,
    const auto&      prepare,
    const auto&      action,
    const auto&      verify) {
    std::array<std::optional<Tool>, kActionBatch - 1> additional;
    std::array<Tool*, kActionBatch>                   tools{&first};
    for (size_t i = 1; i < kActionBatch; ++i) {
        prepare(additional[i - 1]);
        tools[i] = &additional[i - 1].value();
    }
    size_t index   = 0;
    bool   success = true;
    run.Time<kActionBatch>(name, [&] {
        success &= action(*tools[index++]);
        return success;
    });
    RequireSurface(success && index == kActionBatch, "Incomplete action batch");
    for (auto* tool : tools) {
        RequireSurface(verify(*tool), "Incorrect action state");
    }
}

/**
 * @brief Measures a drag once per prepared branch, including its first write.
 * @tparam Context Interactive tool bound to one independent mesh.
 */
template <class Context>
class PreparedDrags {
public:

    /**
     * @brief Repeats setup outside the timer and retains the first branch for the fixture.
     * @param source Labeled mesh before tool setup.
     * @param first Active branch already prepared by the caller.
     * @param context Tool for the active branch.
     * @param prepare Runs the same initialization on each additional branch.
     */
    PreparedDrags(
        const Model&                    source,
        const Model&                    first,
        const std::shared_ptr<Context>& context,
        const auto&                     prepare) {
        branches_[0] = first;
        contexts_[0] = context;
        for (size_t i = 1; i < kActionBatch; ++i) {
            branches_[i] = source->MakeSnapshot();
            contexts_[i] = std::make_shared<Context>(branches_[i]);
            RequireSurface(prepare(branches_[i], contexts_[i]), "Drag preparation failed");
        }
        CheckBranches();
    }

    /**
     * @brief Times one update per context and checks all resulting states after the clock stops.
     * @param run Owner of the timing record.
     * @param name Entry in the comparison table.
     * @param update Applies a single parameter change.
     * @return True if every tool accepted the change.
     */
    bool Time(Audit& run, std::string_view name, const auto& update) {
        size_t index = 0;
        bool   ok    = true;
        run.Time<kActionBatch>(name, [&] {
            ok &= update(*contexts_[index++]);
            return ok;
        });
        RequireSurface(index == kActionBatch, "Incomplete drag batch");
        CheckBranches();
        return ok;
    }

private:

    /** @brief Compares coordinates, connectivity, deletion flags and all test labels. */
    void CheckBranches() const {
        if constexpr (kActionBatch > 1) {
            const auto expected = SurfaceState(*branches_[0]);
            for (size_t i = 1; i < kActionBatch; ++i) {
                RequireSurface(SurfaceState(*branches_[i]) == expected, "Drag branches differ");
            }
        }
    }

    /** @brief Mesh branches retained across consecutive updates. */
    std::array<Model, kActionBatch> branches_;

    /** @brief Each context refers to the mesh at the same index. */
    std::array<std::shared_ptr<Context>, kActionBatch> contexts_;
};

/**
 * @brief Builds a unit cube with known axis-aligned extents.
 * @return Independent model for measurements and topology changes.
 */
Model Cube() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    return mesh;
}

/**
 * @brief Checks an editable branch against its parent, including point bits and all label columns.
 * @param source Fresh input, also retained as an independent undo state.
 * @param edit Performs the timed call and verifies the operation-specific contract.
 * @param rims Number of permitted simple boundary loops.
 * @param euler Expected Euler characteristic of the resulting complex.
 */
void Audit::Edit(Model source, const auto& edit, int rims, int euler) {
    LabelSurface(*source, 37);
    const auto before = SurfaceState(*source);
    auto       mesh   = source->MakeSnapshot();
#if defined(TS_BENCH_PAIR)
    const auto first = order_.size();
#endif
    const bool changed = edit(mesh);
    const auto verify  = [&] {
        CheckTopology(*mesh, rims, euler);
        if (!rims) {
            RequireSurface(Solids::Volume(*mesh) > 0, "Closed shell inverted");
        }
        RequireSurface(changed, "Operation failed its effect check");
        const auto after = SurfaceState(*mesh);
        RequireSurface(
            after != before && SurfaceState(*source) == before, "No edit or parent write");
        auto redo = mesh->MakeSnapshot();
        *mesh     = *source;
        RequireSurface(SurfaceState(*mesh) == before, "Undo changed the parent state");
        *mesh = *redo;
        RequireSurface(SurfaceState(*mesh) == after, "Redo changed the edited state");
    };
#if defined(TS_BENCH_LEGACY)
    try {
        verify();
    } catch (const std::runtime_error& error) {
        /*
         * A legacy result failing the same assertions is evidence, not a speedup.
         * Retain the diagnosis and discard the private branch.
         */
        RequireSurface(first < order_.size(), "Legacy fixture failed before timing");
        for (auto i = first; i < order_.size(); ++i) {
            evidence_[order_[i]] =
                std::string(error.what()) + "," + OperatorGeometry(*source) + ",";
        }
        return;
    }
#else
    verify();
#endif
#if defined(TS_BENCH_PAIR)
    for (auto i = first; i < order_.size(); ++i) {
        Observe(order_[i], *source, *mesh);
    }
#endif
}

/**
 * @brief Checks all vertex, edge, face and mesh measurements against a unit cube.
 * @param run Receives elapsed times for each public overload.
 */
void Measurements(Audit& run) {
    auto mesh = Cube();
    LabelSurface(*mesh, 17);
    const auto        before = SurfaceState(*mesh);
    StatisticsOps::OP stats(mesh);
    VertexOps::OP     vertices(mesh);
    EdgeOps::OP       edges(mesh);
    FaceOps::OP       faces(mesh);
    const Face        face(0);
    const Edge        edge(0);
    const Vertex      v(0);
    const Vertex      diagonal[] = {v, Vertex(6)};
    const glm::vec3   center(.5f);
    const auto        near = [](glm::vec3 a, glm::vec3 b) { return glm::distance(a, b) < 1e-5f; };
    float             distance = 0;
    RequireSurface(
        run.Time<256>("StatisticsOps.CountOfVertices", [&] { return stats.CountOfVertices(); }) ==
                8 &&
            run.Time<256>("StatisticsOps.CountOfEdges", [&] { return stats.CountOfEdges(); }) ==
                12 &&
            run.Time<256>("StatisticsOps.CountOfFaces", [&] { return stats.CountOfFaces(); }) ==
                6 &&
            run.Time<32>("StatisticsOps.Holes", [&] { return stats.Holes(); }).empty() &&
            near(
                run.Time<64>("StatisticsOps.VertexCenter.1", [&] { return stats.VertexCenter(); }),
                center) &&
            near(
                run.Time<64>(
                    "StatisticsOps.VertexCenter.2",
                    [&] { return stats.VertexCenter(diagonal, 2); }),
                center) &&
            run.Time<64>(
                "StatisticsOps.VertexMaxDistance",
                [&] { return stats.VertexMaxDistance({}, &distance); }) == Vertex(6) &&
            std::abs(distance - std::sqrt(3.f)) < 1e-6f,
        "Incorrect cube statistics");
    const auto vn = glm::normalize(ToGLM(mesh->GetPosition(v)) - center);
    const auto ec = (ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 0))) +
                     ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 1)))) *
                    .5f;
    const auto en = glm::normalize(ec - center);
    const auto fc = glm::vec3(.5, .5, 0);
    const auto fn = glm::vec3(0, 0, -1);
    RequireSurface(
        near(
            run.Time<64>("VertexOps.CalcCenter.1", [&] { return vertices.CalcCenter(diagonal); }),
            center) &&
            near(
                run.Time<64>(
                    "VertexOps.CalcCenter.2", [&] { return vertices.CalcCenter(diagonal, 2); }),
                center) &&
            near(
                run.Time<32>("VertexOps.CalcNormal.2", [&] { return vertices.CalcNormal(v); }),
                vn) &&
            near(
                run.Time<32>("VertexOps.CalcNormal.3", [&] { return vertices.CalcNormal(&v, 1); }),
                vn),
        "Incorrect vertex measurement");
    RequireSurface(
        near(run.Time<64>("EdgeOps.CalcCenter.1", [&] { return edges.CalcCenter(edge); }), ec) &&
            near(
                run.Time<64>("EdgeOps.CalcCenter.2", [&] { return edges.CalcCenter(&edge, 1); }),
                ec) &&
            near(
                run.Time<32>("EdgeOps.CalcNormal.1", [&] { return edges.CalcNormal(edge); }), en) &&
            near(
                run.Time<32>("EdgeOps.CalcNormal.2", [&] { return edges.CalcNormal(&edge, 1); }),
                en),
        "Incorrect edge measurement");
    RequireSurface(
        near(run.Time<64>("FaceOps.CalcCenter.1", [&] { return faces.CalcCenter(face); }), fc) &&
            near(
                run.Time<64>("FaceOps.CalcCenter.2", [&] { return faces.CalcCenter(&face, 1); }),
                fc) &&
            near(
                run.Time<32>("FaceOps.CalcNormal.2", [&] { return faces.CalcNormal(face); }), fn) &&
            near(
                run.Time<32>("FaceOps.CalcNormal.3", [&] { return faces.CalcNormal(&face, 1); }),
                fn) &&
            near(
                run.Time<64>("FaceOps.CorrectNormal", [&] { return faces.CorrectNormal(fn); }), fn),
        "Incorrect face measurement");
    std::vector<Vertex> points;
    std::vector<Edge>   sides;
    RequireSurface(
        run.Time(
            "EdgeOps.StatisticsAllVertices",
            [&] { return edges.StatisticsAllVertices(&edge, 1, points); }) &&
            points.size() == 2 && points[0] != points[1] &&
            mesh->FindHalfedge(points[0], points[1]).IsValid(),
        "Wrong edge endpoints");
    points.clear();
    RequireSurface(
        run.Time(
            "FaceOps.StatisticsAllVertices",
            [&] { return faces.StatisticsAllVertices(&face, 1, points); }) &&
            run.Time(
                "FaceOps.StatisticsAllEdges",
                [&] { return faces.StatisticsAllEdges(&face, 1, sides); }) &&
            points.size() == 4 && sides.size() == 4 && SurfaceState(*mesh) == before,
        "Incorrect face incidence");
    for (auto h : mesh->Halfedges(face)) {
        RequireSurface(
            std::count(points.begin(), points.end(), mesh->ToVertex(h)) == 1 &&
                std::count(sides.begin(), sides.end(), mesh->GetEdge(h)) == 1,
            "Lost or duplicated incidence");
    }
    RequireSurface(
        run.Time("FaceOps.CalcNormal.1", [&] { return faces.CalcNormal(); }) &&
            run.Time("VertexOps.CalcNormal.1", [&] { return vertices.CalcNormal(); }),
        "Missing normals");
    const auto vf = mesh->GetVertexProperty<Normal>("v:normal");
    const auto ff = mesh->GetFaceProperty<Normal>("f:normal");
    RequireSurface(
        vf && ff && near(ToGLM(vf[v]), vn) && near(ToGLM(ff[face]), fn), "Wrong stored normals");
    auto pair = Cube();
    Solids::Box(*pair, {2, 0, 0}, {3, 1, 1});
    StatisticsOps::OP split(pair);
#if defined(TS_BENCH_PAIR)
    /*
     * Use the count-only API on both kernels. The original export path indexes
     * its zero-based parts array with one-based component identifiers.
     */
    RequireSurface(
        run.Time(
            "StatisticsOps.PropagateConnected",
            [&] { return split.PropagateConnected(nullptr); }) == 2,
        "Wrong component count");
#else
    std::vector<Model> parts;
    RequireSurface(
        run.Time(
            "StatisticsOps.PropagateConnected", [&] { return split.PropagateConnected(&parts); }) ==
                2 &&
            parts.size() == 2,
        "Wrong component count");
    for (const auto& part : parts) {
        CheckTopology(*part, 0, 2);
        RequireSurface(Solids::Volume(*part) == 1, "Component volume drift");
    }
#endif
}

/**
 * @brief Builds two triangles that share only one vertex and have disjoint interiors.
 * @return A pinched boundary requiring two independent fan representatives.
 */
Model Pinch() {
    auto       mesh = std::make_shared<Mesh>();
    const auto v    = mesh->AddVertex(0, 0, 0);
    const auto a    = mesh->AddVertex(1, 0, 0);
    const auto b    = mesh->AddVertex(0, 1, 0);
    const auto c    = mesh->AddVertex(-1, 0, 0);
    const auto d    = mesh->AddVertex(0, -1, 0);
    RequireSurface(
        mesh->AddTriangle(v, a, b).IsValid() && mesh->AddTriangle(v, c, d).IsValid() &&
            !mesh->IsManifold(v),
        "Missing test pinch");
    return mesh;
}

/**
 * @brief Exercises single, selection and full-mesh vertex edits.
 * @param run Per-overload timer. Each edit starts on a new branch.
 */
void Vertices(Audit& run) {
    const Vertex v(0);
    glm::mat4    shift(1);
    shift[3].x = .125f;
    for (bool all : {false, true}) {
        run.Edit(Cube(), [&](Model& mesh) {
            VertexOps::OP op(mesh);
            const auto    ok =
                all ? run.Time("VertexOps.Transform.1", [&] { return op.Transform(shift); })
                       : run.Time("VertexOps.Transform.2", [&] { return op.Transform(&v, 1, shift); });
            return ok && mesh->GetPosition(v)[0] == .125f &&
                   mesh->GetPosition(Vertex(1))[0] == (all ? 1.125f : 1.f);
        });
        run.Edit(
            Cube(),
            [&](Model& mesh) {
                VertexOps::OP op(mesh);
                const auto    ok =
                    all ? run.Time("VertexOps.Delete.2", [&] { return op.Delete(&v, 1); })
                           : run.Time("VertexOps.Delete.1", [&] { return op.Delete(v); });
                return ok && !mesh->Available(v) && mesh->FacesCount() == 3;
            },
            1,
            1);
        run.Edit(Cube(), [&](Model& mesh) {
            VertexOps::OP op(mesh);
            const auto    ok = all ? run.Time(
                                      "VertexOps.ExtrusionFace.1",
                                      [&] { return op.ExtrusionFace(nullptr, .1f); })
                                   : run.Time("VertexOps.ExtrusionFace.2", [&] {
                                      return op.ExtrusionFace(v, nullptr, .1f);
                                  });
            return ok && mesh->FacesCount() == (all ? 30 : 9) &&
                   mesh->VerticesCount() == (all ? 32 : 11);
        });
        run.Edit(Cube(), [&](Model& mesh) {
            VertexOps::OP op(mesh);
            const auto    ok =
                all ? run.Time("VertexOps.Chamfer.1", [&] { return op.Chamfer(nullptr, .1f); })
                       : run.Time("VertexOps.Chamfer.2", [&] { return op.Chamfer(v, nullptr, .1f); });
            return ok && mesh->FacesCount() == (all ? 14 : 7);
        });
        run.Edit(Cube(), [&](Model& mesh) {
            VertexOps::OP op(mesh);
            const auto    fixed = mesh->GetPosition(Vertex(1));
            const auto    ok    = all ? run.Time(
                                      "VertexOps.NoiseGaussian.1",
                                      [&] { return op.NoiseGaussian(.01f, .001f); })
                                      : run.Time("VertexOps.NoiseGaussian.2", [&] {
                                      return op.NoiseGaussian(&v, 1, .01f, .001f);
                                  });
            return ok && (all || mesh->GetPosition(Vertex(1)) == fixed) && mesh->FacesCount() == 6;
        });
        run.Edit(
            Pinch(),
            [&](Model& mesh) {
                VertexOps::OP op(mesh);
                const auto    ok = all ? run.Time(
                                          "VertexOps.ExplodeIfNonManifold.1",
                                          [&] { return op.ExplodeIfNonManifold(); })
                                       : run.Time("VertexOps.ExplodeIfNonManifold.2", [&] {
                                          return op.ExplodeIfNonManifold(v);
                                      });
                return ok && mesh->VerticesCount() == 6 && mesh->FacesCount() == 2 &&
                       mesh->GetPosition(Vertex(5)) == mesh->GetPosition(v);
            },
            2,
            2);
    }
    for (int mode = 0; mode < 3; ++mode) {
        run.Edit(Shapes::Hexahedron(), [&](Model& mesh) {
            /*
             * Use a separate operator and drag session per branch. Binding all
             * sessions to one mesh would measure cumulative motion after the first.
             */
            constexpr std::array names = {
                "VertexOps.ExpandAndShrink.1",
                "VertexOps.ExpandAndShrink.2",
                "VertexOps.ExpandAndShrink.3"};
            constexpr std::array updates = {
                "ExpandAndShrinkContext.All",
                "ExpandAndShrinkContext.Single",
                "ExpandAndShrinkContext.Selection"};
            std::array<Model, kActionBatch>                        branches;
            std::array<std::optional<VertexOps::OP>, kActionBatch> operators;
            std::array<std::shared_ptr<VertexOps::OPExpandAndShrinkContext>, kActionBatch> contexts;
            for (size_t i = 0; i < kActionBatch; ++i) {
                branches[i] = i ? mesh->MakeSnapshot() : mesh;
                operators[i].emplace(branches[i]);
                contexts[i] = std::make_shared<VertexOps::OPExpandAndShrinkContext>(branches[i]);
            }

            const auto   fixed    = mesh->GetPosition(Vertex(3));
            const auto   original = mesh->GetPosition(v);
            const Vertex selection[]{v, Vertex(1)};
            size_t       index = 0;
            bool         ok    = true;
            run.Time<kActionBatch>(names[mode], [&] {
                const auto  i       = index++;
                auto&       op      = *operators[i];
                const auto& context = contexts[i];
                if (mode == 0) {
                    ok &= op.ExpandAndShrink(glm::vec3(0), context, true);
                } else if (mode == 1) {
                    ok &= op.ExpandAndShrink(v, glm::vec3(0), context, true);
                } else {
                    ok &= op.ExpandAndShrink(selection, 2, context);
                }
                return ok;
            });
            index = 0;
            run.Time<kActionBatch>(updates[mode], [&] {
                contexts[index++]->SetOffset(.025f);
                return index;
            });
            if constexpr (kActionBatch > 1) {
                const auto expected = SurfaceState(*mesh);
                for (size_t i = 1; i < kActionBatch; ++i) {
                    RequireSurface(
                        SurfaceState(*branches[i]) == expected, "Inconsistent drag batch");
                }
            }
            return ok && mesh->GetPosition(v) != original &&
                   (!mode || mesh->GetPosition(Vertex(3)) == fixed);
        });
    }
    run.Edit(Cube(), [&](Model& mesh) {
        VertexOps::OP op(mesh);
        const auto side = run.Time("VertexOps.Connect", [&] { return op.Connect(v, Vertex(2)); });
        return side.IsValid() && mesh->FacesCount() == 7 && mesh->EdgesCount() == 13 &&
               mesh->FindHalfedge(v, Vertex(2)).IsValid();
    });
    run.Edit(Cube(), [&](Model& mesh) {
        VertexOps::OP op(mesh);
        const Vertex  selection[] = {v, Vertex(1)};
        const auto    result = run.Time("VertexOps.Merge", [&] { return op.Merge(selection); });
        if (result != mesh || mesh->VerticesCount() != 7) {
            return false;
        }
        for (auto p : mesh->Vertices()) {
            if (mesh->GetPosition(p) == Point(.5, 0, 0)) {
                return true;
            }
        }
        return false;
    });
    auto                cube  = Cube();
    const auto          saved = cube->MakeSnapshot();
    VertexOps::OP       op(cube);
    std::vector<Vertex> targets, mapped;
    for (auto point : cube->Vertices()) {
        targets.push_back(point);
    }
    targets[0]        = Vertex(1);
    const auto welded = run.Time("VertexOps.Weld", [&] { return op.Weld(targets, &mapped); });
    RequireSurface(
        welded && mapped.size() == 8 && mapped[0] == mapped[1] && welded->VerticesCount() == 7 &&
            welded->GetPosition(mapped[0]) == Point(1, 0, 0) && saved->VerticesCount() == 8 &&
            welded == cube,
        "Weld endpoint changed");
    CheckTopology(*welded, 0, 2);
    run.Observe("VertexOps.Weld", *saved, *welded);
}

/**
 * @brief Makes a unit square with an internal diagonal or two parallel end caps.
 * @param caps True for outward-facing caps one unit apart.
 * @return A disk or a pair of disks with no coincident faces.
 */
Model Disks(bool caps) {
    auto mesh = std::make_shared<Mesh>();
    for (int z = 0; z <= (caps ? 1 : 0); ++z) {
        const auto a = mesh->AddVertex(0, 0, z);
        const auto b = mesh->AddVertex(1, 0, z);
        const auto c = mesh->AddVertex(1, 1, z);
        const auto d = mesh->AddVertex(0, 1, z);
        if (caps) {
            RequireSurface(
                (z ? mesh->AddQuad(a, b, c, d) : mesh->AddQuad(d, c, b, a)).IsValid(), "Cap input");
        } else {
            RequireSurface(
                mesh->AddTriangle(a, b, c).IsValid() && mesh->AddTriangle(a, c, d).IsValid(),
                "Disk input");
        }
    }
    return mesh;
}

/**
 * @brief Checks ring traversal, subdivision, fan edits, collapse and dissolves.
 * @param run Per-overload timer.
 */
void Edges(Audit& run) {
    const Edge              e(0);
    const Halfedge          h(0);
    auto                    root = Cube();
    Math3D::LineSegmentPath path;
    bool                    closed = false;
    EdgeOps::OP             query(root);
    RequireSurface(
        run.Time(
            "EdgeOps.CalcRingCutLineSegmentSequence.1",
            [&] { return query.CalcRingCutLineSegmentSequence(h, &path, &closed); }) &&
            closed && path.Count() == 4,
        "Open quad strip");
    Math3D::LineSegmentPath edgePath;
    closed = false;
    RequireSurface(
        run.Time(
            "EdgeOps.CalcRingCutLineSegmentSequence.2",
            [&] { return query.CalcRingCutLineSegmentSequence(e, &edgePath, &closed); }) &&
            closed && edgePath.Count() == 4,
        "Ring lost closure");
    for (bool byEdge : {false, true}) {
        run.Edit(
            Cube(),
            [&](Model& mesh) {
                EdgeOps::OP op(mesh);
                const bool  ok =
                    byEdge ? run.Time("EdgeOps.Delete.1", [&] { return op.Delete(e); })
                            : run.Time("EdgeOps.Delete.2", [&] { return op.Delete(&e, 1); });
                return ok && !mesh->Available(e) && mesh->FacesCount() == 4;
            },
            1,
            1);
        run.Edit(Cube(), [&](Model& mesh) {
            EdgeOps::OP op(mesh);
            const bool  ok = byEdge ? run.Time("EdgeOps.Dissolve.2", [&] { return op.Dissolve(e); })
                                    : run.Time("EdgeOps.Dissolve.1", [&] { return op.Dissolve(h); });
            return ok && mesh->EdgesCount() == 11 && mesh->FacesCount() == 5;
        });
        run.Edit(
            Disks(false),
            [&](Model& mesh) {
                EdgeOps::OP op(mesh);
                const bool  ok =
                    byEdge ? run.Time(
                                 "EdgeOps.DissolveCoplanar", [&] { return op.DissolveCoplanar(); })
                            : run.Time("EdgeOps.DissolveAllNotBorder", [&] {
                                 return op.DissolveAllNotBorder();
                             });
                return ok && mesh->FacesCount() == 1 && mesh->EdgesCount() == 4 &&
                       mesh->IsQuadMesh();
            },
            1,
            1);
        run.Edit(Shapes::Hexahedron(), [&](Model& mesh) {
            EdgeOps::OP op(mesh);
            const bool  ok =
                byEdge ? run.Time("EdgeOps.Drift.1", [&] { return op.Drift(h, nullptr, .1f); })
                        : run.Time("EdgeOps.Drift.2", [&] { return op.Drift(&h, 1, nullptr, .1f); });
            return ok && mesh->VerticesCount() == 8 && mesh->EdgesCount() == 12;
        });
    }
    run.Edit(Cube(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        return run.Time("EdgeOps.RingCut", [&] { return op.RingCut(e, nullptr); }).IsValid() &&
               mesh->VerticesCount() == 12 && mesh->FacesCount() == 10 && mesh->IsQuadMesh();
    });
    run.Edit(Cube(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        return run.Time("EdgeOps.CenterSplit.1", [&] { return op.CenterSplit(); }) &&
               mesh->VerticesCount() == 20 && mesh->EdgesCount() == 24 && mesh->FacesCount() == 6;
    });
    for (int mode = 0; mode < 3; ++mode) {
        run.Edit(Cube(), [&](Model& mesh) {
            const Point midpoint = (mesh->FromVertexPosition(h) + mesh->ToVertexPosition(h)) * .5f;
            EdgeOps::OP op(mesh);
            if (mode == 0) {
                if (!run.Time("EdgeOps.CenterSplit.2", [&] { return op.CenterSplit(h); })
                         .IsValid()) {
                    return false;
                }
            } else if (mode == 1) {
                if (!run.Time("EdgeOps.CenterSplit.3", [&] { return op.CenterSplit(e); })
                         .IsValid()) {
                    return false;
                }
            } else if (!run.Time("EdgeOps.CenterSplitSlant", [&] { return op.CenterSplitSlant(h); })
                            .IsValid()) {
                return false;
            }
            return mesh->VerticesCount() == 9 && mesh->GetPosition(Vertex(8)) == midpoint;
        });
    }
    run.Edit(Shapes::Icosahedron(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        return run.Time("EdgeOps.Duplicate", [&] { return op.Duplicate(h); }) &&
               mesh->VerticesCount() == 14 && mesh->FacesCount() == 21;
    });
    run.Edit(Shapes::Icosahedron(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        const auto  rotate = [&](Halfedge side) {
            return mesh->OppositeHalfedge(mesh->NextHalfedge(side));
        };
        const auto end = rotate(rotate(h));
        return run.Time("EdgeOps.Exhaustion", [&] { return op.Exhaustion(h, end); }) &&
               mesh->VerticesCount() == 13 && mesh->EdgesCount() == 31;
    });
    run.Edit(Cube(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        Vertex      result;
        return run.Time("EdgeOps.Collapse", [&] { return op.Collapse(h, &result); }) &&
               mesh->Available(result) && mesh->VerticesCount() == 7;
    });
    run.Edit(Cube(), [&](Model& mesh) {
        EdgeOps::OP op(mesh);
        glm::mat4   shift(1);
        shift[3].z   = .1f;
        const auto a = mesh->FromVertexPosition(h), b = mesh->ToVertexPosition(h);
        return run.Time("EdgeOps.Transform", [&] { return op.Transform(&e, 1, shift); }) &&
               mesh->FromVertexPosition(h) == a + Point(0, 0, .1f) &&
               mesh->ToVertexPosition(h) == b + Point(0, 0, .1f);
    });
#if !defined(TS_BENCH_LEGACY)
    run.Edit(Shapes::Hexahedron(), [&](Model& mesh) {
        EdgeOps::OP         op(mesh);
        const Math3D::Plane plane(glm::vec3(1, 0, 0), 0.f);
        const auto          volume = Solids::Volume(*mesh);
        return run.Time("EdgeOps.Cut", [&] { return op.Cut(plane); }) &&
               mesh->VerticesCount() == 12 && mesh->FacesCount() == 10 &&
               std::abs(Solids::Volume(*mesh) - volume) < 1e-5;
    });
    run.Edit(Disks(true), [&](Model& mesh) {
        const std::array holes = {
            mesh->FindHalfedge(Vertex(0), Vertex(1)), mesh->FindHalfedge(Vertex(4), Vertex(7))};
        EdgeOps::OP       op(mesh);
        std::vector<Face> patch;
        return holes.size() == 2 &&
               run.Time(
                   "EdgeOps.BridgeLoops",
                   [&] { return op.BridgeLoops(holes[0], holes[1], {1, 0, true}, &patch); }) &&
               patch.size() == 8 && mesh->FacesCount() == 10 &&
               std::abs(Solids::Volume(*mesh) - 1) < 1e-5;
    });
    constexpr int kFirstMode = 0;
#else
    constexpr int kFirstMode = 2;
#endif
    for (int mode = kFirstMode; mode < 3; ++mode) {
        auto sheet = MakeSample(SampleKind::SHEET, 5, 4, false, 2);
        run.Edit(
            sheet,
            [&](Model& mesh) {
                const auto  side  = StatisticsOps::OP(mesh).Holes().front();
                const Edge  rim[] = {mesh->GetEdge(side), mesh->GetEdge(mesh->NextHalfedge(side))};
                EdgeOps::OP op(mesh);
                const auto  start = mesh->FacesCount();
                if (mode == 2) {
                    auto      context = std::make_shared<EdgeOps::OPPulloutContext>(mesh);
                    glm::mat4 shift(1);
                    shift[3].z = .125f;
                    if (!run.Time("EdgeOps.PullOut", [&] { return op.PullOut(rim, 2, context); })) {
                        return false;
                    }
                    PreparedDrags drags(sheet, mesh, context, [&](Model& branch, auto& tool) {
                        return EdgeOps::OP(branch).PullOut(rim, 2, tool);
                    });
                    return drags.Time(run, "PulloutContext.SetTransform", [&](auto& tool) {
                        return tool.SetTransform(shift);
                    }) && drags.Time(run, "PulloutContext.Transform", [&](auto& tool) {
                        return tool.Transform(shift);
                    }) && mesh->FacesCount() == start + 2;
                }
#if !defined(TS_BENCH_LEGACY)
                auto       context = std::make_shared<EdgeOps::OPExtrusionContext>(mesh);
                const bool ok      = mode == 0 ? run.Time(
                                                "EdgeOps.Extrusion.1",
                                                [&] { return op.Extrusion(rim[0], context, .1f); })
                                               : run.Time("EdgeOps.Extrusion.2", [&] {
                                                return op.Extrusion(rim, 2, context, .1f);
                                            });
                if (ok && mode == 0) {
                    run.Time("ExtrusionContext.SetOffset", [&] { context->SetOffset(.25f); });
                    RequireSurface(context->Offset() == .25f, "Ignored edge offset");
                }
                return ok && mesh->FacesCount() == start + mode + 1 &&
                       context->Faces().size() == size_t(mode + 1);
#else
                return false;
#endif
            },
            1,
            1);
    }
}

/**
 * @brief Checks coplanarity from the scalar triple product of a four-corner face.
 * @param mesh Edited cube with an initially perturbed corner.
 * @return True for a noncollapsed coplanar quad.
 */
bool Flat(const Mesh& mesh) {
    const auto point = [&](int i) { return ToGLM(mesh.GetPosition(Vertex(i))); };
    const auto cross = glm::cross(point(1) - point(0), point(2) - point(0));
    return glm::length(cross) > .5f && std::abs(glm::dot(cross, point(3) - point(0))) < 1e-5f;
}

/**
 * @brief Tests face topology and the shape of each interactive edit after a nonzero offset.
 * @param run Per-overload timer.
 */
void Faces(Audit& run) {
    const Face f(0);
    for (bool batch : {false, true}) {
        run.Edit(
            Cube(),
            [&](Model& mesh) {
                FaceOps::OP op(mesh);
                const bool  ok = batch
                                     ? run.Time("FaceOps.Delete.2", [&] { return op.Delete(&f, 1); })
                                     : run.Time("FaceOps.Delete.1", [&] { return op.Delete(f); });
                return ok && !mesh->Available(f) && mesh->FacesCount() == 5;
            },
            1,
            1);
        run.Edit(Cube(), [&](Model& mesh) {
            FaceOps::OP op(mesh);
            const bool  ok = batch ? run.Time(
                                        "FaceOps.CoplanarSubdivision.2",
                                        [&] { return op.CoplanarSubdivision(2); })
                                   : run.Time("FaceOps.CoplanarSubdivision.1", [&] {
                                        return op.CoplanarSubdivision();
                                    });
            return ok && mesh->FacesCount() == (batch ? 96 : 24) && mesh->IsQuadMesh() &&
                   std::abs(Solids::Volume(*mesh) - 1) < 1e-6;
        });
        run.Edit(Cube(), [&](Model& mesh) {
            FaceOps::OP op(mesh);
            auto        context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
            const bool  ok =
                batch
                     ? run.Time("FaceOps.CenterSplit.1", [&] { return op.CenterSplit(context); })
                     : run.Time("FaceOps.CenterSplit.2", [&] { return op.CenterSplit(f, context); });
            return ok && mesh->FacesCount() == (batch ? 24 : 9) &&
                   mesh->VerticesCount() == (batch ? 14 : 9) &&
                   std::abs(Solids::Volume(*mesh) - 1) < 1e-6;
        });
    }
    run.Edit(Cube(), [&](Model& mesh) {
        FaceOps::OP op(mesh);
        return run.Time("FaceOps.CatmullClark", [&] { return op.CatmullClark(1); }) &&
               mesh->FacesCount() == 24 && mesh->VerticesCount() == 26 && mesh->IsQuadMesh() &&
               Solids::Volume(*mesh) < 1;
    });
    run.Edit(Cube(), [&](Model& mesh) {
        FaceOps::OP op(mesh);
        return run.Time("FaceOps.Triangulate", [&] { return op.Triangulate(); }) &&
               mesh->IsTriangleMesh() && mesh->FacesCount() == 12 &&
               std::abs(Solids::Volume(*mesh) - 1) < 1e-6;
    });
    for (int mode = 0; mode < 3; ++mode) {
        auto cube = Cube();
        cube->SetPosition(Vertex(0), Point(.02, .04, .08));
        RequireSurface(!Flat(*cube), "Input must be nonplanar");
        run.Edit(cube, [&](Model& mesh) {
            FaceOps::OP op(mesh);
            bool        ok;
            if (mode == 0) {
                ok = run.Time("FaceOps.Planarization.1", [&] { return op.Planarization(f); });
            } else if (mode == 1) {
                ok = run.Time("FaceOps.Planarization.2", [&] { return op.Planarization(&f, 1); });
            } else {
                ok = run.Time(
                    "FaceOps.PlanarizationCircular", [&] { return op.PlanarizationCircular(f); });
            }
            return ok && Flat(*mesh) && mesh->FacesCount() == 6;
        });
    }
    run.Edit(Cube(), [&](Model& mesh) {
        FaceOps::OP op(mesh);
        Vertex      point;
        return run.Time("FaceOps.Collapse", [&] { return op.Collapse(f, &point); }) &&
               mesh->Available(point) && mesh->FacesCount() == 5 && mesh->VerticesCount() == 5;
    });
    const Face selected[] = {Face(0), Face(1)};
    run.Edit(
        Shapes::Hexahedron(),
        [&](Model& mesh) {
            FaceOps::OP op(mesh);
            auto        context = std::make_shared<FaceOps::OPExtractContext>(mesh);
            if (!run.Time("FaceOps.Extract", [&] { return op.Extract(selected, 2, context); })) {
                return false;
            }
#if defined(TS_BENCH_LEGACY)
            /*
             * The original publishes a coincident patch immediately. Separate it
             * outside the timer to inspect the result, without timing a synthetic API.
             */
            for (size_t i = 8; i < mesh->VerticesSize(); ++i) {
                const Vertex vertex(i);
                mesh->SetPosition(vertex, mesh->GetPosition(vertex) + Point(4, 0, 0));
            }
#else
            if (!run.Time("ExtractContext.SetOffset", [&] {
                    return context->SetOffset(Point(4, 0, 0));
                })) {
                return false;
            }
#endif
            return mesh->FacesCount() == 8 && context->Faces().size() == 2;
        },
        1,
        3);
    run.Edit(Shapes::Hexahedron(), [&](Model& mesh) {
        FaceOps::OP op(mesh);
        auto        context = std::make_shared<FaceOps::OPMergeContext>(mesh);
        return run.Time("FaceOps.Merge", [&] { return op.Merge(selected, 2, context); }) &&
               context->Faces().size() == 1 && mesh->Valence(context->Faces()[0]) == 6 &&
               mesh->FacesCount() == 5;
    });
    for (int mode = 0; mode < 6; ++mode) {
        auto source = Cube();
        run.Edit(source, [&](Model& mesh) {
            FaceOps::OP op(mesh);
            const auto  clusters = MeshConnectedFacesCluster::Divide(mesh.get(), &f, 1);
            RequireSurface(clusters.size() == 1, "Missing face cluster");
            bool ok = false;
            if (mode < 3) {
                auto context = std::make_shared<FaceOps::OPHauloutContext>(mesh);
                if (mode == 0) {
                    ok = run.Time(
                        "FaceOps.Haulout.1", [&] { return op.Haulout(&f, 1, false, context); });
                } else if (mode == 1) {
                    ok = run.Time(
                        "FaceOps.Haulout.2", [&] { return op.Haulout(clusters.front(), context); });
                } else {
                    ok = run.Time("FaceOps.Inset", [&] { return op.Inset(&f, 1, false, context); });
                }
                if (ok && mode == 0) {
                    PreparedDrags drags(source, mesh, context, [&](Model& branch, auto& tool) {
                        return FaceOps::OP(branch).Haulout(&f, 1, false, tool);
                    });
                    ok = drags.Time(run, "HauloutContext.SetOffset", [](auto& tool) {
                        return tool.SetOffset(.05f);
                    });
                } else if (ok) {
                    ok = context->SetOffset(.05f);
                }
                return ok && mesh->FacesCount() == 10 && std::abs(Solids::Volume(*mesh) - 1) < 1e-5;
            }
            auto context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
            if (mode == 3) {
                ok = run.Time("FaceOps.ExtrudeSeparately", [&] {
                    return op.ExtrudeSeparately(selected, 2, context);
                });
            } else if (mode == 4) {
                ok = run.Time("FaceOps.Extrude.1", [&] { return op.Extrude(&f, 1, context); });
            } else {
                ok = run.Time(
                    "FaceOps.Extrude.2", [&] { return op.Extrude(clusters.front(), context); });
            }
            if (ok && mode == 4) {
                PreparedDrags drags(source, mesh, context, [&](Model& branch, auto& tool) {
                    return FaceOps::OP(branch).Extrude(&f, 1, tool);
                });
                ok = drags.Time(run, "ExtrudeContext.SetOffset", [](auto& tool) {
                    return tool.SetOffset(.05f);
                });
            } else if (ok) {
                ok = context->SetOffset(.05f);
            }
            return ok && mesh->FacesCount() == (mode == 3 ? 14 : 10) &&
                   std::abs(Solids::Volume(*mesh) - (mode == 3 ? 1.1 : 1.05)) < 1e-5;
        });
    }
}

/**
 * @brief Checks affine images, reflection orientation, deformation controls and volume changes.
 * @param run Per-overload timer.
 */
void Deformations(Audit& run) {
    using namespace DeformationOps;
    for (int axis = -1; axis < 3; ++axis) {
        run.Edit(Cube(), [&](Model& mesh) {
            OP        op(mesh);
            glm::mat4 shift(1);
            shift[3].x        = .125f;
            const auto source = mesh->MakeSnapshot();
            bool       ok     = false;
            switch (axis) {
            case -1:
                ok = run.Time("DeformationOps.Transform", [&] { return op.Transform(shift); });
                break;
            case 0: ok = run.Time("DeformationOps.MirrorX", [&] { return op.MirrorX(); }); break;
            case 1: ok = run.Time("DeformationOps.MirrorY", [&] { return op.MirrorY(); }); break;
            case 2: ok = run.Time("DeformationOps.MirrorZ", [&] { return op.MirrorZ(); }); break;
            }
            for (auto v : mesh->Vertices()) {
                auto expected = source->GetPosition(v);
                if (axis < 0) {
                    expected[0] += .125f;
                } else {
                    expected[axis] *= -1;
                }
                if (mesh->GetPosition(v) != expected) {
                    return false;
                }
            }
            return ok && std::abs(Solids::Volume(*mesh) - 1) < 1e-6;
        });
    }
    for (bool detailed : {false, true}) {
        auto open = Cube();
        open->DeleteFace(Face(0));
        run.Edit(open, [&](Model& mesh) {
            OP         op(mesh);
            const auto hole = StatisticsOps::OP(mesh).Holes().front();
            const bool ok =
                detailed ? run.Time(
                               "DeformationOps.FillHoleAdvanced",
                               [&] { return op.FillHoleAdvanced(hole); })
                         : run.Time("DeformationOps.FillHole", [&] { return op.FillHole(hole); });
            return ok && std::abs(Solids::Volume(*mesh) - 1) < 1e-6;
        });
        run.Edit(Shapes::Icosahedron(), [&](Model& mesh) {
            OP         op(mesh);
            const auto before  = Solids::Volume(*mesh);
            auto       context = std::make_shared<OPLaplaceSmoothingContext>(mesh);
            const bool ok =
                detailed
                    ? run.Time(
                          "DeformationOps.LaplaceSmoothing",
                          [&] { return op.LaplaceSmoothing(.1f, context); })
                    : run.Time("DeformationOps.Smoothing", [&] { return op.Smoothing(1, true); });
            return ok && Solids::Volume(*mesh) < before;
        });
        run.Edit(Cube(), [&](Model& mesh) {
            OP         op(mesh);
            auto       context = std::make_shared<OPVertexNormalOffsetContext>(mesh);
            const auto start   = mesh->GetPosition(Vertex(0));
            const bool ok      = detailed ? run.Time(
                                           "DeformationOps.VertexNormalOffset.2",
                                           [&] { return op.VertexNormalOffset(.05f, context); })
                                          : run.Time("DeformationOps.VertexNormalOffset.1", [&] {
                                           return op.VertexNormalOffset(.05f);
                                       });
            return ok && Solids::Volume(*mesh) > 1 &&
                   std::abs(Norm(mesh->GetPosition(Vertex(0)) - start) - .05f) < 1e-6;
        });
        auto ball = Shapes::Icosahedron();
        ball->SetPosition(Vertex(0), ball->GetPosition(Vertex(0)) * .75f);
        run.Edit(ball->MakeSnapshot(), [&](Model& mesh) {
            OP                op(mesh);
            Math3D::AABB::Box box;
            box.Set(glm::vec3(-2), glm::vec3(2));
            const auto before = Solids::Volume(*mesh);
            const bool ok     = detailed ? run.Time(
                                           "DeformationOps.Cubization.2",
                                           [&] { return op.Cubization(.2f, box, nullptr); })
                                         : run.Time("DeformationOps.Cubization.1", [&] {
                                           return op.Cubization(.2f, nullptr);
                                       });
            return ok && Solids::Volume(*mesh) > before;
        });
        run.Edit(ball->MakeSnapshot(), [&](Model& mesh) {
            OP         op(mesh);
            const auto original = Norm(mesh->GetPosition(Vertex(0)));
            const bool ok       = detailed ? run.Time(
                                           "DeformationOps.Sphericize.2",
                                           [&] { return op.Sphericize(.25f, {}, 2.f, nullptr); })
                                           : run.Time("DeformationOps.Sphericize.1", [&] {
                                           return op.Sphericize(.25f, nullptr);
                                       });
            const auto radius   = Norm(mesh->GetPosition(Vertex(0)));
            return ok && (detailed ? std::abs(radius - (.75f * original + .5f)) < 1e-5
                                   : radius > original);
        });
        auto sheet = Disks(false);
        for (auto v : sheet->Vertices()) {
            sheet->SetPosition(v, sheet->GetPosition(v) + Point(0, 0, 1));
        }
        auto target = Disks(false);
#if !defined(TS_BENCH_LEGACY)
        run.Edit(
            sheet,
            [&](Model& mesh) {
                OP op(mesh);
                if (!detailed) {
                    /*
                     * Each deformation operator borrows a reference to the model handle.
                     * Keep those handles at stable addresses through verification.
                     */
                    std::deque<Model> branches;
                    TimeActions(
                        run,
                        "DeformationOps.SetShrinkTarget",
                        op,
                        [&](auto& slot) {
                            slot.emplace(branches.emplace_back(mesh->MakeSnapshot()));
                        },
                        [&](OP& tool) {
                            tool.SetShrinkTarget(target);
                            return true;
                        },
                        [&](OP& tool) { return &tool == &op || tool.ShrinkWrap(); });
                }
                const bool ok =
                    detailed
                        ? run.Time(
                              "DeformationOps.ShrinkWrap.2", [&] { return op.ShrinkWrap(*target); })
                        : run.Time("DeformationOps.ShrinkWrap.1", [&] { return op.ShrinkWrap(); });
                for (auto v : mesh->Vertices()) {
                    if (mesh->GetPosition(v) != target->GetPosition(v)) {
                        return false;
                    }
                }
                return ok;
            },
            1,
            1);
#else
        if (!detailed) {
            OP op(sheet);
            RequireSurface(
                !run.Time("DeformationOps.ShrinkWrap.1", [&] { return op.ShrinkWrap(); }),
                "Unexpected legacy shrink wrap implementation");
        }
#endif
    }
    run.Edit(Shapes::Icosahedron(), [&](Model& mesh) {
        OP   op(mesh);
        auto context = std::make_shared<OPTaperContext>(mesh);
        return run.Time("DeformationOps.Taper", [&] {
            return op.Taper(context, Math3D::CoordinateDir::PZ, .1f);
        }) && mesh->FacesCount() == 20;
    });
    run.Edit(Shapes::Icosahedron(), [&](Model& mesh) {
        OP op(mesh);
        return run.Time("DeformationOps.Contort", [&] {
            return op.Contort(nullptr, Math3D::CoordinateDir::PX, .2f);
        }) && mesh->FacesCount() == 20;
    });
    auto       cube = Cube();
    OP         hull(cube);
    const auto shape = run.Time("DeformationOps.ConvexHull", [&] { return hull.ConvexHull(); });
    RequireSurface(
        shape && shape->VerticesCount() == 8 && std::abs(Solids::Volume(*shape) - 1) < 1e-6,
        "Hull volume drift");
    CheckTopology(*shape, 0, 2);
    run.Observe("DeformationOps.ConvexHull", *cube, *shape);
    run.Edit(Disks(false), [&](Model& mesh) {
        OP   op(mesh);
        auto context = std::make_shared<OPSubstantializeContext>(mesh);
        return run.Time("DeformationOps.Substantialize", [&] {
            return op.Substantialize(context, .1f, .1f);
        }) && std::abs(Solids::Volume(*mesh) - .2) < 1e-5;
    });
#if !defined(TS_BENCH_LEGACY)
    run.Edit(Disks(false), [&](Model& mesh) {
        Solidify shell;
        return run.Time("Solidify.Apply", [&] { return shell.Apply(*mesh); }) &&
               std::abs(Solids::Volume(*mesh) - .2) < 1e-5;
    });
#endif
}

/**
 * @brief Checks construction of finite, nonconstant UVs without altering mesh positions.
 * @param run Per-overload timer.
 */
void Charts(Audit& run) {
    for (int mode = 0; mode < 4; ++mode) {
        auto source = mode == 3 ? Disks(false) : Shapes::Icosahedron();
        run.Edit(
            source,
            [&](Model& mesh) {
                ParameterizationOps::OP op(mesh);
                bool                    ok = false;
                if (mode == 0) {
                    ok = run.Time("ParameterizationOps.Spherical", [&] { return op.Spherical(); });
                } else if (mode == 1) {
                    ok = run.Time(
                        "ParameterizationOps.Cylindrical", [&] { return op.Cylindrical(); });
                } else if (mode == 2) {
                    ok = run.Time("ParameterizationOps.Triplanar", [&] { return op.Triplanar(); });
                } else {
                    UVOps::OP chart(mesh, false);
                    ok = run.Time("UVOps.Unfold", [&] { return chart.Unfold(); });
                }
                const auto uv = mesh->GetVertexProperty<TexCoord>("v:tex");
                if (!ok || !uv) {
                    return false;
                }
                bool varied = false;
                for (auto v : mesh->Vertices()) {
                    if (mesh->GetPosition(v) != source->GetPosition(v) ||
                        !std::isfinite(uv[v][0]) || !std::isfinite(uv[v][1])) {
                        return false;
                    }
                    varied |= uv[v] != uv[Vertex(0)];
                }
                if (mode == 3) {
                    const auto a = uv[Vertex(1)] - uv[Vertex(0)];
                    const auto b = uv[Vertex(3)] - uv[Vertex(0)];
                    if (std::abs(a[0] * b[1] - a[1] * b[0]) < .1f) {
                        return false;
                    }
                }
                return varied;
            },
            mode == 3 ? 1 : 0,
            mode == 3 ? 1 : 2);
    }
    auto mesh = Disks(false);
    LabelSurface(*mesh, 21);
    const auto initial = SurfaceState(*mesh);
    UVOps::OP  chart(mesh, true);
    const auto chartMesh = run.Time<1024>("UVOps.GetMesh", [&] {
        const auto* volatile observed = chart.GetMesh().get();
        return observed;
    });
    RequireSurface(
        chartMesh && chartMesh != mesh.get() &&
            run.Time<64>("UVOps.HasBoundary", [&] { return chart.HasBoundary(); }),
        "Invalid chart ownership");
    const auto diagonal = mesh->GetEdge(mesh->FindHalfedge(Vertex(0), Vertex(2)));
    TimeActions(
        run,
        "UVOps.MarkStitchedEdge.1",
        chart,
        [&](auto& slot) { slot.emplace(mesh, true); },
        [&](UVOps::OP& item) { return item.MarkStitchedEdge(diagonal); },
        [&](const UVOps::OP& item) {
            return bool(item.GetMesh()->GetEdgeProperty<bool>("e:stitched")[diagonal]);
        });
    RequireSurface(
        run.Time("UVOps.BreakThrough.1", [&] { return chart.BreakThrough(); }) &&
            chartMesh->VerticesCount() == 6 && chartMesh->FacesCount() == 2 &&
            SurfaceState(*mesh) == initial,
        "Diagonal did not separate two UV islands");
    CheckTopology(*chartMesh, 2, 2);
    run.Observe("UVOps.BreakThrough.1", *mesh, *chartMesh);
    auto       cube = Cube();
    UVOps::OP  branch(cube, true);
    const auto edge     = cube->GetEdge(cube->GetHalfedge(Face(0)));
    const auto endpoint = cube->GetVertex(edge, 0);
    TimeActions(
        run,
        "UVOps.MarkStitchedEdge.2",
        branch,
        [&](auto& slot) { slot.emplace(cube, true); },
        [&](UVOps::OP& item) { return item.MarkStitchedEdge(&edge, 1); },
        [&](const UVOps::OP& item) {
            return bool(item.GetMesh()->GetEdgeProperty<bool>("e:stitched")[edge]);
        });
    RequireSurface(
        run.Time("UVOps.BreakThrough.2", [&] { return branch.BreakThrough(endpoint); }) &&
            branch.GetMesh()->VerticesCount() == 8 && branch.GetMesh()->FacesCount() == 6,
        "Isolated seam endpoint split");
    CheckTopology(*branch.GetMesh(), 0, 2);
    run.Observe("UVOps.BreakThrough.2", *cube, *branch.GetMesh());
}

/**
 * @brief Checks both bevel selection lifecycles, retained previews and all rounded primitives.
 * @param run Per-entry timer.
 */
void Bevels(Audit& run) {
    using namespace Chamfer;
    auto mesh = Shapes::Hexahedron();
    LabelSurface(*mesh, 12);
    const auto source = SurfaceState(*mesh);
    const Edge e(0);
    E::OP      edges(mesh.get());
    run.Time("Chamfer::E.AddSelectedEdge", [&] { edges.AddSelectedEdge(&e); });
    RequireSurface(
        run.Time<128>("Chamfer::E.IsSelected", [&] { return edges.IsSelected(&e); }) &&
            run.Time<128>("Chamfer::E.HasSelectedEdges", [&] { return edges.HasSelectedEdges(); }),
        "Missing bevel selection");
    E::BevelOptions options;
    options.width_          = .05f;
    options.segments_count_ = 3;
    const auto result       = run.Time("Chamfer::E.Bevel", [&] { return edges.Bevel(&options); });
    RequireSurface(
        result && result->FacesCount() > 6 && AuditGeometry(*result), "Invalid edge bevel");
    CheckTopology(*result, 0, 2);
    run.Observe("Chamfer::E.Bevel", *mesh, *result);
    E::BevelSession session;
    const auto      direct = run.Time(
        "BevelSession.Run", [&] { return session.Run(mesh.get(), std::span(&e, 1), &options); });
    RequireSurface(
        direct && SurfaceState(*direct) == SurfaceState(*result), "Session differs from facade");
    run.Observe("BevelSession.Run", *mesh, *direct);
    TimeActions(
        run,
        "Chamfer::E.Clear",
        edges,
        [&](auto& slot) { slot.emplace(mesh.get()).AddSelectedEdge(&e); },
        [](E::OP& item) {
            item.Clear();
            return true;
        },
        [&](const E::OP& item) { return !item.HasSelectedEdges() && !item.IsSelected(&e); });
    RequireSurface(
        !edges.HasSelectedEdges() && !edges.IsSelected(&e), "Edge bevel selection remained");
    E::Isolate preview(mesh);
    TimeActions(
        run,
        "Isolate.AddSelectedEdge.1",
        preview,
        [&](auto& slot) { slot.emplace(mesh); },
        [&](E::Isolate& item) {
            item.AddSelectedEdge(mesh->GetHalfedge(e, 0));
            return true;
        },
        [](const E::Isolate& item) { return item.HasSelectedEdges(); });
    RequireSurface(
        run.Time<128>("Isolate.HasSelectedEdges", [&] { return preview.HasSelectedEdges(); }),
        "No selected side");
    preview.Reset();
    TimeActions(
        run,
        "Isolate.AddSelectedEdge.2",
        preview,
        [&](auto& slot) {
            auto& item = slot.emplace(mesh);
            item.AddSelectedEdge(mesh->GetHalfedge(e, 0));
            item.Reset();
        },
        [&](E::Isolate& item) {
            item.AddSelectedEdge(e);
            return true;
        },
        [](const E::Isolate& item) { return item.HasSelectedEdges(); });
    RequireSurface(
        run.Time("Isolate.Bevel", [&] { return preview.Bevel(.05f); }), "Flat bevel rejected");
    const auto flat = run.Time<64>("Isolate.GetBevel", [&] { return preview.GetBevel(); });
    RequireSurface(
        flat && run.Time("Isolate.FilletRoundCorner", [&] { return preview.FilletRoundCorner(3); }),
        "Fillet rejected");
    const auto fillet = run.Time<64>("Isolate.GetBevelAndFilletRoundCorner", [&] {
        return preview.GetBevelAndFilletRoundCorner();
    });
    RequireSurface(
        fillet && run.Time<64>("Isolate.GetMesh", [&] { return preview.GetMesh(); }) == fillet &&
            fillet->FacesCount() > flat->FacesCount(),
        "Missing fillet");
    CheckTopology(*flat, 0, 2);
    CheckTopology(*fillet, 0, 2);
    run.Observe("Isolate.Bevel", *mesh, *flat);
    run.Observe("Isolate.FilletRoundCorner", *flat, *fillet);
    /*
     * Retain the flat and rounded previews for every tool. Reset should only
     * release its references, as it does for the user's retained preview.
     */
    std::vector<Model> retained;
    TimeActions(
        run,
        "Isolate.Reset",
        preview,
        [&](auto& slot) {
            auto& item = slot.emplace(mesh);
            item.AddSelectedEdge(e);
            RequireSurface(item.Bevel(.05f) && item.FilletRoundCorner(3), "Preview setup");
            retained.push_back(item.GetBevel());
            retained.push_back(item.GetBevelAndFilletRoundCorner());
        },
        [](E::Isolate& item) {
            item.Reset();
            return true;
        },
        [&](const E::Isolate& item) { return item.GetMesh() == mesh && !item.HasSelectedEdges(); });
    RequireSurface(
        preview.GetMesh() == mesh && !preview.HasSelectedEdges() && SurfaceState(*mesh) == source,
        "Bevel preview escaped");
    const Vertex v(0);
    V::OP        points(mesh);
    run.Time("Chamfer::V.AddSelectedVertex", [&] { points.AddSelectedVertex(v); });
    RequireSurface(
        run.Time<128>("Chamfer::V.IsSelected", [&] { return points.IsSelected(v); }) &&
            run.Time<128>(
                "Chamfer::V.HasSelectedVertices", [&] { return points.HasSelectedVertices(); }) &&
            run.Time("Chamfer::V.Bevel", [&] { return points.Bevel(.05f); }) &&
            run.Time<64>("Chamfer::V.GetContext", [&] { return points.GetContext(); }) &&
            run.Time<64>(
                "Chamfer::V.InsertedFaces", [&] { return points.InsertedFaces().size(); }) == 1 &&
            mesh->FacesCount() == 7,
        "Vertex bevel effect");
    CheckTopology(*mesh, 0, 2);
#if defined(TS_BENCH_PAIR)
    run.Observe("Chamfer::V.Bevel", *Shapes::Hexahedron(), *mesh);
#endif
    TimeActions(
        run,
        "Chamfer::V.Clear",
        points,
        [&](auto& slot) {
            auto copy = Shapes::Hexahedron();
            LabelSurface(*copy, 12);
            auto& item = slot.emplace(copy);
            item.AddSelectedVertex(v);
            RequireSurface(item.Bevel(.05f), "Vertex bevel setup");
        },
        [](V::OP& item) {
            item.Clear();
            return true;
        },
        [&](const V::OP& item) { return !item.HasSelectedVertices() && !item.IsSelected(v); });
    RequireSurface(
        !points.HasSelectedVertices() && !points.IsSelected(v), "Vertex selection remained");
    using namespace Chamfer::RoundShapes;
    const auto round = [&](Shape& shape, std::string_view bevelName, std::string_view filletName) {
        const auto base   = shape.GetMesh();
        const auto volume = Solids::Volume(*base);
        RequireSurface(
            run.Time(bevelName, [&] { return shape.Bevel(.025f); }), "Primitive bevel refused");
        const auto cut = shape.GetMesh();
        CheckTopology(*cut, 0, 2);
        RequireSurface(
            Solids::Volume(*cut) > 0 && Solids::Volume(*cut) < volume &&
                run.Time(filletName, [&] { return shape.FilletRoundCorner(3); }),
            "Primitive fillet refused");
        const auto rounded = shape.GetMesh();
        CheckTopology(*rounded, 0, 2);
        run.Observe(bevelName, *base, *cut);
        run.Observe(filletName, *cut, *rounded);
        RequireSurface(
            rounded->FacesCount() > cut->FacesCount() && AuditGeometry(*rounded),
            "Invalid primitive fillet");
    };
    Box          box;
    Pyramid      pyramid;
    Dodecahedron dodecahedron;
    Icosahedron  icosahedron;
    Cylinder     cylinder(12, 1, 2);
    round(box, "Box.Bevel", "Box.FilletRoundCorner");
    round(pyramid, "Pyramid.Bevel", "Pyramid.FilletRoundCorner");
    round(dodecahedron, "Dodecahedron.Bevel", "Dodecahedron.FilletRoundCorner");
    round(icosahedron, "Icosahedron.Bevel", "Icosahedron.FilletRoundCorner");
    round(cylinder, "Cylinder.Bevel", "Cylinder.FilletRoundCorner");
}

/**
 * @brief Verifies live-slot accounting, dense compaction and the exported polygon sizes.
 * @param run Per-entry timer. The companion script checks the C++ arrays from stdout.
 */
void Storage(Audit& run) {
#if !defined(TS_BENCH_LEGACY)
    auto empty = std::make_shared<Mesh>();
    LabelSurface(*empty, 11);
    const auto  before = empty->MakeSnapshot();
    FaceOps::OP op(empty);
    RequireSurface(
        !op.CoplanarSubdivision() && !op.CoplanarSubdivision(2) && !op.CatmullClark(1) &&
            empty->SharesStateWith(*before),
        "Empty subdivision reported success or wrote data");
#endif
    for (bool force : {false, true}) {
        auto disk = Disks(false);
        RequireSurface(EdgeOps::OP(disk).DissolveAllNotBorder(), "Disk setup");
        run.Edit(
            disk,
            [&](Model& mesh) {
                MiscOps::OP storage(mesh);
                if (!force) {
                    const auto ratio = run.Time<128>(
                        "MiscOps.MemUsageRate", [&] { return storage.MemUsageRate(); });
                    RequireSurface(
                        std::abs(ratio - 17.f / 21) < 1e-6, "Incorrect occupied storage ratio");
                }
                const bool ok = force ? run.Time(
                                            "MiscOps.ForceGarbageCollection",
                                            [&] { return storage.ForceGarbageCollection(); })
                                      : run.Time("MiscOps.GarbageCollection", [&] {
                                            return storage.GarbageCollection(1);
                                        });
                return ok && storage.MemUsageRate() == 1 && mesh->FacesSize() == 1 &&
                       mesh->EdgesSize() == 4 && mesh->VerticesSize() == 4;
            },
            1,
            1);
    }
    for (const int count : {4, 256}) {
        auto                disk = std::make_shared<Mesh>();
        std::vector<Vertex> ring;
        for (int i = 0; i < count; ++i) {
            const double angle = 2 * std::acos(-1.) * i / count;
            ring.push_back(disk->AddVertex(std::cos(angle), std::sin(angle), 0));
        }
        RequireSurface(disk->AddFace(ring).IsValid(), "Export fixture");
        MiscOps::OP storage(disk);
        const bool  ok =
            count == 4 ? storage.DumpCxxCode()
                        : run.Time("MiscOps.DumpCxxCode", [&] { return storage.DumpCxxCode(); });
        RequireSurface(ok && disk->Valence(Face(0)) == size_t(count), "C++ export failed");
    }
}

/**
 * @brief Verifies stroke, projection, plane and preview cuts against a box of volume eight.
 * @param run Per-entry timer.
 */
void Cuts(Audit& run) {
    using namespace FaceOps;
#if !defined(TS_BENCH_LEGACY)
    const std::array stroke = {glm::vec3(-1, 0, 1), glm::vec3(1, 0, 1)};
    const std::array wire   = {glm::vec3(-2, 0, 1), glm::vec3(2, 0, 1)};
    const glm::vec3  direction(0, 0, -1);
    const glm::dvec3 eye(0, 0, 4);
    const glm::dvec3 point(0), normal(1, 0, 0);
    auto             box = std::make_shared<Mesh>();
    Solids::Box(*box, {-1, -1, -1}, {1, 1, 1});
    for (int mode = 0; mode < 5; ++mode) {
        run.Edit(box->MakeSnapshot(), [&](Model& mesh) {
            bool ok = false;
            switch (mode) {
            case 0: ok = run.Time("Knife.Cut", [&] { return Knife::Cut(*mesh, stroke); }); break;
            case 1:
                ok = run.Time(
                    "Knife.Project", [&] { return Knife::Project(*mesh, wire, direction); });
                break;
            case 2:
                ok = run.Time(
                    "Knife.ProjectFrom", [&] { return Knife::ProjectFrom(*mesh, wire, eye); });
                break;
            case 3:
                ok = run.Time("Knife.CutPlane", [&] {
                    return Knife::CutPlane(*mesh, point, normal);
                }) == PlaneCutStatus::CUT;
                break;
            case 4:
                ok = run.Time("Knife.Bisect", [&] {
                    return Knife::Bisect(*mesh, point, normal, KnifeSide::POSITIVE);
                });
                break;
            }
            return ok &&
                   mesh->FacesCount() == (mode == 4   ? 6
                                          : mode == 3 ? 10
                                                      : 7) &&
                   std::abs(Solids::Volume(*mesh) - (mode == 4 ? 4 : 8)) < 1e-6;
        });
    }
    LabelSurface(*box, 19);
    const auto   saved = SurfaceState(*box);
    KnifePreview preview(*box);
    RequireSurface(
        run.Time<64>("KnifePreview.IsCurrent", [&] { return preview.IsCurrent(*box); }),
        "Preview stale on construction");
    const auto check = [&](const Model& result, bool half) {
        RequireSurface(
            result && result->FacesCount() == (half ? 6 : 7) &&
                std::abs(Solids::Volume(*result) - (half ? 4 : 8)) < 1e-6 &&
                SurfaceState(*box) == saved,
            "Invalid knife preview");
        CheckTopology(*result, 0, 2);
    };
    check(run.Time("KnifePreview.Cut", [&] { return preview.Cut(stroke); }), false);
    check(
        run.Time("KnifePreview.Project", [&] { return preview.Project(wire, direction); }), false);
    check(
        run.Time("KnifePreview.ProjectFrom", [&] { return preview.ProjectFrom(wire, eye); }),
        false);
    check(
        run.Time(
            "KnifePreview.Bisect",
            [&] { return preview.Bisect(point, normal, KnifeSide::NEGATIVE); }),
        true);
#endif
    run.Edit(Cube(), [&](Model& mesh) {
        const std::array lines = {
            FaceEdgeNetEdge{Vertex(0), Vertex(2)}
        };
        return run.Time(
                   "FaceOps.SplitFaceEdgeNet",
                   [&] { return SplitFaceEdgeNet(mesh.get(), Face(0), lines); }) &&
               mesh->FindHalfedge(Vertex(0), Vertex(2)).IsValid() && mesh->FacesCount() == 7;
    });
    auto                disk = std::make_shared<Mesh>();
    std::vector<Vertex> ring;
    for (auto p : std::array<glm::vec2, 8>{
             {{0, 0}, {1, 0}, {2, 0}, {2, 1}, {2, 2}, {1, 2}, {0, 2}, {0, 1}}
    }) {
        ring.push_back(disk->AddVertex(p.x, p.y, 0));
    }
    RequireSurface(disk->AddFace(ring).IsValid(), "Grid input");
    run.Edit(
        disk,
        [&](Model& mesh) {
            return run.Time(
                       "FaceOps.GridFillFace", [&] { return GridFillFace(mesh.get(), Face(0)); }) &&
                   mesh->IsQuadMesh() && mesh->FacesCount() == 4 && mesh->VerticesCount() == 9;
        },
        1,
        1);
}

#if !defined(TS_BENCH_LEGACY)
/**
 * @brief Checks crease tags and preview equivalence for subdivision and thickness.
 * @param run Per-entry timer.
 */
void Refinement(Audit& run) {
    using Refine = FaceOps::WeightedSubdivision;
    auto cube    = Cube();
    LabelSurface(*cube, 43);
    const auto e = cube->GetEdge(cube->GetHalfedge(Face(0)));
    RequireSurface(
        run.Time(
            "WeightedSubdivision.SetSharpness.1",
            [&] { return Refine::SetSharpness(*cube, std::array{e}, .5f); }) &&
            cube->GetEdgeProperty<Scalar>("e:crease")[e] == .5f &&
            run.Time(
                "WeightedSubdivision.SetSharpness.2",
                [&] { return Refine::SetSharpness(*cube, std::array{Vertex(0)}, 2); }) &&
            cube->GetVertexProperty<Scalar>("v:crease")[Vertex(0)] == 2 &&
            run.Time(
                "WeightedSubdivision.SetRimSharpness",
                [&] { return Refine::SetRimSharpness(*cube, std::array{Face(0)}, 1); }),
        "Wrong subdivision tags");
    for (auto side : cube->Halfedges(Face(0))) {
        RequireSurface(
            cube->GetEdgeProperty<Scalar>("e:crease")[cube->GetEdge(side)] == 1,
            "Incorrect rim weight");
    }
    const auto before = SurfaceState(*cube);
    const auto preview =
        run.Time("WeightedSubdivision.Preview", [&] { return Refine::Preview(*cube); });
    RequireSurface(
        preview && SurfaceState(*cube) == before &&
            run.Time("WeightedSubdivision.Apply", [&] { return Refine::Apply(*cube); }) &&
            SurfaceState(*cube) == SurfaceState(*preview) && cube->FacesCount() == 24 &&
            cube->GetPosition(Vertex(0)) == Point(0, 0, 0),
        "Creased preview mismatch");
    CheckTopology(*cube, 0, 2);
    auto sheet = Disks(false);
    LabelSurface(*sheet, 25);
    const DeformationOps::Solidify shell;
    const auto thick = run.Time("Solidify.Preview", [&] { return shell.Preview(*sheet); });
    RequireSurface(
        thick && sheet->FacesCount() == 2 &&
            run.Time("Solidify.Callback", [&] { return shell(sheet); }) &&
            SurfaceState(*sheet) == SurfaceState(*thick),
        "Inconsistent solidification");
    CheckTopology(*sheet, 0, 2);
}

#endif
/**
 * @brief Cuts each fan of a pinched pair and checks that the cut removes the geometric contact.
 * @param run Records the complete pinched-vertex repair.
 */
void PinchedBevel(Audit& run) {
    auto pinched = Pinch();
#if !defined(TS_BENCH_LEGACY)
    const auto saved = pinched->MakeSnapshot();
    RequireSurface(
        !Chamfer::V::NonManifold::Exec(pinched, 2) && pinched->SharesStateWith(*saved),
        "Rejected corner changed the original pinch");
#endif
    run.Edit(
        pinched,
        [&](Model& mesh) {
            return run.Time(
                       "NonManifold.Exec",
                       [&] { return Chamfer::V::NonManifold::Exec(mesh, .1f); }) &&
                   mesh->VerticesCount() == 8 && mesh->FacesCount() == 2 &&
                   AuditGeometry(*mesh, false);
        },
        2,
        2);
}

/**
 * @brief Checks mixed invalid seam selections and a planar section through a quad.
 * @param run Records the segment calculation for one face.
 */
void SeamErrors(Audit& run) {
    auto cube = Cube();
#if !defined(TS_BENCH_LEGACY)
    UVOps::OP  chart(cube, true);
    const Edge selection[] = {Edge(0), Edge()};
    RequireSurface(
        !chart.MarkStitchedEdge(selection, 2) &&
            !chart.GetMesh()->GetEdgeProperty<bool>("e:stitched")[selection[0]] &&
            !chart.BreakThrough(),
        "Invalid seam wrote a partial selection");
    RequireSurface(
        chart.MarkStitchedEdge(Edge(0)) && !chart.BreakThrough(Vertex()), "Invalid seam vertex");
#endif
    const Math3D::Plane         plane(glm::vec3(1, 0, 0), .5f);
    Math3D::LineSegmentSequence segments;
    EdgeOps::OPCutPerformer     cut(cube.get(), plane);
#if !defined(TS_BENCH_LEGACY)
    RequireSurface(
        run.Time("OPCutPerformer.Calc", [&] { return cut.Calc(Face(0), segments); }) &&
            segments.Count() == 1,
        "Missing face section");
#else
    RequireSurface(
        !run.Time("OPCutPerformer.Calc", [&] { return cut.Calc(Face(0), segments); }),
        "Unexpected legacy plane section implementation");
#endif
}

/**
 * @brief Compares interactive deformation updates with fresh evaluation at the same parameter.
 * @param run Measures only updates on already prepared contexts.
 */
void Controls(Audit& run) {
    using namespace DeformationOps;
    auto input = Shapes::Icosahedron();
    input->SetPosition(Vertex(0), input->GetPosition(Vertex(0)) * .75f);
    LabelSurface(*input, 58);
    const auto reference = SurfaceState(*input);
    const auto preview   = [&]<class Context>(
                             std::string_view name, const auto& apply, const auto& update) {
        auto active  = input->MakeSnapshot();
        auto check   = input->MakeSnapshot();
        auto context = std::make_shared<Context>(active);
        OP   first(active), second(check);
        RequireSurface(
            apply(first, .05f, context) && apply(second, .15f, nullptr), "Control setup failed");
        const auto    before = SurfaceState(*active);
        PreparedDrags drags(input, active, context, [&](Model& branch, auto& tool) {
            OP op(branch);
            return apply(op, .05f, tool);
        });
        drags.Time(run, name, [&](auto& tool) {
            update(tool, .15f);
            return true;
        });
        CheckTopology(*active, 0, 2);
        RequireSurface(
            before != SurfaceState(*active) && SurfaceState(*input) == reference, "Stale preview");
        bool matches = true;
        for (auto v : active->Vertices()) {
            matches &= Norm(active->GetPosition(v) - check->GetPosition(v)) < 2e-6f;
        }
        run.Observe(
            name, *input, *active, matches ? nullptr : "Control differs from direct evaluation");
    };
    const auto       percent = [](auto& context, float value) { context.SetPercentOffset(value); };
    preview.template operator()<OPCubizationContext>(
        "CubizationContext.SetPercentOffset",
        [](OP& op, float t, auto context) { return op.Cubization(t, context); },
        percent);
    preview.template operator()<OPSphericizeContext>(
        "SphericizeContext.SetPercentOffset",
        [](OP& op, float t, auto context) { return op.Sphericize(t, context); },
        percent);
    /*
     * Layer3D computes inverse-square weights from the original cage, then
     * updates vertices in order. Dragging reuses those initial targets.
     */
    {
        auto                    mesh = input->MakeSnapshot();
        std::vector<glm::dvec3> positions, expected;
        for (auto v : input->Vertices()) {
            positions.emplace_back(ToGLM(input->GetPosition(v)));
        }
        expected           = positions;
        const auto initial = positions;
        for (auto v : input->Vertices()) {
            glm::dvec3 sum(0);
            double     total = 0;
            for (auto neighbor : input->Vertices(v)) {
                const auto   delta = initial[neighbor.Index()] - initial[v.Index()];
                const double w     = 1. / glm::dot(delta, delta);
                sum += positions[neighbor.Index()] * w;
                total += w;
            }
            const auto goal      = sum / total;
            positions[v.Index()] = glm::mix(initial[v.Index()], goal, .05);
            expected[v.Index()]  = glm::mix(initial[v.Index()], goal, .15);
        }
        auto context = std::make_shared<OPLaplaceSmoothingContext>(mesh);
        RequireSurface(OP(mesh).LaplaceSmoothing(.05f, context), "Laplace setup");
        run.Time(
            "LaplaceSmoothingContext.SetPercentOffset", [&] { context->SetPercentOffset(.15f); });
        CheckTopology(*mesh, 0, 2);
        run.Observe("LaplaceSmoothingContext.SetPercentOffset", *input, *mesh);
        for (auto v : mesh->Vertices()) {
            RequireSurface(
                glm::distance(glm::dvec3(ToGLM(mesh->GetPosition(v))), expected[v.Index()]) < 2e-6,
                "Laplace drag disagrees with the ordered reference");
        }
    }
    preview.template operator()<OPTaperContext>(
        "TaperContext.SetPercentOffset",
        [](OP& op, float t, auto context) {
            return op.Taper(context, Math3D::CoordinateDir::PZ, t);
        },
        percent);
    preview.template operator()<OPContortContext>(
        "ContortContext.RotateTo",
        [](OP& op, float t, auto context) {
            return op.Contort(context, Math3D::CoordinateDir::PX, t);
        },
        [](auto& context, float t) { context.RotateTo(t); });
    preview.template operator()<OPVertexNormalOffsetContext>(
        "NormalOffsetContext.SetOffset",
        [](OP& op, float t, auto context) { return op.VertexNormalOffset(t, context); },
        [](auto& context, float t) { context.SetOffset(t); });
    auto disk = Disks(false);
    run.Edit(disk, [&](Model& mesh) {
        auto control = std::make_shared<OPSubstantializeContext>(mesh);
        if (!OP(mesh).Substantialize(control, .1f, .1f)) {
            return false;
        }
        PreparedDrags drags(disk, mesh, control, [&](Model& branch, auto& tool) {
            return OP(branch).Substantialize(tool, .1f, .1f);
        });
        drags.Time(run, "SubstantializeContext.SetFrontVerticesOffset", [](auto& tool) {
            tool.SetFrontVerticesOffset(.2f);
            return true;
        });
        if (std::abs(Solids::Volume(*mesh) - .3) > 1e-5) {
            return false;
        }
        drags.Time(run, "SubstantializeContext.SetBackVerticesOffset", [](auto& tool) {
            tool.SetBackVerticesOffset(.15f);
            return true;
        });
        return std::abs(Solids::Volume(*mesh) - .35) < 1e-5;
    });
#if !defined(TS_BENCH_LEGACY)
    run.Edit(Disks(false), [&](Model& mesh) {
        auto control = std::make_shared<OPSubstantializeContext>(mesh);
        if (!OP(mesh).Substantialize(control, .1f, .1f)) {
            return false;
        }
        control->SetFrontVerticesOffset(.2f);
        control->SetBackVerticesOffset(.15f);
        return run.Time("SubstantializeContext.TrySetOffsets", [&] {
            return control->TrySetOffsets(.12f, .1f);
        }) && std::abs(Solids::Volume(*mesh) - .22) < 1e-5;
    });
#endif
    const auto drag = [&](std::string_view name, Model& mesh, const auto& move) {
        const auto before = SurfaceState(*mesh);
#if defined(TS_BENCH_PAIR)
        const auto saved = mesh->MakeSnapshot();
#endif
        run.Time(name, move);
        CheckTopology(*mesh, 0, 2);
        const auto after = SurfaceState(*mesh);
#if defined(TS_BENCH_PAIR)
        const auto first = mesh->MakeSnapshot();
        move();
        const char* problem = after == before                ? "Drag did not move"
                              : SurfaceState(*mesh) != after ? "Absolute drag accumulated"
                                                             : nullptr;
        run.Observe(name, *saved, *first, problem);
#else
        RequireSurface(after != before, "Drag did not move");
        move();
        RequireSurface(SurfaceState(*mesh) == after, "Absolute drag accumulated");
#endif
    };
    {
        auto mesh = Cube();
        LabelSurface(*mesh, 77);
        auto context = std::make_shared<EdgeOps::OPRingcutContext>(mesh);
        RequireSurface(EdgeOps::OP(mesh).RingCut(Edge(0), context).IsValid(), "Ring drag setup");
        drag("RingcutContext.SetPercentOffset", mesh, [&] { context->SetPercentOffset(.3f); });
    }
    {
        auto mesh = Shapes::Hexahedron();
        LabelSurface(*mesh, 77);
        auto context = std::make_shared<EdgeOps::OPDriftContext>(mesh);
        RequireSurface(EdgeOps::OP(mesh).Drift(Halfedge(0), context, .1f), "Slide setup");
        drag("DriftContext.SetPercentOffset", mesh, [&] { context->SetPercentOffset(.2f); });
    }
    {
        auto mesh = Cube();
        LabelSurface(*mesh, 77);
        auto context = std::make_shared<VertexOps::OPChamferContext>(mesh);
        RequireSurface(
            VertexOps::OP(mesh).Chamfer(Vertex(0), context, .1f), "Vertex chamfer setup");
        drag("ChamferContext.SetPercentOffset", mesh, [&] { context->SetPercentOffset(.15f); });
    }
    {
        auto mesh = Cube();
        LabelSurface(*mesh, 77);
        auto context = std::make_shared<VertexOps::OPExtrusionFaceContext>(mesh);
        RequireSurface(
            VertexOps::OP(mesh).ExtrusionFace(Vertex(0), context, .1f), "Vertex fan setup");
        drag("ExtrusionFaceContext.SetPercentOffset", mesh, [&] {
            context->SetPercentOffset(.15f);
        });
    }
    {
        auto mesh = Cube();
        LabelSurface(*mesh, 77);
        auto context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
        RequireSurface(FaceOps::OP(mesh).CenterSplit(Face(0), context), "Center split setup");
        drag("CenterSplitContext.SetOffset", mesh, [&] { context->SetOffset(.03f); });
    }
    {
        auto mesh = Cube();
        LabelSurface(*mesh, 77);
        Chamfer::V::OP op(mesh);
        op.AddSelectedVertex(Vertex(0));
        RequireSurface(op.Bevel(.05f), "Corner drag setup");
        auto context = op.GetContext();
        drag("BevelContext.SetOffset", mesh, [&] { context->SetOffset(.1f); });
    }
}

#if !defined(TS_BENCH_LEGACY)
/**
 * @brief Tests the optional shell predicates independently of the public thickness operation.
 * @param run Receives the two geometric predicates and the connectivity check separately.
 */
void ShellPredicates(Audit& run) {
    using DeformationOps::ShellControl;
    using DeformationOps::Detail::PlanarShell;
    auto                      source = Disks(false);
    auto                      result = Cube();
    std::vector<ShellControl> front, back;
    std::vector<Vertex>       partners;
    for (auto v : source->Vertices()) {
        const auto p   = ToGLM(source->GetPosition(v));
        const auto top = Vertex(v.Index() + 4);
        front.push_back({
            top, p, {0, 0, 1}
        });
        back.push_back({
            v, p, {0, 0, -1}
        });
        partners.push_back(top);
    }
    const auto bounds =
        run.Time("PlanarShell.Measure", [&] { return PlanarShell::Measure(*source, front); });
    RequireSurface(
        run.Time("PlanarShell.Covers", [&] { return bounds.Covers(*result, front, back); }) &&
            !bounds.Covers(*result, back, front),
        "Shell separation orientation");
    RequireSurface(
        run.Time(
            "Shell.AcceptShell",
            [&] { return DeformationOps::Detail::AcceptShell(*source, *result, partners); }),
        "Valid shell refused");
    result->SetPosition(Vertex(4), result->GetPosition(Vertex(5)));
    RequireSurface(
        !DeformationOps::Detail::AcceptShell(*source, *result, partners),
        "Collapsed shell edge accepted");
    front.front().normal_.x = 1;
    const auto invalid      = PlanarShell::Measure(*source, front);
    RequireSurface(!invalid.Covers(*result, front, back), "Skew control certified as planar");
}
#endif

}

/**
 * @brief Runs one untimed warm-up pass followed by the requested number of complete passes.
 * @param argc Argument count.
 * @param argv Optional CSV destination and pass count. No arguments runs just the checks.
 * @return Nonzero on a failed postcondition, bad arguments or an incomplete write.
 */
int main(int argc, char** argv) {
    if (argc > 3) {
        return 2;
    }
    int repeats = 31;
    if (argc == 3) {
        const std::string_view arg(argv[2]);
        const auto             end = arg.data() + arg.size();
        auto [ptr, error]          = std::from_chars(arg.data(), end, repeats);
        if (error != std::errc{} || ptr != end || repeats < 1 || repeats > 10000) {
            return 2;
        }
    }
    std::ofstream stream;
    if (argc == 1) {
        repeats = 0;
    } else {
        stream.exceptions(std::ios::badbit | std::ios::failbit);
        stream.open(argv[1]);
        stream << "pass,entry,batch,ns";
#if defined(TS_BENCH_PAIR)
        stream << ",status,input,output";
#endif
        stream << '\n';
    }
    for (int pass = 0; pass <= repeats; ++pass) {
        Audit run;
        try {
            Measurements(run);
            Vertices(run);
            Edges(run);
            Faces(run);
            Deformations(run);
            Charts(run);
            Bevels(run);
            Storage(run);
            Cuts(run);
#if !defined(TS_BENCH_LEGACY)
            Refinement(run);
#endif
            SeamErrors(run);
            PinchedBevel(run);
            Controls(run);
#if !defined(TS_BENCH_LEGACY)
            ShellPredicates(run);
#endif
            if (pass) {
                run.Write(stream, pass);
            }
        } catch (const std::exception& ex) {
            const auto key = run.Current();
            std::fprintf(
                stderr, "Pass %d, %.*s failed: %s\n", pass, int(key.size()), key.data(), ex.what());
            return 1;
        }
    }
    if (stream.is_open()) {
        stream.close();
    }
    return 0;
}
