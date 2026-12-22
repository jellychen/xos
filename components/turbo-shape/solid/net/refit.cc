/**
 * @file refit.cc
 * @brief Reuses one band factorization per axis and streams one sample row at a time.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "refit.h"
#include "solid/execution.h"
#include "solid/nurbs/band-lu.h"
#include "solid/nurbs/basis-rows.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace XOS::TS::Solid {

namespace Detail {

namespace {
using Point = glm::dvec3;
using Row   = std::array<double, Basis::MaxDegree() + 1>;

/**
 * @brief Evaluates the first or last clamped basis function in the order of N_BasisIEval.
 * @param space Clamped target space.
 * @param t Interior sample parameter.
 * @param end True for the last control.
 * @return Endpoint contribution to subtract before assembly.
 */
double Endpoint(const Basis& space, double t, bool end) {
    const auto knots = space.Knots();
    const auto p     = space.Degree();
    const auto n     = space.Count() - 1;
    if (end) {
        if (t < knots[n]) {
            return 0.;
        }
        double w = 1.;
        for (unsigned k = 1; k <= p; ++k) {
            w = ((t - knots[n]) * w) / (knots[n + k] - knots[n]);
        }
        return w;
    }
    if (t >= knots[p + 1]) {
        return 0.;
    }
    double w = 1.;
    for (unsigned k = 1; k <= p; ++k) {
        w = (knots[p + 1] - t) * (w / (knots[p + 1] - knots[p + 1 - k]));
    }
    return w;
}

/**
 * @brief Fixed collocation rows for all parallel fits on one parameter axis.
 */
class FitAxis {
public:

    /**
     * @brief Caches source basis values and factors the banded normal equations once.
     * @param input Input basis.
     * @param output Target basis on the same interval.
     * @return True if the unscaled factorization passed.
     */
    bool Prepare(const Basis& input, const Basis& output) {
        const auto r = input.Range();
        const auto p = std::size_t(output.Degree());
        const auto n = output.Count() - 1;
        const auto m = 4 * output.Count();
        band_        = p;
        samples_.resize(m + 1);
        if (n > 1) {
            matrix_.assign((n - 1) * (2 * p + 1), 0.);
        }
        double previous = r.x;
        for (std::size_t i = 0; i <= m; ++i) {
            const auto t = i == 0   ? r.x
                           : i == m ? r.y
                                    : r.x + (r.y - r.x) * (double(i) / double(m));
            if (i && !(t > previous)) {
                return false;
            }
            previous          = t;
            auto&      sample = samples_[i];
            const auto from   = input.Span(t);
            sample.source_    = from - input.Degree();
            if (i == 0 || i == m) {
                sample.values_[i ? input.Degree() : 0] = 1.;
                continue;
            }
            if (!CurveWeights(input, from, t, sample.values_)) {
                return false;
            }
            if (n == 1) {
                continue;
            }
            Row        basis;
            const auto span = output.Span(t);
            if (!CurveWeights(output, span, t, basis)) {
                return false;
            }
            sample.ends_    = {Endpoint(output, t, false), Endpoint(output, t, true)};
            const auto skip = std::size_t(span == p);
            sample.first_   = span - p + skip;
            sample.count_   = p + 1 - skip - std::size_t(span == n);
            std::copy_n(basis.begin() + skip, sample.count_, sample.weights_.begin());

            /*
             * Each entry sees samples in increasing order, including at interior knots.
             * The fixed endpoint columns never enter the normal equations.
             */
            for (std::size_t j = 0; j < sample.count_; ++j) {
                auto* row = matrix_.data() + (sample.first_ + j - 1) * (2 * p + 1) + p - j;
                for (std::size_t k = 0; k < sample.count_; ++k) {
                    row[k] += sample.weights_[j] * sample.weights_[k];
                }
            }
        }
        return n == 1 || FactorBand(matrix_, p);
    }

