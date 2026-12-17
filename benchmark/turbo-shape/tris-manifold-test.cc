/**
 * @file tris-manifold-test.cc
 * @brief Checks triangle-to-source identity, directed edge counts and connected vertex links.
 */

#include <tris/manifold.h>
#include <tris/tris-builder.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <unordered_set>

namespace {

using namespace XOS::TS;
using Face = std::array<uint32_t, 3>;

/**
 * @brief Keeps release builds as strict as debug builds.
 * @param valid Expected property.
 * @param reason Invariant used for diagnostics.
 * @throws std::runtime_error On the first failed invariant.
 */
void Require(bool valid, const char* reason) {
    if (!valid) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Embeds an indexed complex on a parabola to rule out accidental collinearity.
 * @param count Number of available source points.
 * @param faces Input triangle order.
 * @return Indexed mesh.
 */
std::shared_ptr<Tris> Make(unsigned count, const std::vector<Face>& faces) {
    TrisBuilder builder;
    for (unsigned i = 0; i < count; ++i) {
        builder.AddVertex(i, float(i) * i, i % 2 ? -.0f : float(i % 5));
    }
    for (const auto& t : faces) {
        builder.AddFace(t[0], t[1], t[2]);
    }
    return builder.Commit();
}

/**
 * @brief Checks every source corner by index and float bits, including signed zero.
 * @param input Original model.
 * @param result Recovered fan topology.
 * @param source Source index per result vertex.
 */
void Verify(const Tris& input, const Tris& result, const std::vector<uint32_t>& source) {
    Require(
        result.IndicesCount() == input.IndicesCount() && source.size() == result.VerticesCount(),
        "Lost triangles or provenance");
    for (size_t i = 0; i < result.IndicesCount(); ++i) {
        const auto u = input.Indices()[i], v = result.Indices()[i];
        Require(source.at(v) == u, "A corner changed its source vertex");
        for (int axis = 0; axis < 3; ++axis) {
            Require(
                std::bit_cast<uint32_t>(input.Vertices()[u][axis]) ==
                    std::bit_cast<uint32_t>(result.Vertices()[v][axis]),
                "Coordinate changed");
        }
    }
    const auto soup = result.ToSoup();
    Require(
        result.IsManifold() && soup && soup->Check() && soup->IsManifoldSurface(),
        "Independent fan audit failed");
}

/**
 * @brief Covers pinches, overloaded edges, implicit stitches, orientation and failure atomicity.
 */
void Cases() {
    const auto bow = Make(
        5,
        {
            {0, 1, 2},
            {0, 3, 4}
    });
    const auto bad = TrisManifold::Inspect(*bow);
    Require(
        !bad.IsManifold() && bad.non_manifold_vertices_ == std::vector<uint32_t>{0} &&
            bad.non_manifold_edges_.empty(),
        "Vertex pinch missed");
    std::vector<uint32_t> source;
    const auto            repaired = TrisManifold::Split(*bow, &source);
    Require(
        repaired && repaired->VerticesCount() == 6 && !repaired->IsManifold(true),
        "Wrong boundary fan count");
    Verify(*bow, *repaired, source);
    const auto saved = source;
    Require(
        !TrisManifold::Split(*bow, &source, true) && source == saved,
        "Closed policy changed output");
    const auto fan = Make(
        7,
        {
            {0, 1, 3},
            {0, 3, 2},
            {0, 4, 3},
            {0, 3, 5},
            {0, 3, 6}
    });
    Require(
        TrisManifold::Inspect(*fan).non_manifold_edges_ ==
            std::vector<std::array<uint32_t, 2>>{
                {0, 3}
    },
        "Wrong overloaded edge");
    Require(fan->FixManifoldAndToSoup() != nullptr, "Public repair failed");
    const auto pair = Make(
        6,
        {
            {0, 2, 1},
            {0, 1, 3},
            {1, 2, 3},
            {2, 0, 3},
            {0, 4, 1},
            {0, 1, 5},
            {1, 4, 5},
            {4, 0, 5}
    });
    const auto split = TrisManifold::Split(*pair, &source, true);
    Require(
        split && split->VerticesCount() == 8 && split->IsManifold(true),
        "Two closed shells sharing an edge did not separate");
    Verify(*pair, *split, source);
    const auto same = Make(
        4,
        {
            {0, 1, 2},
            {0, 1, 3}
    });
    Require(
        !same->IsManifold() && TrisManifold::Split(*same)->VerticesCount() == 6, "Winding changed");
    const auto invalid = Make(
        3,
        {
            {0, 1, 9}
    });
    Require(
        !invalid->IsManifold() && !TrisManifold::Split(*invalid), "Out-of-range triangle accepted");
    Require(
        !TrisManifold::Split(Tris(4, 5)) && !TrisManifold::Split(Tris(3, 3)) &&
            !Tris().IsManifold(),
        "Malformed input accepted");
    for (float z : {0.f, std::numeric_limits<float>::infinity()}) {
        TrisBuilder builder;
        builder.AddVertex(0, 0, 0);
        builder.AddVertex(1, 0, 0);
        builder.AddVertex(2, 0, z);
        Require(!TrisManifold::Split(*builder.Commit()), "Invalid implicit triple accepted");
    }
    auto isolated = Make(
        4,
        {
            {0, 1, 2}
    });
    Require(
        !isolated->IsManifold() && TrisManifold::Split(*isolated)->VerticesCount() == 3,
        "Unused vertex retained");
}

/**
 * @brief Generates repeatable triangle complexes ranging from disks to intersecting fans.
 * @param seed Test case identifier.
 * @return Nondegenerate triangle rows with no repeated facets.
 */
std::shared_ptr<Tris> Random(unsigned seed) {
    std::minstd_rand             random(seed + 11);
    const unsigned               n     = 6 + random() % 26;
    const unsigned               count = 2 + random() % std::min(2 * n, (n - 1) * (n - 2) / 2 - 1);
    std::vector<Face>            faces;
    std::unordered_set<uint32_t> seen;
    while (faces.size() < count) {
        Face f{uint32_t(random() % n), uint32_t(random() % n), uint32_t(random() % n)};
        if (seed % 4 == 0) {
            f[0] = 0;
        }
        auto key = f;
        std::sort(key.begin(), key.end());
        if (key[0] == key[1] || key[1] == key[2] ||
            !seen.insert(key[0] * 1024 + key[1] * 32 + key[2]).second) {
            continue;
        }
        faces.push_back(f);
    }
    return Make(n, faces);
}

/**
 * @brief Runs a grid exceeding one million triangles with a single disjoint fan.
 */
void Large() {
    constexpr unsigned kWidth = 720;
    TrisBuilder        builder;
    for (unsigned y = 0; y <= kWidth; ++y) {
        for (unsigned x = 0; x <= kWidth; ++x) {
            builder.AddVertex(x, y, std::sin(x * .1) * std::cos(y * .1));
        }
    }
    for (unsigned y = 0; y < kWidth; ++y) {
        for (unsigned x = 0; x < kWidth; ++x) {
            const unsigned a = y * (kWidth + 1) + x, b = a + kWidth + 1;
            builder.AddFace(a, a + 1, b + 1);
            builder.AddFace(a, b + 1, b);
        }
    }
    const auto v = (kWidth + 1) * (kWidth + 1);
    builder.AddVertex(-1, 0, 1);
    builder.AddVertex(0, -1, 1);
    builder.AddFace(0, v, v + 1);
    const auto input = builder.Commit();
    using Clock      = std::chrono::steady_clock;
    const auto begin = Clock::now();
    Require(!input->IsManifold(), "Large pinch undetected");
    const auto            mid = Clock::now();
    std::vector<uint32_t> source;
    const auto            result = TrisManifold::Split(*input, &source);
    const auto            end    = Clock::now();
    Require(result && result->VerticesCount() == v + 3, "Large fan count mismatch");
    Verify(*input, *result, source);
    std::printf(
        "large_faces=%zu check_ms=%.3f split_ms=%.3f\n",
        input->IndicesCount() / 3,
        std::chrono::duration<double, std::milli>(mid - begin).count(),
        std::chrono::duration<double, std::milli>(end - mid).count());
}

}

/**
 * @brief Tests every supplied case and optionally emits independent reference input and results.
 * @param argc Argument count.
 * @param argv Optional case count, then paths for reference inputs and actual partitions.
 * @return Zero when every output passed all checks.
 */
int main(int argc, char** argv) {
    Cases();
    const unsigned count = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 4096;
    std::ofstream  inputs, outputs;
    if (argc > 3) {
        inputs.open(argv[2]);
        outputs.open(argv[3]);
        Require(inputs && outputs, "Cannot open comparison output");
    }
    size_t corners = 0;
    for (unsigned seed = 0; seed < count; ++seed) {
        const auto input    = Random(seed);
        const auto original = input->Indices();
        const auto before   = TrisManifold::Inspect(*input);
        Require(before.IsManifold() == input->IsManifold(), "Query and full report differ");
        std::vector<uint32_t> source;
        using Clock       = std::chrono::steady_clock;
        const auto start  = Clock::now();
        const auto result = TrisManifold::Split(*input, &source);
        const auto elapsed =
            std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        Require(result && original == input->Indices(), "Lost or changed the source");
        Verify(*input, *result, source);
        corners += original.size();
        if (argc > 3) {
            inputs << original.size() / 3;
            outputs << 1 << " " << source.size() << " " << elapsed;
            for (size_t i = 0; i < original.size(); ++i) {
                inputs << " " << original[i];
                outputs << " " << result->Indices()[i];
            }
            inputs << "\n";
            outputs << "\n";
        }
    }
    std::printf("tris_cases=%u corners=%zu\n", count, corners);
    Large();
    return 0;
}
