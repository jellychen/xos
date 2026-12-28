/**
 * @file intersection-trace.cc
 * @brief Replays regular surface intersections from corrected native stations.
 */

#include "solid/query/intersection-trace.h"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Tests strict short-trace and short-tail boundaries independently of native fixtures.
 * @return True when rejected inputs and contact classifications match the contract.
 */
bool Smoke() {
    using Kind = IntersectionTrace::Kind;
    std::array<IntersectionStation, 3> samples{};
    for (unsigned i = 0; i < 3; ++i) {
        samples[i].parameter_ = i * 10.;
        samples[i].point_.x   = i;
        samples[i].tangent_.x = 1.;
    }
    if (IntersectionTrace::Build(samples, 1.) || IntersectionTrace::Build({}, 0.)) {
        return false;
    }
    samples[2].parameter_ = 11.;
    samples[1].deviation_ = .5;
    const auto keep       = IntersectionTrace::Build(samples, .5);
    if (!keep || keep->kind_ != Kind::NEAR_TANGENT || keep->edge_.Controls().size() != 7 ||
        keep->deviation_ != .5) {
        return false;
    }
    samples[2].parameter_ = 10.5;
    const auto merged     = IntersectionTrace::Build(samples, .5);
    const auto tangent    = IntersectionTrace::Build(samples, .5, true);
    if (!merged || merged->kind_ != Kind::CROSSING || merged->edge_.Controls().size() != 4 ||
        merged->deviation_ != 0. || !tangent || tangent->kind_ != Kind::TANGENT) {
        return false;
    }
    samples[0].velocity_[0] = {4.e11, 3.};
    const auto scaled       = IntersectionTrace::Build(samples, .5);
    if (!scaled || scaled->trims_[0].Controls()[1].y != 31.5) {
        return false;
    }
    samples[2].parameter_ = 10.;
    if (IntersectionTrace::Build(samples, .5)) {
        return false;
    }
    samples[2].parameter_ = 11.;
    samples[0].uv_[1].x   = std::numeric_limits<double>::quiet_NaN();
    return !IntersectionTrace::Build(samples, .5);
}

/**
 * @brief Writes the full knot vector and all homogeneous control points.
 * @param curve Spatial or planar spline, in march order.
 */
void Emit(const Curve& curve) {
    const auto knots = curve.Space().Knots();
    std::cout << curve.Space().Degree() << ' ' << knots.size();
    for (double k : knots) {
        std::cout << ' ' << k;
    }
    for (const auto& p : curve.Controls()) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
    }
    std::cout << '\n';
}

}

/**
 * @brief Reads one ordered trace at a time and emits all three curves.
 * @return Zero after a successful smoke test and a complete input stream.
 */
int main() {
    if (!Smoke()) {
        return 1;
    }
    std::cout << std::setprecision(17);
    unsigned count;
    while (std::cin >> count) {
        double tolerance;
        bool   tangent;
        if (count > Basis::MaxKnots() || !(std::cin >> tolerance >> tangent)) {
            return 1;
        }
        std::vector<IntersectionStation> samples(count);
        for (auto& p : samples) {
            std::cin >> p.parameter_ >> p.point_.x >> p.point_.y >> p.point_.z >> p.tangent_.x >>
                p.tangent_.y >> p.tangent_.z;
            for (unsigned i = 0; i < 2; ++i) {
                std::cin >> p.uv_[i].x >> p.uv_[i].y >> p.velocity_[i].x >> p.velocity_[i].y;
            }
            if (!(std::cin >> p.deviation_ >> p.angle_)) {
                return 1;
            }
        }
        const auto trace = IntersectionTrace::Build(samples, tolerance, tangent);
        if (!trace) {
            std::cout << "refused\n";
            continue;
        }
        std::cout << "output " << trace->deviation_ << ' ' << static_cast<unsigned>(trace->kind_)
                  << '\n';
        Emit(trace->edge_);
        for (const auto& trim : trace->trims_) {
            Emit(trim);
        }
    }
    return std::cin.eof() ? 0 : 1;
}
