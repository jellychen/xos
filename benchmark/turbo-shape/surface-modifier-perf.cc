/**
 * @file surface-modifier-perf.cc
 * @brief Measures fresh deformations with a retained COW parent and independent output checks.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/deformation/op.h>

#if !defined(TS_BENCH_LEGACY)
#include <surface/doctor/doctor.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using XOS::TS::Math3D::CoordinateDir;

#if !defined(TS_BENCH_LEGACY)
/**
 * @brief Verifies the reversed winding and restores only its slot convention for comparison.
 * @param source Labeled closed control mesh.
 * @param result Reflected branch with outward face cycles.
 * @return Legacy slot order with the actual reflected position bits.
 */
std::vector<uint32_t> ReflectionState(const Mesh& source, const Mesh& result) {
    const auto corners = source.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto actual  = result.GetHalfedgeProperty<uint32_t>("h:sample");
    RequireSurface(
        actual && source.VertexProperties() == result.VertexProperties() &&
            source.HalfedgeProperties() == result.HalfedgeProperties() &&
            source.EdgeProperties() == result.EdgeProperties() &&
            source.FaceProperties() == result.FaceProperties() &&
            source.VerticesSize() == result.VerticesCount() &&
            source.HalfedgesSize() == result.HalfedgesCount() &&
            source.FacesSize() == result.FacesCount() &&
            source.VerticesSize() == result.VerticesSize() &&
            source.HalfedgesSize() == result.HalfedgesSize() &&
            source.FacesSize() == result.FacesSize(),
        "Reflection changed the slot or property inventory");
    auto copy = source.MakeSnapshot();
    for (auto v : source.Vertices()) {
        RequireSurface(
            result.GetHalfedge(v) == source.PrevHalfedge(source.GetHalfedge(v)),
            "Reflection changed the vertex representative");
        copy->SetPosition(v, result.GetPosition(v));
    }
    for (auto f : source.Faces()) {
        RequireSurface(
            result.GetHalfedge(f) == source.NextHalfedge(source.GetHalfedge(f)),
            "Reflection changed the face representative");
    }
    for (auto h : source.Halfedges()) {
        RequireSurface(
            result.GetFace(h) == source.GetFace(h) && result.ToVertex(h) == source.FromVertex(h) &&
                result.NextHalfedge(h) == source.PrevHalfedge(h) &&
                result.PrevHalfedge(h) == source.NextHalfedge(h) &&
                actual[h] == corners[source.PrevHalfedge(h)],
            "Reflection changed a corner or its connectivity");
    }
    const auto check = [](const auto& elements, const auto& a, const auto& b) {
        RequireSurface(a && b, "Missing sample labels");
        for (auto element : elements) {
            RequireSurface(a[element] == b[element], "Reflection changed a label");
        }
    };
    check(
        source.Vertices(),
        source.GetVertexProperty<uint32_t>("v:sample"),
        result.GetVertexProperty<uint32_t>("v:sample"));
    check(
        source.Edges(),
        source.GetEdgeProperty<uint32_t>("e:sample"),
        result.GetEdgeProperty<uint32_t>("e:sample"));
    check(
        source.Faces(),
        source.GetFaceProperty<uint32_t>("f:sample"),
        result.GetFaceProperty<uint32_t>("f:sample"));
    return SurfaceState(*copy);
}
#endif

/**
 * @brief Times one complete modifier on a fresh branch for every sample.
 * @param source Labeled immutable mesh kept alive across all iterations.
 * @param name CSV label.
 * @param count Odd number of timed calls.
 * @param edit Operation performed after acquiring the working snapshot.
 */
