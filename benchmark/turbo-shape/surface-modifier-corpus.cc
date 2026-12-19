/**
 * @file surface-modifier-corpus.cc
 * @brief Streams complete before and after states for independent modifier executables.
 */

#include "surface-state.h"
#include "surface-topology.h"

#if !defined(TS_BENCH_LEGACY)
#include <surface/doctor/doctor.h>
#endif
#include <surface/operator/deformation/op.h>

#include <cstdio>
#include <string>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using XOS::TS::Math3D::CoordinateDir;

/**
 * @brief Writes a length-delimited state including custom labels and generated normals.
 * @param mesh Immutable surface under test.
 * @param id Zero-based model number.
 * @param name Operation or input marker.
 */
void Emit(const Mesh& mesh, unsigned id, const char* name) {
    auto       words = SurfaceState(mesh);
    const auto put   = [&](const Normal& normal) {
        for (int k = 0; k < 3; ++k) {
            const auto bits = std::bit_cast<std::array<uint32_t, sizeof(Scalar) / 4>>(normal[k]);
            words.insert(words.end(), bits.begin(), bits.end());
        }
    };
    if (const auto normals = mesh.GetFaceProperty<Normal>("f:normal")) {
        for (auto f : mesh.Faces()) {
            put(normals[f]);
        }
    }
    if (const auto normals = mesh.GetVertexProperty<Normal>("v:normal")) {
        for (auto v : mesh.Vertices()) {
            put(normals[v]);
        }
    }
    std::printf(
        "%u %s %zu %zu\n", id, name, size_t(mesh.FacesCount()), words.size() * sizeof(uint32_t));
    RequireSurface(
        std::fwrite(words.data(), sizeof(uint32_t), words.size(), stdout) == words.size(),
        "Truncated raw modifier stream");
}

/**
 * @brief Builds closed solids, open sheets and tubes with varying face degrees and shear.
 * @param id Model number selecting topology, displacement and scale.
 * @param large Require at least one hundred thousand faces, including the timed fixture.
 * @return Mesh with four test labels per domain and deterministic index order.
 */
std::shared_ptr<Mesh> Model(unsigned id, bool large) {
    const bool timed     = large && id == 0;
    const auto kind      = timed ? SampleKind::TORUS : static_cast<SampleKind>(id % 4);
    const bool triangles = timed || id / 4 % 3 == 0;
    const bool mixed     = !timed && id / 4 % 3 == 1;
    unsigned   width = 6 + id * 7 % 11, height = 5 + id * 3 % 9;
    if (large) {
        width  = kind == SampleKind::PRISM ? 32 : 256 + id % 13;
        height = timed ? 208 : (triangles ? 50500 : mixed ? 75750 : 101000) / width + 1;
    }
    auto mesh = MakeSample(kind, width, height, triangles, timed ? 42 : 143 * id + 13, mixed);

    /*
     * Nonplanar sheets ensure that uniform smoothing actually does work.
     * Jitter stays below the local edge scale, including on thin shells.
     */
    if (!timed && kind != SampleKind::PRISM) {
        const double jitter = 0.08 / std::max(width, height);
        for (auto v : mesh->Vertices()) {
            auto point = mesh->GetPosition(v);
            point[2] += jitter * std::sin(double(v.Index()) * 1.7 + id);
            mesh->SetPosition(v, point);
        }
    }
    LabelSurface(*mesh, timed ? 42 : id);
    return mesh;
}

/**
 * @brief Branches from the same parent before each independent operation.
 * @param id Model number controlling axis, strength and smoothing iterations.
 * @param large Restrict the large suite to both explicit smoothing methods.
 */
void Run(unsigned id, bool large) {
    auto source = Model(id, large);
    RequireSurface(!large || source->FacesCount() > 100000, "Large fixture too small");
    CheckTopology(*source);
    const auto initial = SurfaceState(*source);
    Emit(*source, id, "input");
    const auto measure = [&](const char* name, const auto& edit) {
        auto               work = source->MakeSnapshot();
        DeformationOps::OP op(work);
        RequireSurface(edit(op), "Modifier rejected an input from the reference corpus");
        CheckTopology(*work);
        RequireSurface(SurfaceState(*source) == initial, "Edit leaked into its parent");

        /*
         * Record the independent diagnosis separately from the operator
         * state. The reader checks the exact model and operation, including
         * cases that the previous implementation refused to publish.
         */
        std::string label(name);
#if !defined(TS_BENCH_LEGACY)
        const auto report = Doctor::Inspect(*work);
        if (!report.IsCleanSurface()) {
            RequireSurface(
                work->IsManifoldTopology() && report.manifold_ && report.complete_ &&
                    report.invalid_vertices_.empty() && report.isolated_vertices_.empty() &&
                    report.degenerate_edges_.empty() && report.degenerate_faces_.empty() &&
                    report.unresolved_faces_.empty() && report.reversed_faces_.empty() &&
                    report.zero_volume_shells_.empty() && !report.intersections_.empty(),
                "Unexpected geometric defect");
            label = "contact-" + label;
        }
#endif
        Emit(*work, id, label.c_str());

        /*
         * Keep the result alive during restoration. Both versions must retain
         * the complete ordered state after two assignments.
         */
        const auto saved = work->MakeSnapshot();
        *work            = *source;
        RequireSurface(SurfaceState(*work) == initial, "Undo lost mesh data");
        *work = *saved;
        RequireSurface(SurfaceState(*work) == SurfaceState(*saved), "Redo changed the result");
    };

    if (!large) {
        const float strength = 0.04f + 0.01f * (id % 22);
        const auto  axis     = static_cast<CoordinateDir>(id % 6);
        glm::mat4   matrix(1);
        matrix[0][1] = strength;
        matrix[2][0] = 0.0625f;
        matrix[3][2] = -0.5f;
        measure("transform", [&](auto& op) { return op.Transform(matrix); });
        measure("mirror-x", [](auto& op) { return op.MirrorX(); });
        measure("mirror-y", [](auto& op) { return op.MirrorY(); });
        measure("mirror-z", [](auto& op) { return op.MirrorZ(); });
        measure("cubization", [&](auto& op) { return op.Cubization(strength, nullptr); });
        measure("sphericize", [&](auto& op) { return op.Sphericize(strength, nullptr); });
        measure("taper", [&](auto& op) { return op.Taper(nullptr, axis, strength); });
        measure("contort", [&](auto& op) { return op.Contort(nullptr, axis, strength * 20); });
        measure("normal-offset", [&](auto& op) { return op.VertexNormalOffset(strength * 0.01f); });
        measure("laplace", [&](auto& op) { return op.LaplaceSmoothing(strength, nullptr); });
    }
    const unsigned passes = large && !id ? 3 : 1 + id % 7;
    measure("uniform", [&](auto& op) { return op.Smoothing(passes, true); });
    measure("cotangent", [&](auto& op) { return op.Smoothing(passes, false); });
}

}

/**
 * @brief Produces binary records for a selected range of either corpus.
 * @param argc Argument count.
 * @param argv Optional model count, large flag and first model number.
 * @return Zero after all independent audits and writes succeed.
 */
int main(int argc, char** argv) {
    const unsigned count = argc > 1 ? std::stoul(argv[1]) : 1000;
    const bool     large = argc > 2 && std::stoi(argv[2]) != 0;
    const unsigned first = argc > 3 ? std::stoul(argv[3]) : 0;
    for (unsigned i = 0; i < count; ++i) {
        Run(first + i, large);
    }
    return std::fflush(stdout) != 0;
}
