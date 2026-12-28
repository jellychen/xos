/**
 * @file decompose.cc
 * @brief Check factor conventions and reconstruction using Warp CPU fixtures.
 */

#include "decompose.h"
#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/tile-factor.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Identify the matrix and factor columns in each small reference row.
 */
struct Probe {
    /**
     * @brief Operation name.
     */
    std::string_view name_;

    /**
     * @brief Matrix dimension.
     */
    unsigned side_;

    /**
     * @brief First input column.
     */
    unsigned input_;

    /**
     * @brief First result column.
     */
    unsigned result_;

    /**
     * @brief Number of result elements.
     */
    unsigned width_;
};

/**
 * @brief Column layout produced by decompose-reference.py.
 */
constexpr Probe kSmall[] = {
    {"svd2", 2,  0, 22, 10},
    {"svd3", 3,  4, 32, 21},
    { "qr3", 3,  4, 53, 18},
    {"eig3", 3, 13, 71, 12}
};

/**
 * @brief Read an exact rectangular table of reference samples.
 * @tparam Rows Sample count.
 * @tparam Width Entries per sample.
 * @param path Reference file.
 * @return Row-major sample data.
 * @throws std::runtime_error For missing or excess values.
 */
template <unsigned Rows, unsigned Width>
auto Samples(const char* path) {
    std::array<std::array<float, Width>, Rows> samples{};
    std::ifstream                              file(path);
    for (auto& sample : samples) {
        for (auto& x : sample) {
            if (!(file >> x)) {
                throw std::runtime_error(std::string("Missing values in ") + path);
            }
        }
    }
    std::string extra;
    if (file >> extra) {
        throw std::runtime_error(std::string("Extra values in ") + path);
    }
    return samples;
}

/**
 * @brief Require a finite result and a bounded absolute error.
 * @param name Test label.
 * @param index Sample or component index.
 * @param actual Measured value.
 * @param expected Reference.
 * @param tolerance Maximum allowed absolute difference.
 * @throws std::runtime_error For an inconsistent result.
 */
void Check(
    std::string_view name,
    unsigned         index,
    double           actual,
    double           expected,
    double           tolerance) {
    if (!(std::abs(actual - expected) <= tolerance)) {
        throw std::runtime_error(
            std::string(name) + " mismatch at " + std::to_string(index) + " got " +
            std::to_string(actual) + " expected " + std::to_string(expected));
    }
}

/**
 * @brief Check orthogonal columns and reconstruct a spectral or QR factorization.
 * @param probe Matrix layout and operation.
 * @param input Original matrix.
 * @param result Contiguous factor entries.
 * @param sample Sample number.
 * @throws std::runtime_error For excessive reconstruction or orthogonality error.
 */
void Reconstruct(const Probe& probe, const float* input, const float* result, unsigned sample) {
    /*
     * QR stores R directly after Q. SVD stores V after the spectrum
     * and the symmetric decomposition reuses its first basis on both sides.
     */
    const auto  n        = probe.side_;
    const bool  qr       = probe.name_ == "qr3";
    const auto* diagonal = result + n * n;
    const auto* right    = qr ? diagonal : (probe.name_ == "eig3" ? result : diagonal + n);
    double      scale    = 0;
    for (unsigned i = 0; i < n * n; ++i) {
        scale = std::max(scale, std::abs(double(input[i])));
    }
    for (unsigned i = 0; i < n; ++i) {
        for (unsigned j = 0; j < n; ++j) {
            double value = 0, leftDot = 0, rightDot = 0;
            for (unsigned k = 0; k < n; ++k) {
                leftDot += double(result[k * n + i]) * result[k * n + j];
                rightDot += double(right[k * n + i]) * right[k * n + j];
                value += double(result[i * n + k]) *
                         (qr ? double(right[k * n + j]) : double(diagonal[k]) * right[j * n + k]);
            }
            Check("orthogonality", sample, leftDot, i == j, 1e-5);
            if (!qr) {
                Check("orthogonality", sample, rightDot, i == j, 1e-5);
            }
            Check("reconstruction", sample, value, input[i * n + j], 1e-5 * scale);
        }
    }
}