template <class Edit>
void Measure(const Mesh& source, const char* name, unsigned count, const Edit& edit) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    times.reserve(count);
    std::shared_ptr<Mesh> result;
    for (unsigned i = 0; i <= count; ++i) {
        result = source.MakeSnapshot();
        DeformationOps::OP op(result);
        const auto         begin = Clock::now();
        const bool         valid = edit(op);
        const auto elapsed       = std::chrono::duration<double, std::milli>(Clock::now() - begin);
        RequireSurface(valid, "Modifier rejected a valid fixture");
        if (i) {
            times.push_back(elapsed.count());
        }
    }

    /*
     * Keep the independent topology audit, labels and optional normal columns
     * outside the timer. Compare physical slots and floating-point bit patterns.
     */
    CheckTopology(*result, 0, 0);
#if defined(TS_BENCH_LEGACY)
    auto words = SurfaceState(*result);
#else
    RequireSurface(Doctor::Inspect(*result).IsClean(), "Invalid solid after deformation");
    auto words = std::string_view(name).starts_with("mirror-") ? ReflectionState(source, *result)
                                                               : SurfaceState(*result);
#endif
    const auto addNormal = [&](const Normal& normal) {
        for (int axis = 0; axis < 3; ++axis) {
            const auto bits = std::bit_cast<std::array<uint32_t, sizeof(Scalar) / 4>>(normal[axis]);
            words.insert(words.end(), bits.begin(), bits.end());
        }
    };
    if (const auto faces = result->GetFaceProperty<Normal>("f:normal")) {
        for (auto f : result->Faces()) {
            addNormal(faces[f]);
        }
    }
    if (const auto vertices = result->GetVertexProperty<Normal>("v:normal")) {
        for (auto v : result->Vertices()) {
            addNormal(vertices[v]);
        }
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "%s,%.7f,%llu\n",
        name,
        times[count / 2],
        static_cast<unsigned long long>(SurfaceDigest(words)));
    std::fflush(stdout);
}

}

/**
 * @brief Profiles both inexpensive and iterative operations without reuse of computed edits.
 * @param argc Number of arguments.
 * @param argv Optional width, height, triangle flag and odd repetition count.
 * @return Zero after checking every result and the retained parent version.
 */
int main(int argc, char** argv) {
    const unsigned width     = argc > 1 ? std::stoul(argv[1]) : 256;
    const unsigned height    = argc > 2 ? std::stoul(argv[2]) : 208;
    const bool     triangles = argc <= 3 || std::stoi(argv[3]) != 0;
    const unsigned count     = argc > 4 ? std::stoul(argv[4]) : 5;
    RequireSurface(count % 2 == 1, "Expected an odd number of repetitions");
    const auto root = MakeSample(SampleKind::TORUS, width, height, triangles, 42);
    LabelSurface(*root, 42);
    const auto original = SurfaceState(*root);
    const auto measure  = [&](const char* name, const auto& edit) {
        Measure(*root, name, count, edit);
    };
    glm::mat4 matrix(1.0f);
    matrix[0][1] = 0.125f;
    matrix[2][0] = 0.0625f;
    matrix[3][2] = 0.25f;
    measure("transform", [&](auto& op) { return op.Transform(matrix); });
    measure("mirror-x", [](auto& op) { return op.MirrorX(); });
    measure("mirror-y", [](auto& op) { return op.MirrorY(); });
    measure("mirror-z", [](auto& op) { return op.MirrorZ(); });
    measure("cubization", [](auto& op) { return op.Cubization(0.25f, nullptr); });
    measure("sphericize", [](auto& op) { return op.Sphericize(0.25f, nullptr); });
    measure("taper", [](auto& op) { return op.Taper(nullptr, CoordinateDir::PZ, 0.25f); });
    measure("contort", [](auto& op) { return op.Contort(nullptr, CoordinateDir::PX, 12.0f); });
    measure("normal-offset", [](auto& op) { return op.VertexNormalOffset(0.01f); });
    measure("laplace", [](auto& op) { return op.LaplaceSmoothing(0.25f, nullptr); });
    measure("uniform-3", [](auto& op) { return op.Smoothing(3, true); });
    measure("cotangent-3", [](auto& op) { return op.Smoothing(3, false); });
    RequireSurface(SurfaceState(*root) == original, "Operator changed its retained COW parent");
}
