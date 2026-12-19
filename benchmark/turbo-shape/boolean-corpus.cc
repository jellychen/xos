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

/**
 * @brief Places a tip or an edge strictly inside a box face, with no matching box vertex.
 * @param edge True for a tangent ridge and false for a single tip.
 * @param outer True for an external contact and false for an internal tangent cavity.
 * @return True when only representable boundaries are emitted, in either operand order.
 */
bool CheckInteriorContact(bool edge, bool outer) {
    auto              box   = Box(glm::vec3(0), glm::vec3(1));
    const float       depth = outer ? 2.f : .5f;
    CsgPolygonBuilder builder;
    builder.AddVertex(.5f, .5f, 1);
    builder.AddVertex(.25f, .25f, edge ? 1 : depth);
    builder.AddVertex(.75f, .25f, depth);
    builder.AddVertex(.5f, .75f, depth);
    const auto face = [&](int i, int j, int k) {
        if (outer) {
            builder.AddFace(i, j, k);
        } else {
            builder.AddFace(k, j, i);
        }
    };
    face(1, 2, 3);
    face(0, 2, 1);
    face(0, 3, 2);
    face(0, 1, 3);
    auto         tip    = builder.Build();
    const double volume = (edge ? 1. / 32 : 1. / 24) * std::abs(depth - 1);
    for (bool swap : {false, true}) {
        const auto& a = swap ? tip : box;
        const auto& b = swap ? box : tip;
        for (auto op :
             {Boolean::UNION,
              Boolean::INTERSECTION,
              Boolean::A_NOT_B,
              Boolean::B_NOT_A,
              Boolean::XOR}) {
            const bool              difference = op == (swap ? Boolean::B_NOT_A : Boolean::A_NOT_B);
            const bool              pinched = outer ? (op == Boolean::UNION || op == Boolean::XOR)
                                                    : (difference || op == Boolean::XOR);
            CsgPolygon              single;
            std::vector<CsgPolygon> parts;
            if (Compute(a.get(), b.get(), &single, op) == pinched ||
                ComputeParts(*a, *b, parts, op) == (pinched && !outer)) {
                return false;
            }
            if (pinched && !outer) {
                continue;
            }
            const double common   = outer ? 0 : volume;
            const auto   expected = op == Boolean::UNION ? 1 + volume - common
                                    : op == Boolean::XOR ? 1 + volume - 2 * common
                                    : op == Boolean::INTERSECTION
                                        ? common
                                        : (difference ? 1 : volume) - common;
            Measure      sum;
            sum.Accumulate(parts);
            if (parts.size() != (pinched        ? 2u
                                 : expected > 0 ? 1u
                                                : 0u) ||
                !CheckParts(parts) || std::abs(sum.volume_ - expected) > 1e-10) {
                return false;
            }
        }
    }
    return true;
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
    for (bool edge : {false, true}) {
        for (bool outer : {false, true}) {
            if (!CheckInteriorContact(edge, outer)) {
                std::fprintf(stderr, "Face tangency failed, edge=%d, outer=%d\n", edge, outer);
                return EXIT_FAILURE;
            }
        }
    }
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
            std::vector<CsgPolygon> parts;
            Measure                 result;
            const bool              ok = Solve(a, b, op, parts);
            if (ok) {
                result.Accumulate(parts);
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
            if (ok && !CheckParts(parts)) {
                std::fprintf(stderr, "Surface conversion failed at %zu op %d\n", i, int(op));
                ++failures;
            }
            failures += !ok || edges != 0 || fans != 0 || result.repeated_ != 0 ||
                        !std::isfinite(result.volume_);
        }
    }

    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
