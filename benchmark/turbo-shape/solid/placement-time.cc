/**
 * @file placement-time.cc
 * @brief Measures the public boundary edit alone on prebuilt boxes.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#endif

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>

namespace {

using Clock = std::chrono::steady_clock;

#ifndef TS_REFERENCE_SMLIB
using namespace XOS::TS::Solid;
#endif

/**
 * @brief Runs one transformation with construction and result checks outside the timer.
 * @param size Source dimensions.
 * @param matrix Affine columns.
 * @param elapsed Accumulated edit duration in nanoseconds.
 * @param signature Sum of the unsigned binary64 coordinate patterns modulo two to the power 64.
 * @return True after validating the transformed box.
 */
bool Measure(
    std::array<double, 3> size,
    double (&matrix)[4][4],
    std::uint64_t& elapsed,
    std::uint64_t& signature) {
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmPrimitiveCreation     make(body->GetInfiniteRegion());
    if (make.CreateBox(size[0], size[1], size[2], SmAxis2Placement()) != SM_SUCCESS) {
        return false;
    }
    const auto start  = Clock::now();
    const auto result = body->Transform(matrix, true);
    const auto finish = Clock::now();
    if (result != SM_SUCCESS || !body->IsManifoldSolid()) {
        return false;
    }
    SmTArray<SmVertex*> vertices;
    body->GetVertices(vertices);
    if (vertices.GetSize() != 8) {
        return false;
    }
    for (const auto* vertex : vertices) {
        const auto p = vertex->GetPoint();
#else
    const auto source = HeldKernel::Hold(Box({size[0], size[1], size[2]}));
    if (!source) {
        return false;
    }
    glm::dmat4 map(1.);
    for (int i = 0; i < 4; ++i) {
        map[i] = {matrix[i][0], matrix[i][1], matrix[i][2], matrix[i][3]};
    }
    const auto start  = Clock::now();
    const auto result = source->Transformed(map);
    const auto finish = Clock::now();
    if (!result || !result->Check() || result->Native().Shell().vertices_.size() != 8) {
        return false;
    }
    for (const auto p : result->Native().Shell().vertices_) {
#endif
        for (const double value : {p.x, p.y, p.z}) {
            signature += std::bit_cast<std::uint64_t>(value);
        }
    }
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(finish - start).count();
    return true;
}
}

/**
 * @brief Measures the five fixture groups in the same interleaved input order.
 * @return Zero after every edit succeeds and the group counts match.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::array<std::uint64_t, 5> times{}, checks{};
    std::array<double, 3>        size;
    unsigned                     count = 0;
    while (std::cin >> size[0] >> size[1] >> size[2]) {
        double matrix[4][4]{};
        matrix[3][3] = 1.;
        for (auto& row : matrix) {
            if (!(std::cin >> row[0] >> row[1] >> row[2])) {
                return 1;
            }
        }
        const auto group = count % times.size();
        if (!Measure(size, matrix, times[group], checks[group])) {
            return 2;
        }
        ++count;
    }
    if (!std::cin.eof() || count != 10240) {
        return 3;
    }
    for (unsigned i = 0; i < times.size(); ++i) {
        std::cout << times[i] << ' ' << checks[i] << '\n';
    }
}
