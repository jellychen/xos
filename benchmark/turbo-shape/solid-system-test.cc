/**
 * @file solid-system-test.cc
 * @brief Checks three-equation pivots, signed zeros and the SMLib warning contract.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmMatrix.h>
#else
#include <solid/nurbs/solve-three.h>
#endif

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {
using Vector = std::array<double, 3>;
using Matrix = std::array<Vector, 3>;

/**
 * @brief Generates independent rows, exact degeneracies and near-singular pivot cases.
 * @param id Sequential case number.
 * @param state Reproducible integer stream.
 * @param a Three row vectors to fill.
 * @param rhs Three right hand side components.
 */
void Generate(unsigned id, std::uint32_t& state, Matrix& a, Vector& rhs) {
    const auto value = [&]() {
        state = 1664525u * state + 1013904223u;
        return (int(state >> 8) - 8388608) / 8388608.;
    };
    for (unsigned row = 0; row < 3; ++row) {
        for (auto& x : a[row]) {
            x = value();
        }
        rhs[row] = value();
    }
    switch (id % 10) {
    case 0: break;
    case 1:
        a[0][0] = 0.;
        a[1][0] = 0.;
        break;
    case 2:
        for (unsigned j = 0; j < 3; ++j) {
            a[0][j] *= 1.e-8;
            a[2][j] *= 1.e8;
        }
        break;
    case 3:
        a[1]   = a[0];
        rhs[1] = rhs[0];
        break;
    case 4: a[id % 3] = {}; break;
    case 5: rhs = {0., -0., id % 3 ? -0. : rhs[2]}; break;
    case 6: a[2] = {0., 0., std::nextafter(1.e-12, id % 3 ? 0. : 1.)}; break;
    case 7:
        a[1] = a[0];
        a[1][2] += std::copysign(1.e-14, rhs[2]);
        break;
    case 8:
        for (unsigned j = 0; j < 3; ++j) {
            a[j][j] += 3.;
        }
        break;
    case 9:
        a[0]    = {1., -1., 0.};
        a[1]    = {-1., 1., a[1][2]};
        a[2][0] = -1.;
        break;
    }
}

/**
 * @brief Solves one system and distinguishes a warning from a rejected input.
 * @param a Row-major coefficient matrix.
 * @param rhs Right hand side.
 * @param result Solution for success or warning, unchanged on rejection.
 * @return Zero for success, one for a replaced pivot, two on failure.
 */
unsigned Solve(const Matrix& a, const Vector& rhs, Vector& result) {
#ifdef TS_REFERENCE_SMLIB
    SmMatrix         system(3, 3);
    SmTArray<double> values(3, nullptr, 3), answer(3, nullptr);
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            system.SetAt(i, j, a[i][j]);
        }
        values.SetAt(i, rhs[i]);
    }
    const auto status = system.SolveLinearSystem(values, answer);
    if (status == SM_ERR) {
        return 2;
    }
    if (status != SM_SUCCESS && status != SM_ERR_WARNING) {
        std::exit(1);
    }
    for (unsigned i = 0; i < 3; ++i) {
        result[i] = answer[i];
    }
    return status == SM_ERR_WARNING;
#else
    const auto point    = [](const Vector& v) { return glm::dvec3(v[0], v[1], v[2]); };
    bool       adjusted = false;
    const auto answer   = XOS::TS::Solid::Detail::SolveThree(
        {point(a[0]), point(a[1]), point(a[2])}, point(rhs), &adjusted);
    if (!answer) {
        return 2;
    }
    result = {answer->x, answer->y, answer->z};
    return adjusted;
#endif
}

}

/**
 * @brief Checks status distributions and verifies the normalized residual of regular solves.
 * @param argc Argument count.
 * @param argv Optional --emit requests raw solution bits.
 * @return Zero if every regular solve and all expected status categories pass.
 */
int main(int argc, char** argv) {
    const bool              emit = argc == 2 && std::string_view(argv[1]) == "--emit";
    std::array<unsigned, 3> counts{};
    std::uint32_t           state = 219419;
    for (unsigned i = 0; i < 100000; ++i) {
        Matrix a;
        Vector rhs, result{};
        Generate(i, state, a, rhs);
        const auto status = Solve(a, rhs, result);
        ++counts[status];
        if (emit) {
            std::cout << status;
            for (double x : result) {
                std::cout << ' ' << std::bit_cast<std::uint64_t>(x);
            }
            std::cout << '\n';
        }
        if (status == 0) {
            for (unsigned j = 0; j < 3; ++j) {
                double residual = -rhs[j], scale = std::abs(rhs[j]);
                for (unsigned k = 0; k < 3; ++k) {
                    const double term = a[j][k] * result[k];
                    residual += term;
                    scale += std::abs(term);
                }
                if (!(std::abs(residual) <= 1.e-12 * scale)) {
                    std::cerr << "residual " << i << ' ' << j << ' ' << residual << ' ' << scale
                              << '\n';
                    return 1;
                }
            }
        }
    }
    if (!emit) {
        std::cout << counts[0] << " solved, " << counts[1] << " warnings, " << counts[2]
                  << " rejected\n";
    }
    return counts == std::array<unsigned, 3>{63334, 20000, 16666} ? 0 : 1;
}
