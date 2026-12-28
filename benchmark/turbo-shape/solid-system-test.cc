/**
 * @file solid-system-test.cc
 * @brief Checks three-, four- and five-equation pivots, signed zeros and the SMLib warning
 * contract.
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
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {
template <std::size_t N>
using Vector = std::array<double, N>;

template <std::size_t N>
using Matrix = std::array<Vector<N>, N>;

/**
 * @brief Generates independent rows, exact degeneracies and near-singular pivot cases.
 * @tparam N Number of simultaneous equations.
 * @param id Sequential case number.
 * @param state Reproducible integer stream.
 * @param a Row vectors to fill.
 * @param rhs Right hand side components.
 */
template <std::size_t N>
void Generate(unsigned id, std::uint32_t& state, Matrix<N>& a, Vector<N>& rhs) {
    const auto value = [&]() {
        state = 1664525u * state + 1013904223u;
        return (int(state >> 8) - 8388608) / 8388608.;
    };
    for (unsigned row = 0; row < N; ++row) {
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
        for (unsigned j = 0; j < N; ++j) {
            a[0][j] *= 1.e-8;
            a[N - 1][j] *= 1.e8;
        }
        break;
    case 3:
        a[1]   = a[0];
        rhs[1] = rhs[0];
        break;
    case 4: a[id % N] = {}; break;
    case 5: rhs = {0., -0., id % 3 ? -0. : rhs[2]}; break;
    case 6:
        a[N - 1]        = {};
        a[N - 1][N - 1] = std::nextafter(1.e-12, id % 3 ? 0. : 1.);
        break;
    case 7:
        a[1] = a[0];
        a[1][N - 1] += std::copysign(1.e-14, rhs[N - 1]);
        break;
    case 8:
        for (unsigned j = 0; j < N; ++j) {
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
 * @tparam N Number of simultaneous equations.
 * @param a Row-major coefficient matrix.
 * @param rhs Right hand side.
 * @param result Solution for success or warning, unchanged on rejection.
 * @return Zero for success, one for a replaced pivot, two on failure.
 */
template <std::size_t N>
unsigned Solve(const Matrix<N>& a, const Vector<N>& rhs, Vector<N>& result) {
#ifdef TS_REFERENCE_SMLIB
    SmMatrix         system(N, N);
    SmTArray<double> values(N, nullptr, N), answer(N, nullptr);
    for (unsigned i = 0; i < N; ++i) {
        for (unsigned j = 0; j < N; ++j) {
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
    for (unsigned i = 0; i < N; ++i) {
        result[i] = answer[i];
    }
    return status == SM_ERR_WARNING;
#else
    if constexpr (N == 5) {
        bool       adjusted = false;
        const auto answer   = XOS::TS::Solid::Detail::SolveRows<Vector<N>, N>(a, rhs, &adjusted);
        if (!answer) {
            return 2;
        }
        result = *answer;
        return adjusted;
    } else {
        using Row        = glm::vec<int(N), double>;
        const auto point = [](const Vector<N>& v) {
            Row row;
            for (unsigned i = 0; i < N; ++i) {
                row[i] = v[i];
            }
            return row;
        };
        bool       adjusted = false;
        const auto answer   = [&] {
            using namespace XOS::TS::Solid::Detail;
            if constexpr (N == 3) {
                return SolveThree({point(a[0]), point(a[1]), point(a[2])}, point(rhs), &adjusted);
            } else {
                return SolveSmall<4>(
                    {point(a[0]), point(a[1]), point(a[2]), point(a[3])}, point(rhs), &adjusted);
            }
        }();
        if (!answer) {
            return 2;
        }
        for (unsigned i = 0; i < N; ++i) {
            result[i] = (*answer)[i];
        }
        return adjusted;
    }
#endif
}

/**
 * @brief Checks status distributions and verifies the normalized residual of regular solves.
 * @tparam N Number of simultaneous equations.
 * @param emit Print one status and the raw solution bits per input.
 * @return Zero if every regular solve and all expected status categories pass.
 */
template <std::size_t N>
int CheckSystems(bool emit) {
    std::array<unsigned, 3> counts{};
    std::uint32_t           state = 219419;
    for (unsigned i = 0; i < 100000; ++i) {
        Matrix<N> a;
        Vector<N> rhs, result{};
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
            for (unsigned j = 0; j < N; ++j) {
                double residual = -rhs[j], scale = std::abs(rhs[j]);
                for (unsigned k = 0; k < N; ++k) {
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

}

/**
 * @brief Exercises three sizes by default or emits a single comparison stream.
 * @param argc Argument count.
 * @param argv Use --emit, --emit-four or --emit-five for the corresponding order.
 * @return Zero if all selected systems pass.
 */
int main(int argc, char** argv) {
    if (argc == 1) {
        return CheckSystems<3>(false) || CheckSystems<4>(false) || CheckSystems<5>(false);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--emit") {
        return CheckSystems<3>(true);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--emit-four") {
        return CheckSystems<4>(true);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--emit-five") {
        return CheckSystems<5>(true);
    }
    return 2;
}
