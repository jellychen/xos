/**
 * @file angles.cc
 * @brief Weighted angle-based flattening with triangle, vertex and wheel constraints.
 */

#include "chart.h"
#include "angle.h"

#include <cmath>
#include <numbers>

#include <Eigen/SparseLU>

namespace XOS::TS::Detail {
namespace {
using Matrix = Eigen::SparseMatrix<double>;

/**
 * @brief Pi.
 */
constexpr double kPi = std::numbers::pi;

/**
 * @brief Measures triangle angles without dividing by a potentially tiny edge length.
 * @param chart Three-dimensional positions and corner triples.
 * @return One angle triple per triangle, or an empty array for collapsed input.
 */
std::vector<Position> Angles(const Chart& chart) {
    std::vector<Position> angles;
    angles.reserve(chart.triangles_.size());
    for (auto t : chart.triangles_) {
        Position values;
        for (int k = 0; k < 3; ++k) {
            const Position a = chart.positions_[t[(k + 1) % 3]] - chart.positions_[t[k]];
            const Position b = chart.positions_[t[(k + 2) % 3]] - chart.positions_[t[k]];
            values[k]        = CornerAngle<3>(a.cast<float>(), b.cast<float>());
        }

        for (int k = 0; k < 3; ++k) {
            /*
             * Limit.
             */
            constexpr double kLimit = 179.0 * float(kPi / 180.0);
            const double     excess = values[k] - kLimit;
            if (excess <= 0) {
                continue;
            }
            const int             i = (k + 1) % 3, j = (k + 2) % 3;
            const Eigen::Vector3f u =
                (chart.positions_[t[i]] - chart.positions_[t[k]]).cast<float>();
            const Eigen::Vector3f v =
                (chart.positions_[t[j]] - chart.positions_[t[k]]).cast<float>();
            const double a = std::sqrt(ScalarProduct(u, u)), b = std::sqrt(ScalarProduct(v, v));
            const double share = a + b > 1e-20 ? b / (a + b) : .5;
            values[k] -= excess;
            values[i] += share * excess;
            values[j] += (1 - share) * excess;
        }
        values = values.cwiseMax(double(.001f));
        angles.push_back(values);
    }

    return angles;
}

/**
 * @brief Stores the local ABF Jacobian and the elimination terms reused in back substitution.
 */
struct FaceBlock {
    /**
     * @brief Rows.
     */
    Triangle rows_;

    /**
     * @brief Contribution to the weighted sum, Inverse, Target of the current operation, Angular
     * extent in radians, Sine, Cosine, Gradient.
     */
    Eigen::Vector3f weight_, inverse_, target_, angle_, sine_, cosine_, gradient_;

    /**
     * @brief Jacobian.
     */
    Eigen::Matrix3f jacobian_;

    /**
     * @brief Multiplier.
     */
    float multiplier_ = 0;

    /**
     * @brief Triangle.
     */
    float triangle_ = 0;

    /**
     * @brief Center.
     */
    float center_ = 0;

