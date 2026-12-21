/**
 * @file smlib-band.cc
 * @brief Compares the upstream band LU with the SolidCore input and pivot checks.
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string_view>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmTol.h>

namespace {

/**
 * @brief Applies the same scaling and positive pivot contract around NVIDIA's original routines.
 * @param rows Packed matrix with the main diagonal at band.
 * @param rhs Sample values.
 * @param band Half bandwidth.
 * @param tolerance Positive relative pivot threshold.
 * @return Solution or an empty result on failure.
 */
std::optional<std::vector<double>> Solve(
    const std::vector<double>& rows,
    const std::vector<double>& rhs,
    unsigned                   band,
    double                     tolerance) {
    const auto     n     = rhs.size();
    const unsigned width = 2 * band + 1;
    double         peak  = 0.;
    for (auto i = band; i < rows.size(); i += width) {
        peak = std::max(peak, std::abs(rows[i]));
    }
    if (n == 0 || !(peak > 0. && tolerance > 0.)) {
        return {};
    }
    const double scale = 1.e-9 / tolerance / peak;
    if (!(scale > 0. && std::isfinite(scale))) {
        return {};
    }
    std::vector<double> a;
    a.reserve(rows.size());
    for (double x : rows) {
        if (!std::isfinite(x)) {
            return {};
        }
        a.push_back(x * scale);
    }
    std::vector<double*> pointers(n);
    for (std::size_t i = 0; i < n; ++i) {
        pointers[i] = a.data() + width * i;
    }
    NL_RMATRIX matrix{};
    N_CreateRealMatrix(&matrix, n - 1, n - 1, pointers.data(), NL_MT_BANDED, width);
    if (N_RealMatrixLuDecompose(&matrix)) {
        return {};
    }
    for (auto row : pointers) {
        if (!(row[band] >= 1.e-9)) {
            return {};
        }
    }
    std::vector<double> samples;
    samples.reserve(n);
    for (double y : rhs) {
        if (!std::isfinite(y)) {
            return {};
        }
        samples.push_back(y * scale);
    }
    std::vector<double> solution(n);
    if (N_RealMatrixRightForBack(&matrix, samples.data(), solution.data())) {
        return {};
    }
    for (auto x : solution) {
        if (!std::isfinite(x)) {
            return {};
        }
    }
    return solution;
}

}

/**
 * @brief Replays only the banded subset of the affine numeric stream.
 * @param argc Argument count.
 * @param argv Optional timing or model tolerance switch.
 * @return Nonzero on invalid input.
 */
int main(int argc, char** argv) {
    const bool  timing = argc == 2 && std::string_view(argv[1]) == "--affine-time";
    std::size_t id;
    std::cout << std::setprecision(17);
    if (argc == 2 && std::string_view(argv[1]) == "--zone") {
        double size;
        while (std::cin >> size) {
            std::cout << SmTol::SizeEstimateToZoneTol3d(size).val << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    while (std::cin >> id) {
        unsigned kind, size, band;
        double   tolerance;
        if (!(std::cin >> kind >> size >> band >> tolerance) || kind != 2 || size > 65536 ||
            band > 256) {
            return 1;
        }
        std::vector<double> rows(size * (2 * band + 1)), rhs(size);
        for (auto& x : rows) {
            std::cin >> x;
        }
        for (auto& x : rhs) {
            std::cin >> x;
        }
        if (!std::cin) {
            return 1;
        }
        const auto start  = std::chrono::steady_clock::now();
        auto       result = Solve(rows, rhs, band, tolerance);
        if (timing) {
            for (int i = 1; i < 16; ++i) {
                result = Solve(rows, rhs, band, tolerance);
            }
        }
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start);
        std::cout << id << ' ' << (timing ? ns.count() : 0) << " 0";
        if (result) {
            for (double x : *result) {
                std::cout << ' ' << x;
            }
        } else {
            std::cout << " x";
        }
        std::cout << '\n';
    }
    return 0;
}
