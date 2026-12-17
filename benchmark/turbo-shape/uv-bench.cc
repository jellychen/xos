/**
 * @file uv-bench.cc
 * @brief Times full geometry submission, chart creation, unwrap and publication on a regular grid.
 */

#include <unfold/uv.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using XOS::TS::UV;

/**
 * @brief Measures UV throughput on deterministic inputs.
 * @param argc Argc.
 * @param argv Argv.
 * @return Zero on success and a nonzero status on failure.
 */
int main(int argc, char** argv) {
    const int n      = argc > 1 ? std::atoi(argv[1]) : 24;
    const int trials = argc > 2 ? std::atoi(argv[2]) : 7;
    const int mode   = argc > 3 ? std::atoi(argv[3]) : 1;
    if (n < 1 || n > 1024 || trials < 1) {
        return 1;
    }
    std::vector<std::array<float, 3>> points;
    const unsigned                    stride = n + 1;
    for (int y = 0; y <= n; ++y) {
        for (int x = 0; x <= n; ++x) {
            const double u = double(x) / n, v = double(y) / n;
            const double z = mode == 0 ? 0 : 0.1 * std::sin(4 * u) * std::cos(3 * v);
            points.push_back({float(u), float(v), float(z)});
        }
    }
    std::vector<std::array<float, 2>> output(6 * n * n);
    std::vector<double>               times;
    for (int trial = 0; trial <= trials; ++trial) {
        std::fill(output.begin(), output.end(), std::array<float, 2>{});
        const auto begin = std::chrono::steady_clock::now();
        UV         solver;
        solver.GeoBegin();
        unsigned count    = 0;
        auto     triangle = [&](unsigned a, unsigned b, unsigned c) {
            const unsigned ids[] = {a, b, c};
            const float*   xyz[] = {points[a].data(), points[b].data(), points[c].data()};
            float*         uv[]  = {
                output[count * 3].data(),
                output[count * 3 + 1].data(),
                output[count * 3 + 2].data()};
            solver.GeoAddFace(count++, 3, ids, xyz, uv);
        };
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const unsigned i = y * stride + x;
                triangle(i, i + 1, i + stride + 1);
                triangle(i, i + stride + 1, i + stride);
                if (mode == 2 && x == n / 2) {
                    unsigned edge[] = {i, i + stride};
                    solver.GeoSetSeam(edge);
                }
            }
        }
        solver.GeoEnd(true, true);
        solver.Solve(true, true, true, true);
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin)
                .count();
        if (trial) {
            times.push_back(ms);
        }
    }
    std::sort(times.begin(), times.end());
    double area    = 0;
    size_t flipped = 0;
    for (size_t i = 0; i < output.size(); i += 3) {
        auto   a = output[i], b = output[i + 1], c = output[i + 2];
        double det = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        area += det * 0.5;
        if (!(det > 0)) {
            ++flipped;
        }
    }
    std::printf("%d %d %.4f %.9f %zu\n", n, mode, times[times.size() / 2], area, flipped);
    if (argc > 4) {
        auto* stream = std::fopen(argv[4], "wb");
        if (!stream) {
            return 2;
        }
        std::fwrite(output.data(), sizeof(output[0]), output.size(), stream);
        std::fclose(stream);
    }

    return flipped > 0;
}