/**
 * @brief Rebuild a permuted matrix from packed LU or block LDLT.
 * @param input Original matrix.
 * @param factor Packed factor.
 * @param pivot Eight signed pivot codes.
 * @param mode Zero for LU, one for lower and two for upper LDLT.
 * @param sample Sample number.
 * @throws std::runtime_error For inconsistent row swaps or reconstruction.
 */
void RebuildTile(
    const float* input,
    const float* factor,
    const float* pivot,
    unsigned     mode,
    unsigned     sample) {
    /*
     * Build L and either U or D independently of the recorded algorithm.
     * Normalize upper storage by transposing the packed matrix on access.
     */
    std::array<unsigned, 8> order{0, 1, 2, 3, 4, 5, 6, 7};
    double                  lower[8][8]{}, other[8][8]{};
    const auto              entry = [&](unsigned i, unsigned j) {
        return mode == 2 ? factor[j * 8 + i] : factor[i * 8 + j];
    };
    for (unsigned i = 0; i < 8; ++i) {
        lower[i][i] = 1;
        for (unsigned j = 0; j < i; ++j) {
            lower[i][j] = entry(i, j);
        }
        for (unsigned j = i; j < (mode ? i + 1 : 8); ++j) {
            other[i][j] = entry(i, j);
        }
    }

    /*
     * A negative pair swaps the second row of its block. Its single
     * subdiagonal entry belongs to D and must be removed from L.
     */
    for (unsigned k = 0; k < 8; ++k) {
        const int p = static_cast<int>(pivot[k]);
        if (p < 0) {
            if (!mode || k == 7 || pivot[k + 1] != p) {
                throw std::runtime_error("Invalid LDLT block");
            }
            other[k][k + 1] = other[k + 1][k] = lower[k + 1][k];
            lower[k + 1][k]                   = 0;
            ++k;
        }
        std::swap(order[k], order.at(p < 0 ? -1 - p : p));
    }
    for (unsigned i = 0; i < 8; ++i) {
        for (unsigned j = 0; j < 8; ++j) {
            double value = 0;
            for (unsigned k = 0; k < 8; ++k) {
                if (mode) {
                    for (unsigned t = 0; t < 8; ++t) {
                        value += lower[i][k] * other[k][t] * lower[j][t];
                    }
                } else {
                    value += lower[i][k] * other[k][j];
                }
            }
            auto row = order[i], col = mode ? order[j] : j;
            if ((mode == 1 && row < col) || (mode == 2 && row > col)) {
                std::swap(row, col);
            }

            /*
             * The final two power-of-two fixtures use exactly representable
             * factors. A fixed absolute tolerance could hide a vanished pivot.
             */
            const auto expected  = input[row * 8 + col];
            const auto tolerance = sample < 12 ? 1.e-5 : 0.0;
            Check("tile reconstruction", sample, value, expected, tolerance);
        }
    }
}

}  // namespace

/**
 * @brief Record the tested decomposition operations.
 * @param names Optional inventory of exercised Warp names.
 * @return Four scalar kernels and three distributed tile kernels.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> DecompositionProbes(std::set<std::string_view>* names) {
    /*
     * Pack every factor of one matrix into a disjoint word range.
     * This also exercises the flattened return order of each binding.
     */
    std::vector<Kernel> graphs;
    for (const auto& probe : kSmall) {
        if (names) {
            names->insert(probe.name_);
        }
        graphs.push_back(Kernel([&] {
            const auto         table  = Table("matrices");
            const auto         output = AtomicBuffer("factors", 32 * probe.width_);
            const auto         size   = probe.side_ * probe.side_;
            std::vector<Value> args;
            for (unsigned j = 0; j < size; ++j) {
                args.push_back(AsFloat(ReadWord(table, Tid() * UInt(size) + UInt(j))));
            }
            const auto factors = Exercised::ApplyComponents(probe.name_, args);
            if (factors.size() != probe.width_) {
                throw std::logic_error("Incorrect factor count");
            }
            for (unsigned j = 0; j < probe.width_; ++j) {
                (void)AtomicExchange(
                    output, Tid() * UInt(probe.width_) + UInt(j), AsUInt(factors[j]));
            }
        }));
    }

    /*
     * The same tile input tests LU and both triangle choices of LDLT.
     */
    for (unsigned mode = 0; mode < 3; ++mode) {
        const auto name = mode ? "tile_ldlt" : "tile_lu";
        if (names) {
            names->insert(name);
        }
        graphs.push_back(Kernel([&] {
            std::vector<Value> args{TileLoad(Input("matrix"))};
            if (mode == 2) {
                args.push_back(UInt(1));
            }
            const auto parts = Exercised::ApplyComponents(name, args);
            const auto pivot = parts.at(1);
            TileStore(Buffer("factor"), parts.at(0));
            TileStore(
                Buffer("pivot"), Select(pivot < UInt(8), Float(pivot), -Float(UInt(0) - pivot)));
            TileStore(Buffer("info"), Float(parts.at(2)));
        }));
    }
    return graphs;
}

