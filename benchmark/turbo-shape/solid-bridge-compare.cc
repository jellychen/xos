/**
 * @file solid-bridge-compare.cc
 * @brief Replays held bridge requests and emits every tensor control, knot and gap.
 */

#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec3;
using Pair  = std::array<Point, 2>;

/**
 * @brief Reads one independent blend request from the reference stream.
 * @param in Dimensions, arguments and ordered point lists.
 * @return Tensor sheet or an explicit refusal.
 */
std::optional<BridgeSheet> Replay(std::istream& in) {
    const auto vector = [&]() {
        Point p{};
        in >> p.x >> p.y >> p.z;
        return p;
    };
    const auto box = [&]() {
        const auto origin = vector();
        return HeldKernel::Hold(Box(vector(), origin)).value();
    };
    const auto a = box(), b = box();
    unsigned   first{}, last{}, count{};
    glm::dvec2 crown{};
    in >> first >> last >> crown.x >> crown.y >> count;
    const auto pair = [&]() -> std::optional<Pair> {
        unsigned enabled{};
        in >> enabled;
        Pair points{vector(), vector()};
        if (enabled) {
            return points;
        }
        return {};
    };
    const auto align = pair(), seam = pair();
    const auto picks = [&]() {
        unsigned n{};
        in >> n;
        if (n > 10001) {
            throw std::runtime_error("Invalid pick stream");
        }
        std::vector<Point> result(n);
        for (auto& p : result) {
            p = vector();
        }
        return result;
    };
    const auto left = picks(), right = picks();
    if (!in) {
        throw std::runtime_error("Incomplete bridge replay");
    }
    return HeldKernel::BlendBetween(
        a,
        left,
        b,
        right,
        {Continuity(first), Continuity(last)},
        crown,
        align,
        seam,
        count,
        BridgeMethod::STATIONS);
}

/**
 * @brief Verifies failure paths not expressible in finite numeric input rows.
 */
void Check() {
    const auto       box = HeldKernel::Hold(Box({10., 8., 3.})).value();
    const std::array picks{Point(10., 4., 3.)};
    const std::array orders{Continuity::G2, Continuity::G1};
    const auto       other = HeldKernel::Hold(Box({10., 8., 3.}, {20., 0., 1.})).value();
    const std::array right{Point(20., 4., 4.)};
    const auto       nan = std::numeric_limits<double>::quiet_NaN();
    const std::array bad{Point(nan)};
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            const auto sheet =
                HeldKernel::BlendBetween(box, picks, other, right, {Continuity(i), Continuity(j)})
                    .value();
            for (unsigned side = 0; side < 2; ++side) {
                for (unsigned k = 0; k <= 32; ++k) {
                    const auto jet = sheet.surface_.Partials(k / 32., double(side)).value();
                    if (std::abs(jet[0][0].x - (10. + 10. * side)) > 1e-12 ||
                        std::abs(jet[0][0].z - (3. + side)) > 1e-12) {
                        throw std::runtime_error("Incorrect boundary position");
                    }
                    for (unsigned order = 1; order <= (side ? j : i); ++order) {
                        if (std::abs(jet[0][order].z) > 1e-7) {
                            throw std::runtime_error("Incorrect contact order");
                        }
                    }
                }
            }
        }
    }
    const std::array second{Continuity::G2, Continuity::G2};
    const auto       sheet   = HeldKernel::BlendBetween(box, picks, other, right, second).value();
    const auto&      basis   = sheet.surface_.ControlNet()->basis_;
    const auto       quarter = sheet.surface_.Partials(0., .25).value()[0][0];
    if (basis[0].Degree() != 1 || basis[1].Degree() != 5 ||
        glm::distance(quarter, Point(12.507305999187633, 0., 3.103515625)) > 1.e-12) {
        throw std::runtime_error("Incorrect planar blend section");
    }

    const auto       shifted = HeldKernel::Hold(Box({10., 8., 3.}, {20., 4., 1.})).value();
    const std::array end{Point(20., 8., 4.)};
    const auto       oblique = HeldKernel::BlendBetween(box, picks, shifted, end, second).value();
    const auto       start   = oblique.surface_.Partials(0., 0.).value()[0][1];
    if (glm::distance(start, Point(10.043010951179795, 4.017204380471917, 0.)) > 1.e-12) {
        throw std::runtime_error("Incorrect oblique tangent speed");
    }

    if (!HeldKernel::BlendBetween(box, picks, other, right, orders) ||
        HeldKernel::BlendBetween(box, bad, other, right, orders) ||
        HeldKernel::BlendBetween(box, picks, other, right, orders, {nan, 0.}) ||
        HeldKernel::BlendBetween(
            box, picks, other, right, orders, {}, Pair{Point(nan), Point(0.)}) ||
        HeldKernel::BlendBetween(
            box, picks, other, right, orders, {}, {}, Pair{Point(0.), Point(nan)}) ||
        HeldKernel::BlendBetween(
            box,
            picks,
            other,
            right,
            orders,
            {},
            {},
            Pair{Point(10., 0., 3.), Point(20., 8., 4.)})) {
        throw std::runtime_error("Invalid bridge result");
    }
}

}

/**
 * @brief Writes the original station-independent U-fast tensor representation.
 * @return Zero for a complete replay.
 */
int main() {
    Check();
    std::cout << std::scientific << std::setprecision(17);
    for (std::string row; std::getline(std::cin, row);) {
        std::istringstream in(row);
        const auto         made = Replay(in);
        if (!made) {
            std::cout << "refused\n";
            continue;
        }
        const auto& net = *made->surface_.ControlNet();
        std::cout << net.basis_[0].Degree() << ' ' << net.basis_[1].Degree() << ' ' << made->gap_;
        for (const auto& space : net.basis_) {
            for (auto knot : space.Knots()) {
                std::cout << ' ' << knot;
            }
        }
        for (auto p : net.controls_) {
            if (p.w != 1.) {
                throw std::runtime_error("Unexpected weight");
            }
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        std::cout << '\n';
    }
}
