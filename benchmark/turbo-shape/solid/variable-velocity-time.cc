/**
 * @file variable-velocity-time.cc
 * @brief Times one-vector drops on identical input, excluding parsing and comparison.
 */

#include "solid/query/drop-jet.h"

#include <StdAfx.h>
#include <SmSurface.h>

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using Input = std::array<glm::dvec3, 3>;
using Rate  = std::optional<glm::dvec2>;

/**
 * @brief Calls the fixed reference exactly once per vector.
 * @param input U tangent, V tangent and spatial velocity.
 * @return Native velocity or no value on native rejection.
 */
Rate Native(const Input& input) {
    const auto vector  = [](const auto& p) { return SmVector3d(p.x, p.y, p.z); };
    const auto tangent = vector(input[2]);
    SmVector2d rate;
    if (smsurf_DropVectors(vector(input[0]), vector(input[1]), 1, &tangent, &rate) != SM_SUCCESS) {
        return {};
    }
    return glm::dvec2(rate.x, rate.y);
}

/**
 * @brief Repeats an in-memory batch without allocating per vector.
 * @param input Original evaluation order.
 * @param output Reused comparison buffer.
 * @param solve Projection function.
 * @return Elapsed nanoseconds per input.
 */
double Time(const std::vector<Input>& input, std::vector<Rate>& output, const auto& solve) {
    constexpr unsigned kRepeats = 16;
    const auto         start    = std::chrono::steady_clock::now();
    for (unsigned pass = 0; pass < kRepeats; ++pass) {
        for (std::size_t j = 0; j < input.size(); ++j) {
            output[j] = solve(input[j]);
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::nano>(elapsed).count() / (kRepeats * input.size());
}

}

/**
 * @brief Alternates execution order and verifies every output after each round.
 * @return Zero only when both solvers agree bit for bit.
 */
int main() {
    SmContext context;
    std::cin.tie(nullptr);
    std::vector<Input> data;
    Input              row;
    while (std::cin >> row[0].x >> row[0].y >> row[0].z) {
        for (int j = 1; j < 3; ++j) {
            if (!(std::cin >> row[j].x >> row[j].y >> row[j].z)) {
                return 1;
            }
        }
        data.push_back(row);
    }
    if (!std::cin.eof() || data.empty()) {
        return 1;
    }
    const auto solve = [](const Input& sample) {
        return XOS::TS::Solid::Detail::DropJet::Velocity(sample[0], sample[1], sample[2]);
    };
    std::vector<Rate> reference(data.size()), local(data.size());
    std::cout << "round,count,native_ns,local_ns\n";
    for (unsigned i = 0; i <= 10; ++i) {
        double a, b;
        if (i % 2) {
            a = Time(data, reference, Native);
            b = Time(data, local, solve);
        } else {
            b = Time(data, local, solve);
            a = Time(data, reference, Native);
        }
        for (std::size_t j = 0; j < data.size(); ++j) {
            if (reference[j].has_value() != local[j].has_value()) {
                return 1;
            }
            if (local[j]) {
                for (int axis = 0; axis < 2; ++axis) {
                    if (std::bit_cast<std::uint64_t>((*local[j])[axis]) !=
                        std::bit_cast<std::uint64_t>((*reference[j])[axis])) {
                        return 1;
                    }
                }
            }
        }
        if (i) {
            std::cout << i << ',' << data.size() << ',' << a << ',' << b << '\n';
        }
    }
}
