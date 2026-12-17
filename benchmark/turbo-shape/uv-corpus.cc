/**
 * @file uv-corpus.cc
 * @brief Runs the same 1,000 surface inputs against one UV implementation per executable.
 */

#include "uv-heavy.h"
#include <unfold/uv.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

using XOS::TS::UV;

namespace {
using namespace XOS::TS::Test;
using Pair = std::array<float, 2>;

/**
 * @brief Submits a fresh geometry stream, including explicit cuts, and solves all islands.
 * @param mesh Immutable mesh.
 * @param sample Selects aspect ratio, hole filling, angle optimization and scaling.
 * @param output Caller-owned corner buffers.
 * @return Measured wall time in microseconds including topology and coordinate publication.
 */
double Run(const Shape& mesh, unsigned sample, std::vector<Pair>& output) {
    std::fill(output.begin(), output.end(), Pair{});
    const auto begin = std::chrono::steady_clock::now();
    UV         solver;
    solver.GeoBegin(sample % 11 == 0 ? 1.25f : 1.f);
    unsigned face = 0;
    for (const auto& tri : mesh.triangles_) {
        const float* positions[3];
        float*       uv[3];
        for (int i = 0; i < 3; ++i) {
            positions[i] = mesh.points_[tri[i]].data();
            uv[i]        = output[3 * face + i].data();
        }
        solver.GeoAddFace(face++, 3, tri.data(), positions, uv);
    }

    for (auto edge : mesh.seams_) {
        solver.GeoSetSeam(edge.data());
    }
    solver.GeoEnd(sample % 3 != 0, true);
    solver.Solve(sample % 5 != 0, sample % 7 != 0, sample % 4 != 0, true);
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin)
        .count();
}
}

/**
 * @brief Writes a binary stream of per-corner pairs and timing rows for differential tests.
 * @param argc Number of process arguments.
 * @param argv Optional binary output path, trial count, first ID, case count and resolution.
 * @details A resolution of zero selects the hundred high-complexity topology cases.
 * @return Nonzero on invalid arguments, non-finite coordinates or a failed write.
 */
int main(int argc, char** argv) {
    std::ofstream file;
    if (argc > 1) {
        file.open(argv[1], std::ios::binary);
        if (!file) {
            return 2;
        }
    }
    const int trials     = argc > 2 ? std::atoi(argv[2]) : 1;
    const int first      = argc > 3 ? std::atoi(argv[3]) : 0;
    const int count      = argc > 4 ? std::atoi(argv[4]) : 1000;
    const int resolution = argc > 5 ? std::atoi(argv[5]) : 1;
    if (trials < 1 || trials > 1000 || first < 0 || first > 1000000 || count < 1 ||
        count > 1000000 || resolution < 0 || resolution > 32 ||
        (resolution == 0 && first + count > 100)) {
        return 1;
    }
    std::puts("id,family,vertices,triangles,median_us,flips,collapsed,area");
    for (int id = first; id < first + count; ++id) {
        const auto          kind   = (id / 50) % kFamilies.size();
        const unsigned      sample = id % 50 + 50 * (id / 1000);
        const bool          heavy  = resolution == 0;
        const Shape         mesh   = heavy ? GenerateHeavy(id) : Generate(kind, sample, resolution);
        const char*         family = heavy ? kHeavyFamilies[id / 10] : kFamilies[kind];
        std::vector<Pair>   output(3 * mesh.triangles_.size());
        std::vector<double> times;
        for (int i = 0; i < trials; ++i) {
            times.push_back(Run(mesh, heavy ? 1 : sample, output));
        }
        std::sort(times.begin(), times.end());
        int    flips = 0, collapsed = 0;
        double area = 0;
        for (size_t i = 0; i < output.size(); i += 3) {
            const auto   a = output[i], b = output[i + 1], c = output[i + 2];
            const double det =
                double(b[0] - a[0]) * (c[1] - a[1]) - double(b[1] - a[1]) * (c[0] - a[0]);
            if (!std::isfinite(det)) {
                return 3;
            }
            flips += det < 0;
            collapsed += det == 0;
            area += std::abs(det) * .5;
        }
        if (file.is_open()) {
            file.write(reinterpret_cast<const char*>(output.data()), sizeof(Pair) * output.size());
            if (!file) {
                return 2;
            }
        }
        std::printf(
            "%d,%s,%zu,%zu,%.3f,%d,%d,%.10f\n",
            id,
            family,
            mesh.points_.size(),
            mesh.triangles_.size(),
            times[trials / 2],
            flips,
            collapsed,
            area);
    }
}
