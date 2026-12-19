/**
 * @file surface-triangulation-perf.cc
 * @brief Measures the same low-level split on labeled planar surfaces in both kernels.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/triangularization.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks the oriented XY area using coordinates widened before subtraction.
 * @param mesh Planar disk with counterclockwise boundary.
 * @return Twice the signed area of all face loops.
 */
double Area(const Mesh& mesh) {
    double sum = 0;
    for (auto face : mesh.Faces()) {
        double local = 0;
        for (auto side : mesh.Halfedges(face)) {
            const auto& a = mesh.GetPosition(mesh.FromVertex(side));
            const auto& b = mesh.GetPosition(mesh.ToVertex(side));
            local += double(a[0]) * b[1] - double(a[1]) * b[0];
        }
        RequireSurface(local > 0, "Inverted triangle");
        sum += local;
    }
    return sum;
}

/**
 * @brief Times only the raw triangulator, retaining the input version for every repeat.
 * @param n Polygon valence or four for the regular grid.
 */
void Measure(unsigned n) {
    auto mesh = std::make_shared<Mesh>();
    if (n == 4) {
        mesh = MakeSample(SampleKind::SHEET, 96, 96, false, 89);
    } else {
        std::vector<Vertex> loop;
        for (unsigned i = 0; i < n; ++i) {
            const auto a = 2 * std::numbers::pi * i / n;
            loop.push_back(mesh->AddVertex(1.5 * std::cos(a), std::sin(a), 0));
        }
        RequireSurface(mesh->AddFace(loop).IsValid(), "Polygon construction failed");
    }

    LabelSurface(*mesh, n);
    const auto            initial = SurfaceState(*mesh);
    const auto            area    = Area(*mesh);
    const auto            faces   = mesh->FacesCount() * (n - 2);
    std::array<double, 7> times;
    std::vector<uint32_t> expected;
    for (unsigned i = 0; i <= times.size(); ++i) {
        auto       work  = mesh->MakeSnapshot();
        const auto start = std::chrono::steady_clock::now();
        Triangulate(*work);
        const auto stop = std::chrono::steady_clock::now();
        RequireSurface(work->FacesCount() == faces && work->IsTriangleMesh(), "Incomplete split");
        RequireSurface(std::abs(Area(*work) - area) < 1e-10, "Area changed");
        CheckTopology(*work, 1, 1);
        RequireSurface(SurfaceState(*mesh) == initial, "Input mutated");
        if (i == 0) {
            expected = SurfaceState(*work);
        } else {
            RequireSurface(SurfaceState(*work) == expected, "Nonrepeatable triangulation");
            times[i - 1] = std::chrono::duration<double, std::micro>(stop - start).count();
        }
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "%u,%zu,%zu,%016llx,%.3f\n",
        n,
        size_t(mesh->FacesCount()),
        size_t(faces),
        static_cast<unsigned long long>(SurfaceDigest(expected)),
        times[times.size() / 2]);
}
}

/**
 * @brief Runs one warmup and seven checked measurements per fixture.
 * @return Zero after every geometry and rollback check passes.
 */
int main() {
    std::puts("valence,faces,triangles,digest,median_us");
    for (unsigned n : {4, 16, 32, 64, 128, 256}) {
        Measure(n);
    }
    return 0;
}
