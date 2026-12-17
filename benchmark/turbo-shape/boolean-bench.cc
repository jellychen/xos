/**
 * @file boolean-bench.cc
 * @brief Measures repeated solves on immutable operands with output validation outside timing.
 */

#include "solid-fixtures.h"

#include <chrono>
#include <cstdio>

using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Measures boolean throughput on deterministic inputs.
 * @param argc Argc.
 * @param argv Argv.
 * @return Zero on success and a nonzero status on failure.
 */
int main(int argc, char** argv) {
    const int size        = argc > 1 ? std::stoi(argv[1]) : 32;
    const int repetitions = argc > 2 ? std::stoi(argv[2]) : 5;
    auto      a           = size ? Sphere(size, {0, 0, 0}) : Box({0, 0, 0}, {1, 1, 1});
    auto      b =
        size ? Sphere(size, {0.763f, 0.145f, 0.221f}) : Box({0.2f, 0.3f, 0.4f}, {1.2f, 1.3f, 1.4f});
    for (auto op :
         {Boolean::UNION,
          Boolean::INTERSECTION,
          Boolean::A_NOT_B,
          Boolean::B_NOT_A,
          Boolean::XOR}) {
        CsgPolygon result;
        if (!Compute(a.get(), b.get(), &result, op)) {
            return 1;
        }
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < repetitions; ++i) {
            if (!Compute(a.get(), b.get(), &result, op)) {
                return 2;
            }
        }
        auto us =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
                .count();
        Measure measure;
        result.LoopAsMeshSoup(&measure);
        std::printf(
            "%d %d %.3f %.9f %zu %zu\n",
            size,
            int(op),
            us / repetitions,
            measure.volume_,
            measure.Unpaired(),
            measure.points_.size());
    }
}
