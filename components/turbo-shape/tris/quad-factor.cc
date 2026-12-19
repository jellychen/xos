/**
 * @file quad-factor.cc
 * @brief Schedules independent factor rows and streams shared supernode tails in pivot order.
 */

#include "quad-factor.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

#include <Eigen/OrderingMethods>

namespace XOS::TS::Detail::Grid {
namespace {
using Sparse = GridFactor::Sparse;

/**
 * @brief Holds the elimination forest and reusable scatter space during one factorization.
 */
struct Elimination {
    /**
     * @brief Input triangular matrix, output compressed factor and its diagonal.
     */
    const Sparse&    upper_;
    Sparse&          lower_;
    Eigen::VectorXd& diagonal_;

    /**
     * @brief First ancestor, visitation stamp, next factor slot and supernode end per column.
     */
    std::vector<int> parent_, mark_, next_, end_;

    /**
     * @brief Unreduced row values, partitioned by disjoint subtrees.
     */
    std::vector<double> work_;

    /**
     * @brief Locates each pivot's first consumer and counts its later dependents.
     * @return Whether the compressed structure fits the sparse matrix index range.
     */
    bool Analyze() {
        const int n = int(upper_.cols());
        parent_.assign(n, n);
        mark_.assign(n, -1);
        next_.resize(n);
        end_.resize(n);
        work_.resize(n);
        std::vector<int> degree(n);
        for (int row = 0; row < n; ++row) {
            for (Sparse::InnerIterator item(upper_, row); item; ++item) {
                for (int j = item.index(); j < row && mark_[j] != row; j = parent_[j]) {
                    mark_[j] = row;
                    ++degree[j];
                    if (parent_[j] == n) {
                        parent_[j] = row;
                    }
                }
            }
        }
        const auto total = std::accumulate(degree.begin(), degree.end(), int64_t(0));
        if (total >= std::numeric_limits<int>::max()) {
            return false;
        }
        lower_.resize(n, n);
        lower_.resizeNonZeros(total);
        diagonal_.resize(n);
        int* offsets = lower_.outerIndexPtr();
        offsets[n]   = int(total);
        for (int j = n - 1; j >= 0; --j) {
            next_[j] = offsets[j] = offsets[j + 1] - degree[j];

            /*
             * An immediate successor with exactly one fewer row shares
             * the complete tail by the elimination tree inclusion property.
             */
            end_[j] = j + 1 < n && parent_[j] == j + 1 && degree[j] == degree[j + 1] + 1
                          ? end_[j + 1]
                          : j + 1;
        }
        std::fill(mark_.begin(), mark_.end(), -1);
        return true;
    }

    /**
     * @brief Reduces consecutive pivots with identical trailing structure.
     * @tparam Width Number of pivots to group.
     * @param first First unprocessed pivot.
     * @param row Current factor row.
     * @param pivot Running diagonal entry.
     */
    template <int Width>
    void Advance(int first, int row, double& pivot) {
        auto*                            values  = lower_.valuePtr();
        auto*                            indices = lower_.innerIndexPtr();
        const int*                       offsets = lower_.outerIndexPtr();
        auto*                            y       = work_.data();
        const auto*                      d       = diagonal_.data();
        std::array<double, Width>        residual;
        std::array<const double*, Width> column;
        const auto                       count = next_[first] - offsets[first] - (Width - 1);
        const int*                       tail  = indices + offsets[first] + (Width - 1);
        for (int j = 0; j < Width; ++j) {
            const int    col         = first + j;
            const double x           = y[col];
            const double coefficient = x / d[col];
            const int    dest        = next_[col]++;
            values[dest]             = coefficient;
            indices[dest]            = row;

            /*
             * Round the product before subtracting it from the pivot.
             * Contracting these operations changes half-integer seam decisions.
             */
            const double contribution = coefficient * x;
            pivot -= contribution;
            y[col]           = 0.;
            const auto* data = values + offsets[col];
            for (int r = j + 1; r < Width; ++r) {
                y[first + r] -= data[r - j - 1] * x;
            }
            residual[j] = x;
            column[j]   = data + (Width - 1 - j);
        }
        int i = 0;

        /*
         * The tail contains distinct destinations. Gather four independent
         * rows, then use contiguous column loads without reducing across rows.
         */
        if constexpr (Width >= 4) {
            constexpr int kLanes = 4;
            for (; i <= count - kLanes; i += kLanes) {
                std::array<double, kLanes> block;
                for (int lane = 0; lane < kLanes; ++lane) {
                    block[lane] = y[tail[i + lane]];
                }
                for (int j = 0; j < Width; ++j) {
                    for (int lane = 0; lane < kLanes; ++lane) {
                        block[lane] -= column[j][i + lane] * residual[j];
                    }
                }
                for (int lane = 0; lane < kLanes; ++lane) {
                    y[tail[i + lane]] = block[lane];
                }
            }
        }
        for (; i < count; ++i) {
            double value = y[tail[i]];
            for (int j = 0; j < Width; ++j) {
                value -= column[j][i] * residual[j];
            }
            y[tail[i]] = value;
        }
    }

