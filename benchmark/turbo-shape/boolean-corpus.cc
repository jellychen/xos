/**
 * @file boolean-corpus.cc
 * @brief Generates reproducible solid pairs for cross-implementation boundary comparisons.
 */

#include "solid-fixtures.h"
#include "check-surface.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Constructs a pair independently of iteration order and previously computed outputs.
 * @param index Stable case index. The final digit selects the geometry family.
 * @return Independent input shells for five set operations.
 */
std::pair<Solid, Solid> MakePair(unsigned index) {
    std::mt19937    engine(81379u + index);
    const auto      unit   = [&] { return static_cast<float>(engine() >> 8) * 0x1p-24f; };
    const auto      offset = [&] { return unit() * 1.8f - 0.9f; };
    const glm::vec3 center{offset(), offset(), offset()};
    auto            cube = Box({-1, -1, -1}, {1, 1, 1});
    const auto      d    = 0.1f + unit() * 0.65f;
    switch (index % 10) {
    case 0: return {cube, Box(center - glm::vec3(d), center + glm::vec3(d))};
    case 1: return {cube, Box({-d, -d, -2}, {d, d, 2})};
    case 2: return {cube, Box({1, -d, -d}, {2, d, d})};
    case 3: return {cube, Box({1, 1, -d}, {2, 2, d})};
    case 4: return {cube, Box({1, 1, 1}, {1 + d, 1 + d, 1 + d})};
    case 5: return {cube, Box({-d, -1, -1}, {2, d, 1})};
    case 6: {
        auto       oblique     = Box({-1, -1, -1}, {1, 1, 1});
        const auto translation = glm::translate(glm::mat4(1), center);
        oblique->SetTransform(
            glm::rotate(translation, unit() * 3.f, glm::normalize(center + glm::vec3(0.3f))));
        return {cube, oblique};
    }
    case 7:  return {Sphere(12, {0, 0, 0}), Sphere(12, center)};
    case 8:  return {cube, Sphere(16, center)};
    default: {
        auto cutter = Box({-d, -d, -3}, {d, d, 3});
        cutter->SetTransform(glm::rotate(glm::mat4(1), unit() * 0.6f, glm::vec3(0, 1, 0)));
        return {cube, cutter};
    }
    }
}

}

/**
 * @brief Prints volume, vertex and face counts and three independent topology checks.
 * @param argc Number of command-line arguments.
 * @param argv Optional starting index and count.
 * @return Zero when all operations produce closed manifold boundaries.
 */
int main(int argc, char** argv) {
    using namespace XOS::TS;
    using namespace XOS::TS::Test;
    const auto start    = argc > 1 ? std::stoul(argv[1]) : 0;
    const auto count    = argc > 2 ? std::stoul(argv[2]) : 1000;
    unsigned   failures = 0;
    std::puts("id,op,computed,volume,vertices,faces,invalid_edges,broken_fans,repeated");
    for (size_t i = start; i < start + count; ++i) {
        auto [a, b] = MakePair(i);
        for (auto op :
             {Boolean::UNION,
              Boolean::INTERSECTION,
              Boolean::A_NOT_B,
              Boolean::B_NOT_A,
              Boolean::XOR}) {
            CsgPolygon output;
            Measure    result;
            const bool ok = Compute(a.get(), b.get(), &output, op);
            if (ok) {
                output.LoopAsMeshSoup(&result);
            }
            const auto edges = result.Unpaired(), fans = result.BrokenFans();
            std::printf(
                "%zu,%d,%d,%.13g,%zu,%zu,%zu,%zu,%zu\n",
                i,
                int(op),
                int(ok),
                result.volume_,
                result.points_.size(),
                result.faces_,
                edges,
                fans,
                result.repeated_);
            if (ok && !CheckSurface(output, result)) {
                std::fprintf(stderr, "Surface conversion failed at %zu op %d\n", i, int(op));
                ++failures;
            }
            failures += !ok || edges != 0 || fans != 0 || result.repeated_ != 0 ||
                        !std::isfinite(result.volume_);
        }
    }

    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