    /**
     * @brief Fits a sampled line using the shared LU factors.
     * @param points One complete sampled line.
     * @param poles Output row including endpoints.
     * @return True on finite pivots and values.
     */
    bool Solve(std::span<const Point> points, std::span<Point> poles) const {
        const auto n  = poles.size() - 1;
        poles.front() = points.front();

        /*
         * The native two-pole branch consumes the first two samples. The
         * later corner and deviation checks still apply to the resulting fit.
         */
        poles.back() = n == 1 ? points[1] : points.back();
        if (n == 1) {
            return true;
        }
        std::fill(poles.begin() + 1, poles.end() - 1, Point(0.));
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const auto& s = samples_[i];
            const auto  residual =
                points[i] + (-s.ends_.x) * points.front() + (-s.ends_.y) * points.back();
            for (std::size_t k = 0; k < s.count_; ++k) {
                poles[s.first_ + k] += s.weights_[k] * residual;
            }
        }
        const auto p = band_;
        for (std::size_t i = 1; i < n; ++i) {
            const auto* pivot = matrix_.data() + (i - 1) * (2 * p + 1) + p;
            Point       sum(0.);
            for (auto k = std::min(p, i - 1); k > 0; --k) {
                sum += *(pivot - k) * poles[i - k];
            }
            poles[i] -= sum;
        }
        for (std::size_t i = n - 1; i > 0; --i) {
            const auto* pivot = matrix_.data() + (i - 1) * (2 * p + 1) + p;
            if (!SafeQuotient(1., *pivot)) {
                return false;
            }
            Point sum(0.);
            for (std::size_t k = 1; k <= std::min(p, n - i - 1); ++k) {
                sum += pivot[k] * poles[i + k];
            }
            const auto inverse = 1. / *pivot;
            poles[i]           = inverse * poles[i] + (-inverse) * sum;
            if (!std::isfinite(poles[i].x) || !std::isfinite(poles[i].y) ||
                !std::isfinite(poles[i].z)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Source and target nonzero basis windows at one station.
     */
    struct Station {
        /**
         * @brief First source and target indices and active target count.
         */
        std::size_t source_ = 0, first_ = 0, count_ = 0;

        /**
         * @brief Input evaluation weights and free target basis entries.
         */
        Row values_{}, weights_{};

        /**
         * @brief End basis coefficients in natural order.
         */
        glm::dvec2 ends_{};
    };

    /**
     * @brief Returns immutable station data for the sampled line.
     * @return Parameter-ordered basis windows.
     */
    std::span<const Station> Samples() const noexcept {
        return samples_;
    }

private:

    /**
     * @brief Half bandwidth and factored equations in compact row order.
     */
    std::size_t         band_ = 0;
    std::vector<double> matrix_;

    /**
     * @brief Basis windows shared by all lines of the same direction.
     */
    std::vector<Station> samples_;
};

/**
 * @brief Restores exactly collapsed source rows in the refit.
 * @param source Original polynomial tensor.
 * @param fit Fitted tensor on the same parameter box.
 */
void RestorePoles(const Tensor& source, Tensor& fit) {
    const auto index = [](const Tensor& net, unsigned d, unsigned end, std::size_t i) {
        const auto fixed = (net.basis_[1 - d].Count() - 1) * end;
        return (d ? fixed : i) + net.basis_[0].Count() * (d ? i : fixed);
    };
    for (unsigned d : {1u, 0u}) {
        for (unsigned end : {0u, 1u}) {
            const auto p        = source.controls_[index(source, d, end, 0)];
            bool       constant = true;
            for (std::size_t i = 1; i < source.basis_[d].Count(); ++i) {
                if (source.controls_[index(source, d, end, i)] != p) {
                    constant = false;
                    break;
                }
            }
            if (constant) {
                for (std::size_t i = 0; i < fit.basis_[d].Count(); ++i) {
                    fit.controls_[index(fit, d, end, i)] = p;
                }
            }
        }
    }
}
}

/**
 * @brief Constructs a clamped uniform space on the original parameter interval.
 * @param range Finite increasing parameter interval.
 * @param degree Requested polynomial degree.
 * @param spans Number of nonempty uniform spans.
 * @return Placed basis or no value on an invalid or collapsed interval.
 */
std::optional<Basis> RefitSpace(glm::dvec2 range, unsigned degree, std::size_t spans) {
    const auto length = range.y - range.x;
    if (!degree || degree > Basis::MaxDegree() || !spans || spans > 4096 - degree ||
        !(length > 0.) || !std::isfinite(length)) {
        return {};
    }
    std::vector<double> knots(spans + 2 * degree + 1, range.y);
    std::fill_n(knots.begin(), degree + 1, range.x);
    for (std::size_t i = 1; i < spans; ++i) {
        const auto k = range.x + length * (double(i) / double(spans));
        if (!(knots[degree + i - 1] < k && k < range.y)) {
            return {};
        }
        knots[degree + i] = k;
    }
    return Basis::Adopt(degree, std::move(knots));
}

/**
 * @brief Refits a clamped polynomial tensor by two endpoint-constrained least-squares passes.
 * @param source Valid source tensor.
 * @param target Two uniformly spaced clamped spaces on the original parameter box.
 * @return Fitted tensor or no value when the sample budget or the factorization fails.
 */
std::optional<Tensor> RefitNet(const Tensor& source, std::array<Basis, 2> target) {
    for (unsigned d = 0; d < 2; ++d) {
        const auto& space = source.basis_[d];
        if (space.Range() != target[d].Range() || space.Knots().front() != space.Range().x ||
            space.Knots().back() != space.Range().y || target[d].Count() > 4096 ||
            !target[d].IsClamped()) {
            return {};
        }
    }
    const auto nu = target[0].Count(), nv = target[1].Count(), mu = 4 * nu + 1, mv = 4 * nv + 1;
    const auto width = source.basis_[0].Count(), height = source.basis_[1].Count();
    if (mu * mv > kRefitSamples || width * height != source.controls_.size() ||
        std::ranges::any_of(source.controls_, [](auto p) { return p.w != 1.; })) {
        return {};
    }
    FitAxis u, v;
    if (!u.Prepare(source.basis_[0], target[0]) || !v.Prepare(source.basis_[1], target[1])) {
        return {};
    }
    std::vector<Point> intermediate(nu * mv);
    std::atomic<bool>  ok = true;

    /*
     * Contract V before U, as in N_SrfEvalPt. Each worker stores only the
     * active column and its U fit, never the entire sampled surface.
     */
    ForRows(mv, std::max<std::size_t>(1, 8192 / mu), [&](std::size_t first, std::size_t last) {
        std::array<Point, Basis::MaxDegree() + 1> column;
        std::vector<Point>                        line(mu), row(nu);
        for (auto j = first; j < last; ++j) {
            const auto& b        = v.Samples()[j];
            std::size_t computed = 0;
            for (std::size_t i = 0; i < mu; ++i) {
                const auto& a = u.Samples()[i];
                Point       sum(0.);
                for (unsigned k = 0; k <= source.basis_[0].Degree(); ++k) {
                    const auto x = a.source_ + k;
                    if (x >= computed) {
                        Point value(0.);
                        for (unsigned l = 0; l <= source.basis_[1].Degree(); ++l) {
                            value +=
                                b.values_[l] * Point(source.controls_[x + width * (b.source_ + l)]);
                        }
                        column[x % column.size()] = value;
                    }
                    sum += a.values_[k] * column[x % column.size()];
                }
                computed = a.source_ + source.basis_[0].Degree() + 1;
                line[i]  = sum;
            }
            if (!u.Solve(line, row)) {
                ok = false;
                return;
            }
            for (std::size_t i = 0; i < nu; ++i) {
                intermediate[i * mv + j] = row[i];
            }
        }
    });
    if (!ok) {
        return {};
    }
    Tensor result{std::move(target), std::vector<glm::dvec4>(nu * nv)};
    ForRows(nu, std::max<std::size_t>(1, 8192 / mv), [&](std::size_t first, std::size_t last) {
        std::vector<Point> row(nv);
        for (auto i = first; i < last; ++i) {
            if (!v.Solve(std::span(intermediate).subspan(i * mv, mv), row)) {
                ok = false;
                return;
            }
            for (std::size_t j = 0; j < nv; ++j) {
                result.controls_[i + j * nu] = glm::dvec4(row[j], 1.);
            }
        }
    });
    if (!ok) {
        return {};
    }
    RestorePoles(source, result);
    return result;
}
}

}
