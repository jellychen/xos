/**
 * @file tile-factor.cc
 * @brief Check triangular data dependencies and mutable tile updates against Warp CPU.
 */

#include "tile-factor.h"

#include "comparison.h"
#include <parallix/core/nodes/tile-factor.h>
#include <parallix/core/nodes/warp.h>

#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Identify a tested operation and the fixture column for its coefficient matrix.
 */
struct Probe {
    /**
     * @brief Documented kernel name.
     */
    std::string_view name_;

    /**
     * @brief Input column, either a lower or upper factor or one half of the original matrix.
     */
    std::size_t matrix_;

    /**
     * @brief Include the matrix of right-hand sides for a solve.
     */
    bool solve_;

    /**
     * @brief Select upper storage via an explicit Cholesky mode argument.
     */
    bool upper_ = false;
};

/**
 * @brief Output order used by tile-factor-reference.py.
 */
constexpr Probe kProbes[] = {
    {"tile_cholesky", 2, false},
    {"tile_cholesky_inplace", 3, false, true},
    {"tile_cholesky_solve", 0, true},
    {"tile_cholesky_solve_inplace", 1, true, true},
    {"tile_lower_solve", 0, true},
    {"tile_lower_solve_inplace", 0, true},
    {"tile_upper_solve", 1, true},
    {"tile_upper_solve_inplace", 1, true},
};

}  // namespace

/**
 * @brief Record each tested tile operation using its Warp name.
 * @param names Optional inventory of operations exercised by the probes.
 * @return One graph per reference output.
 * @throws std::logic_error For invalid graph construction.
 */
std::vector<Kernel> TileFactorProbes(std::set<std::string_view>* names) {
    std::vector<Kernel> graphs;
    for (const auto& probe : kProbes) {
        graphs.push_back(Kernel([&] {
            /*
             * Each lane owns one matrix element. Mutable operations replace
             * the last input tile so the result must come from the local.
             */
            const auto         matrix  = TileLoad(Input("matrix"));
            const auto         source  = probe.solve_ ? TileLoad(Input("rhs")) : matrix;
            const bool         inplace = probe.name_.ends_with("_inplace");
            const auto         target  = inplace ? Local(source) : source;
            std::vector<Value> args;
            if (probe.solve_) {
                args.push_back(matrix);
            }
            args.push_back(target);
            if (probe.upper_) {
                args.push_back(UInt(1));
            }
            if (names) {
                names->insert(probe.name_);
            }
            if (inplace) {
                if (!Exercised::ApplyComponents(probe.name_, args).empty()) {
                    throw std::logic_error("Unexpected in-place tile result");
                }
                TileStore(Buffer("result"), target.Get());
            } else {
                TileStore(Buffer("result"), Exercised::Apply(probe.name_, args));
            }
        }));
    }
    return graphs;
}

/**
 * @brief Verify two independently factored systems and eight right-hand sides per system.
 * @param computer Selected adapter.
 * @throws std::runtime_error For an invalid reference file or incorrect result.
 */
void TestTileFactor(const Computer& computer) {
    /*
     * Poisoned unused triangles catch accidental reads from the wrong half.
     * The positive definite examples have exactly representable solutions.
     */
    constexpr std::size_t kInputs = 5;
    using Column                  = std::array<float, 2 * kGroupSize>;
    std::array<Column, kInputs + std::size(kProbes)> fields{};
    std::ifstream input("benchmark/parallix/tile-factor-reference.txt");
    for (auto& column : fields) {
        for (auto& entry : column) {
            if (!(input >> entry)) {
                throw std::runtime_error("Truncated Warp factor reference");
            }
        }
    }
    std::string excess;
    if (input >> excess) {
        throw std::runtime_error("Unexpected Warp factor reference values");
    }

    /*
     * Check the complete output, including zeros on the opposite triangle,
     * in lane order before advancing to the next operation.
     */
    const auto graphs = TileFactorProbes();
    Column     result{};
    for (std::size_t i = 0; i < std::size(kProbes); ++i) {
        const auto& probe  = kProbes[i];
        auto&       matrix = fields[probe.matrix_];
        result.fill(std::numeric_limits<float>::quiet_NaN());
        if (probe.solve_) {
            computer.Run(graphs.at(i), {matrix, fields[kInputs - 1], result});
        } else {
            computer.Run(graphs.at(i), {matrix, result});
        }
        for (std::size_t j = 0; j < result.size(); ++j) {
            Observe(probe.name_, result[j]);
            if (result[j] != fields[kInputs + i][j]) {
                throw std::runtime_error(
                    std::string(probe.name_) + " mismatch at element " + std::to_string(j) +
                    " got " + std::to_string(result[j]) + " expected " +
                    std::to_string(fields[kInputs + i][j]));
            }
        }
    }
}

}  // namespace XOS::Parallix