    /**
     * @brief Scatters one equation and consumes its elimination paths in dependency order.
     * @param row Permuted scalar index.
     * @param shift Positive diagonal perturbation.
     * @param path Reusable worker-local list of pivot indices.
     * @return True for a finite nonzero pivot.
     */
    bool Reduce(int row, double shift, std::vector<int>& path) {
        path.clear();
        for (Sparse::InnerIterator item(upper_, row); item; ++item) {
            work_[item.index()] += item.value();
            const auto begin = path.size();
            for (int j = item.index(); j < row && mark_[j] != row; j = parent_[j]) {
                mark_[j] = row;
                path.push_back(j);
            }
            std::reverse(path.begin() + begin, path.end());
        }
        double pivot = work_[row] + shift;
        work_[row]   = 0.;
        for (size_t i = path.size(); i;) {
            const auto col = path[i - 1];

            /*
             * Ancestors above a column must occur later on this path.
             * The endpoint test excludes an intervening branch. Every
             * selected column therefore has the same already filled tail.
             */
            if (i >= 8 && end_[col] - col >= 8 && path[i - 8] == col + 7) {
                Advance<8>(col, row, pivot);
                i -= 8;
            } else {
                Advance<1>(col, row, pivot);
                --i;
            }
        }
        diagonal_[row] = pivot;
        return pivot != 0 && std::isfinite(pivot);
    }

    /**
     * @brief Balances independent subtrees and handles shared ancestors after the join.
     * @param shift Positive diagonal perturbation.
     * @return Whether every row has a valid pivot.
     */
    bool Run(double shift) {
        const auto       n       = int(parent_.size());
        const int        workers = std::min(Base::Concurrency(), std::max(1, n / 2048));
        std::vector<int> path;
        if (workers == 1) {
            for (int row = 0; row < n; ++row) {
                if (!Reduce(row, shift, path)) {
                    return false;
                }
            }
            return true;
        }

        /*
         * The path of a row lies entirely in its descendant set. Cut the
         * forest by subtree size and assign each complete branch to one
         * worker before advancing to its shared ancestors.
         */
        std::vector<int> size(n, 1), owner(n);
        for (int row = 0; row < n; ++row) {
            if (parent_[row] < n) {
                size[parent_[row]] += size[row];
            }
        }
        /*
         * An ancestor has at least as many descendants as each child.
         * Doubling the threshold after a barrier frees the next groups
         * without serializing unrelated separators higher in the tree.
         */
        const int                     grain = std::max(1, n / (4 * workers));
        std::vector<int>              level(n + 1, -1);
        const int                     stages = 1 + std::bit_width(unsigned(n / grain));
        std::vector<std::vector<int>> load(stages, std::vector<int>(workers));
        for (int row = n - 1; row >= 0; --row) {
            const auto stage = int(std::bit_width(unsigned(size[row] / grain)));
            level[row]       = stage;
            if (level[parent_[row]] == stage) {
                owner[row] = owner[parent_[row]];
            } else {
                const auto& weight = load[stage];
                owner[row] = int(std::min_element(weight.begin(), weight.end()) - weight.begin());
            }
            ++load[stage][owner[row]];
        }
        std::vector<std::vector<int>> rows(stages * workers);
        for (int row = 0; row < n; ++row) {
            rows[level[row] * workers + owner[row]].push_back(row);
        }
        std::vector<unsigned char> failed(workers);
        for (int stage = 0; stage < stages; ++stage) {
            const auto& weight = load[stage];
            const auto  count  = std::count_if(
                weight.begin(), weight.end(), [](int entries) { return entries > 0; });
            Base::ParallelFor(count, 1, [&](size_t w) {
                std::vector<int> local;
                for (auto row : rows[stage * workers + w]) {
                    if (!Reduce(row, shift, local)) {
                        failed[w] = 1;
                        break;
                    }
                }
            });
            if (std::find(failed.begin(), failed.end(), 1) != failed.end()) {
                return false;
            }
        }
        return true;
    }
};
}

/**
 * @brief Orders the symmetric graph before factoring independent branches.
 * @param matrix Symmetric system in column order.
 * @param shift Positive diagonal regularizer.
 * @return True for a complete factorization with finite nonzero pivots.
 */
bool GridFactor::Compute(const Sparse& matrix, double shift) {
    if (matrix.rows() == 0 || matrix.rows() != matrix.cols() ||
        matrix.rows() >= std::numeric_limits<int>::max() || !std::isfinite(shift)) {
        return false;
    }
    const int               n = int(matrix.rows());
    Sparse                  upper(n, n);
    Eigen::AMDOrdering<int> order;

    /*
     * The normal product is stored symmetrically. Ordering it directly
     * avoids duplicating both triangles before building the upper view.
     */
    order(matrix, to_grid_);
    to_factor_ = to_grid_.inverse();
    upper.selfadjointView<Eigen::Upper>() =
        matrix.selfadjointView<Eigen::Lower>().twistedBy(to_factor_);
    Elimination tree{upper, lower_, diagonal_, {}, {}, {}, {}, {}};
    return tree.Analyze() && tree.Run(shift);
}

/**
 * @brief Solves both triangular systems using the retained pivots and permutations.
 * @param rhs Right hand side in the original grid order.
 * @return Solution in the same order.
 */
Eigen::VectorXd GridFactor::Solve(const Eigen::VectorXd& rhs) const {
    Eigen::VectorXd x = to_factor_ * rhs;
    lower_.triangularView<Eigen::UnitLower>().solveInPlace(x);
    x = diagonal_.asDiagonal().inverse() * x;
    lower_.transpose().triangularView<Eigen::UnitUpper>().solveInPlace(x);
    return to_grid_ * x;
}
}