/**
 * @brief Compare all factors with Warp CPU and reconstruct each input.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestDecomposition(const Computer& computer) {
    /*
     * Check the original words including structural negative zeros. Reconstruct using only the
     * measured factors.
     */
    const auto graphs = DecompositionProbes();
    const auto rows   = Samples<32, 83>("benchmark/parallix/decompose-reference.txt");
    unsigned   graph  = 0;
    for (const auto& probe : kSmall) {
        std::vector<std::uint32_t> data, results(32 * probe.width_, UINT32_MAX);
        for (const auto& row : rows) {
            for (unsigned j = 0; j < probe.side_ * probe.side_; ++j) {
                data.push_back(std::bit_cast<std::uint32_t>(row[probe.input_ + j]));
            }
        }
        const std::array tables{std::span<const std::uint32_t>(data)};
        const std::array outputs{std::span<std::uint32_t>(results)};
        computer.Run(graphs.at(graph++), Dispatch{32, {}, {}, {}, tables, outputs});
        for (unsigned i = 0; i < rows.size(); ++i) {
            std::array<float, 21> values{};
            for (unsigned j = 0; j < probe.width_; ++j) {
                const auto index    = i * probe.width_ + j;
                const auto expected = rows[i][probe.result_ + j];
                values[j]           = std::bit_cast<float>(results[index]);
                Observe(probe.name_, values[j]);
                if (results[index] != std::bit_cast<std::uint32_t>(expected)) {
                    throw std::runtime_error(
                        std::string(probe.name_) + " Warp word mismatch at " +
                        std::to_string(index));
                }
            }
            Reconstruct(probe, rows[i].data() + probe.input_, values.data(), i);
        }
    }

    /*
     * Check every status replica and unused pivot lane even though
     * only the eight pivots and one status enter the comparison stream.
     */
    const auto tiles = Samples<14, 283>("benchmark/parallix/tile-pivot-reference.txt");
    std::array<float, tiles.size() * 64> data{}, factor{}, pivot{}, info{};
    for (unsigned i = 0; i < tiles.size(); ++i) {
        std::copy_n(tiles[i].data(), 64, data.data() + 64 * i);
    }
    for (unsigned mode = 0; mode < 3; ++mode) {
        const auto name = mode ? "tile_ldlt" : "tile_lu";
        computer.Run(graphs.at(graph++), {data, factor, pivot, info});
        for (unsigned i = 0; i < tiles.size(); ++i) {
            const auto  base     = 64 * i;
            const auto* expected = tiles[i].data() + 64 + mode * 73;
            for (unsigned j = 0; j < 64; ++j) {
                Observe(name, factor[base + j]);
                if (std::bit_cast<std::uint32_t>(factor[base + j]) !=
                    std::bit_cast<std::uint32_t>(expected[j])) {
                    throw std::runtime_error(
                        std::string(name) + " factor word mismatch at " + std::to_string(base + j));
                }
                Check("pivot", base + j, pivot[base + j], j < 8 ? expected[64 + j] : 0, 0);
                Check("info", base + j, info[base + j], expected[72], 0);
            }
            for (unsigned j = 0; j < 8; ++j) {
                Observe(name, pivot[base + j]);
            }
            Observe(name, info[base]);
            RebuildTile(data.data() + base, factor.data() + base, pivot.data() + base, mode, i);
        }
    }
}

}  // namespace XOS::Parallix