    /**
     * @brief Scale relative to the input geometry.
     */
    float scale_ = 0;
};

/**
 * @brief Evaluates the two oriented sine products and their angular derivatives in fan order.
 * @param chart Ordered vertex fans.
 * @param blocks Per-triangle linearization data.
 * @param rows Vertex indices in the reduced system.
 * @param residual Planarity and wheel closure residuals.
 */
void Wheels(
    const Chart&            chart,
    std::vector<FaceBlock>& blocks,
    const std::vector<int>& rows,
    Eigen::VectorXd&        residual) {
    const int        count = static_cast<int>(residual.size() / 2);
    std::vector<int> edges;
    edges.reserve(12);
    for (size_t vertex = 0; vertex < rows.size(); ++vertex) {
        const int row = rows[vertex];
        if (row < 0) {
            continue;
        }
        edges.clear();
        const int start  = chart.start_[vertex];
        float     defect = -2 * std::numbers::pi_v<float>, left = 1, right = 1;
        int       e = start;
        do {
            const auto& f = blocks[e / 3];
            defect += f.angle_[e % 3];
            left *= f.sine_[(e + 1) % 3];
            right *= f.sine_[(e + 2) % 3];
            edges.push_back(e);
            e = chart.around_[e];
        } while (e >= 0 && e != start);
        residual[row]         = -defect;
        residual[count + row] = right - left;
        for (int index : edges) {
            float a = 1, b = 1;
            for (int j : edges) {
                const auto& f     = blocks[j / 3];
                const auto& terms = j == index ? f.cosine_ : f.sine_;
                a *= terms[(j + 1) % 3];
                b *= terms[(j + 2) % 3];
            }
            auto&     matrix       = blocks[index / 3].jacobian_;
            const int k            = index % 3;
            matrix((k + 1) % 3, k) = a;
            matrix((k + 2) % 3, k) = -b;
        }
    }
}

/**
 * @brief Computes the Newton residual with the chart's current Lagrange multipliers.
 * @param blocks Face constraints and angular derivatives.
 * @param lambda Planarity and length multipliers.
 * @param residual Interior constraint residuals.
 * @return Squared error used for the ABF stopping rule.
 */
float Gradient(
    std::vector<FaceBlock>& blocks,
    const Eigen::VectorXf&  lambda,
    const Eigen::VectorXd&  residual) {
    const int count = static_cast<int>(lambda.size() / 2);
    float     norm  = 0;
    for (auto& f : blocks) {
        for (int i = 0; i < 3; ++i) {
            float value = (f.angle_[i] - f.target_[i]) * f.weight_[i];
            value += f.multiplier_;
            if (f.rows_[i] >= 0) {
                value += lambda[f.rows_[i]];
            }

            for (int neighbor : {(i + 1) % 3, (i + 2) % 3}) {
                const int row = f.rows_[neighbor];
                if (row >= 0) {
                    value += lambda[count + row] * f.jacobian_(i, neighbor);
                }
            }
            f.gradient_[i] = -value;
        }
        f.triangle_ = f.angle_[0] + f.angle_[1] + f.angle_[2] - std::numbers::pi_v<float>;
        norm += ScalarProduct(f.gradient_, f.gradient_);
        norm += f.triangle_ * f.triangle_;
    }

    return norm + float(residual.squaredNorm());
}

/**
 * @brief Builds both constraint columns of each vertex in compressed storage.
 * @param blocks Local row indices of the three triangle vertices.
 * @param matrix Receives the fixed sparsity pattern for all Newton steps.
 */
void BuildPattern(const std::vector<FaceBlock>& blocks, Matrix& matrix) {
    const int        count = static_cast<int>(matrix.rows() / 2);
    std::vector<int> offset(count + 1, 0);
    for (const auto& f : blocks) {
        for (int row : f.rows_) {
            if (row >= 0) {
                offset[row + 1] += 3;
            }
        }
    }

    for (int i = 1; i <= count; ++i) {
        offset[i] += offset[i - 1];
    }
    std::vector<int> neighbors(offset.back());
    for (const auto& f : blocks) {
        for (int column : f.rows_) {
            if (column < 0) {
                continue;
            }

            for (int row : f.rows_) {
                neighbors[--offset[column + 1]] = row;
            }
        }
    }

    /*
     * The two equations of one vertex touch the same neighbors. Sort the small
     * local index sets once and mirror them into the other three matrix blocks.
     */
    std::vector<int> ends(count);
    int              entries = 0;
    for (int col = 0; col < count; ++col) {
        auto begin = neighbors.begin() + offset[col + 1];
        auto end   = col + 1 < count ? neighbors.begin() + offset[col + 2] : neighbors.end();
        std::sort(begin, end);
        end = std::unique(begin, end);
        if (begin != end && *begin < 0) {
            ++offset[col + 1];
            ++begin;
        }
        ends[col] = static_cast<int>(end - neighbors.begin());
        entries += static_cast<int>(end - begin);
    }
    matrix.reserve(4 * entries);
    for (int col = 0; col < 2 * count; ++col) {
        matrix.startVec(col);
        const int base = col % count;
        for (int delta : {0, count}) {
            for (int slot = offset[base + 1]; slot < ends[base]; ++slot) {
                matrix.insertBack(neighbors[slot] + delta, col) = 0;
            }
        }
    }
    matrix.finalize();
}

/**
 * @brief Eliminates triangle multipliers using six sparse constraints per face.
 * @param blocks Input derivatives and back substitution factors.
 * @param rhs Receives the reduced right hand side.
 * @param matrix Compressed Schur complement with a fixed graph pattern.
 * @throws std::logic_error Missing ABF constraint entry.
 */
void Assemble(std::vector<FaceBlock>& blocks, Eigen::VectorXd& rhs, Matrix& matrix) {
    const int   count   = static_cast<int>(rhs.size() / 2);
    const auto* starts  = matrix.outerIndexPtr();
    const auto* indices = matrix.innerIndexPtr();
    double*     values  = matrix.valuePtr();
    std::fill_n(values, matrix.nonZeros(), 0.0);
    const int half = starts[count];
    for (auto& f : blocks) {
        const auto& inv   = f.inverse_;
        float       value = f.gradient_[0] * inv[0];
        value += f.gradient_[1] * inv[1];
        value += f.gradient_[2] * inv[2];
        f.center_ = value + f.triangle_;
        f.scale_  = 1.f / (inv[0] + inv[1] + inv[2]);
        Eigen::Vector3f beta;
        for (int i = 0; i < 3; ++i) {
            beta[i] = std::fma(f.center_, f.scale_, -f.gradient_[i]);
        }
        Eigen::Matrix3f projection = Eigen::Matrix3f::Constant(f.scale_);
        projection.diagonal() -= f.weight_;
        std::array<int, 6>             ids;
        std::array<Eigen::Vector3f, 6> columns;
        int                            n = 0;
        for (int i = 0; i < 3; ++i) {
            const int row = f.rows_[i];
            if (row < 0) {
                continue;
            }
            auto jac = f.jacobian_.col(i);
            jac[i]   = 1;
            jac.array() *= inv.array();
            const int a = i == 0 ? 1 : 0, b = i == 2 ? 1 : 2;
            rhs[row] += inv[i] * beta[i];
            rhs[row + count] += jac[a] * beta[a] + jac[b] * beta[b];
            ids[n]       = row;
            columns[n++] = inv[i] * projection.col(i);
            ids[n]       = row + count;
            for (int k = 0; k < 3; ++k) {
                columns[n][k] = std::fma(jac[a], projection(k, a), jac[b] * projection(k, b));
            }
            ++n;
        }

        for (int i = 0; i < 3; ++i) {
            const int row = f.rows_[i];
            if (row < 0) {
                continue;
            }
            const int a = i == 0 ? 1 : 0, b = i == 2 ? 1 : 2;
            for (int j = 0; j < n; j += 2) {
                const int first = starts[ids[j]];
                const int width = (starts[ids[j] + 1] - first) / 2;
                int       slot  = first;
                while (slot < first + width && indices[slot] != row) {
                    ++slot;
                }
                if (slot == first + width) {
                    throw std::logic_error("Missing ABF constraint entry");
                }

                /*
                 * Keep both products separate. Grouping their sum before adding to the
                 * column changes rounding for shallow angles in high-resolution meshes.
                 */
                for (int side = 0; side < 2; ++side, slot += half) {
                    const auto& col = columns[j + side];
                    values[slot] += inv[i] * col[i];
                    values[slot + width] += f.jacobian_(a, i) * col[a];
                    values[slot + width] += f.jacobian_(b, i) * col[b];
                }
            }
        }
    }
}

/**
 * @brief Recovers the eliminated angles and triangle multipliers.
 * @param blocks Angular states updated in place.
 * @param step Solution of the reduced Newton system.
 */
void BackSubstitute(std::vector<FaceBlock>& blocks, const Eigen::VectorXf& step) {
    const int count = static_cast<int>(step.size() / 2);
    for (auto& f : blocks) {
        Eigen::Vector3f correction = Eigen::Vector3f::Zero();
        for (int i = 0; i < 3; ++i) {
            const int row = f.rows_[i];
            if (row < 0) {
                continue;
            }

            for (int k = 0; k < 3; ++k) {
                correction[k] += f.jacobian_(k, i) * step[row + (k == i ? 0 : count)];
            }
        }
        const float delta =
            f.scale_ * (f.center_ - (correction[0] + correction[1] + correction[2]));
        f.multiplier_ += delta;
        for (int i = 0; i < 3; ++i) {
            const float adjustment = (f.gradient_[i] - delta) / f.weight_[i] - correction[i];
            f.angle_[i] = std::clamp(f.angle_[i] + adjustment, 0.f, std::numbers::pi_v<float>);
        }
    }
}
}

/**
 * @brief Minimizes angle distortion subject to triangle and vertex angle constraints.
 * @param chart UV island in solver-local coordinates.
 * @param optimize Flag controlling optimize.
 * @return Fit angles.
 */
std::vector<Position> FitAngles(const Chart& chart, bool optimize) {
    auto original = Angles(chart);
    if (!optimize || original.empty()) {
        return original;
    }
    int              interior = 0;
    std::vector<int> rows(chart.positions_.size(), -1);
    for (size_t v = rows.size(); v-- > 0;) {
        if (!chart.boundary_[v]) {
            rows[v] = interior++;
        }
    }
    if (!interior) {
        for (auto& angles : original) {
            angles = angles.cast<float>().cast<double>();
        }

        return original;
    }
    std::vector<FaceBlock> blocks(original.size());
    Eigen::VectorXf        sums = Eigen::VectorXf::Zero(interior);
    for (size_t v = 0; v < rows.size(); ++v) {
        if (rows[v] < 0) {
            continue;
        }
        const int start = chart.start_[v];
        int       e     = start;
        do {
            sums[rows[v]] += float(original[e / 3][e % 3]);
            e = chart.around_[e];
        } while (e >= 0 && e != start);
    }

    for (size_t i = 0; i < blocks.size(); ++i) {
        auto& f    = blocks[i];
        f.weight_  = (2.0 / original[i].array().square()).cast<float>();
        f.inverse_ = f.weight_.cwiseInverse();
        f.target_  = original[i].cast<float>();
        f.jacobian_.setZero();
        for (int k = 0; k < 3; ++k) {
            const int row = rows[chart.triangles_[i][k]];
            f.rows_[k]    = row;
        }
    }

    for (auto& f : blocks) {
        for (int k = 0; k < 3; ++k) {
            const int row = f.rows_[k];
            if (row >= 0) {
                f.target_[k] = float(f.target_[k]) * (2 * std::numbers::pi_v<float> / sums[row]);
            }
        }
        f.angle_ = f.target_;
    }
    Eigen::VectorXf lambda = Eigen::VectorXf::Zero(2 * interior);
    lambda.tail(interior).setOnes();
    const double            limit = original.size() > 100 ? 1.0 : 0.001;
    Eigen::VectorXd         rhs(2 * interior);
    Matrix                  reduced(2 * interior, 2 * interior);
    Eigen::SparseLU<Matrix> factor;
    for (int iteration = 0; iteration < 20; ++iteration) {
        for (auto& block : blocks) {
            for (int k = 0; k < 3; ++k) {
                block.sine_[k]   = float(std::sin(double(block.angle_[k])));
                block.cosine_[k] = float(std::cos(double(block.angle_[k])));
            }
        }
        Wheels(chart, blocks, rows, rhs);
        const double norm = Gradient(blocks, lambda, rhs);
        if (norm < limit) {
            for (size_t f = 0; f < blocks.size(); ++f) {
                original[f] = blocks[f].angle_.cast<float>().cast<double>();
            }

            return original;
        }
        if (!std::isfinite(norm)) {
            break;
        }
        if (iteration == 0) {
            BuildPattern(blocks, reduced);
        }
        Assemble(blocks, rhs, reduced);
        if (iteration == 0) {
            factor.analyzePattern(reduced);
        }
        factor.factorize(reduced);
        if (factor.info() != Eigen::Success) {
            break;
        }
        const Eigen::VectorXf step = factor.solve(rhs).cast<float>();
        if (!step.allFinite()) {
            break;
        }
        BackSubstitute(blocks, step);
        lambda += step;
    }

    return original;
}
}
