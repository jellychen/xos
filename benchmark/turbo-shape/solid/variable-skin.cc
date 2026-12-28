/**
 * @file variable-skin.cc
 * @brief Replays native skin refinement and constrained removal on independent inputs.
 */

#include "variable-reader.h"
#include "solid/blend/variable-knots.h"
#include "solid/surface/surface.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>

namespace {

using namespace XOS::TS::Solid;
using namespace VariableTests;

/**
 * @brief Compares the full binary representation, including signed zero.
 * @param a Local scalar.
 * @param b Native scalar.
 * @return True for identical bits.
 */
bool Same(double a, double b) noexcept {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

/**
 * @brief Checks a one-ULP split, unequal runs and refusal at a clamped endpoint.
 * @return True when all independent checks pass.
 */
bool CheckRuns() {
    using Detail::VariableInsertions;
    const auto          next = std::nextafter(.5, 1.);
    const std::array    inside{0., 0., 0., 0., next, 1., 1., 1., 1.};
    const std::array    rail{0., 0., 0., 0., .5, .5, .5, 1., 1., 1., 1.};
    const std::array    empty{0., 0., 0., 0., 1., 1., 1., 1.};
    const std::array    end{0., 0., 0., 0., std::nextafter(1., 0.), 1., 1., 1., 1.};
    std::vector<double> a, b;
    const std::array    copies{.5, .5};
    return VariableInsertions(inside, rail, a, b) && std::ranges::equal(a, copies) && b.empty() &&
           VariableInsertions(rail, inside, a, b) && a.empty() && std::ranges::equal(b, copies) &&
           VariableInsertions(empty, empty, a, b) && a.empty() && b.empty() &&
           !VariableInsertions(end, empty, a, b) && !VariableInsertions(empty, end, a, b) &&
           !VariableInsertions({}, rail, a, b) && !VariableInsertions(inside, rail, a, a);
}

/**
 * @brief Reads one insertion or rail list after its count.
 * @param count Number of entries.
 * @return Ordered parameters.
 */
std::vector<double> Read(std::size_t count) {
    if (count > 65536) {
        std::cin.setstate(std::ios::failbit);
        return {};
    }
    std::vector<double> values(count);
    for (auto& value : values) {
        std::cin >> value;
    }
    return values;
}

/**
 * @brief Reads a native control net with U varying fastest.
 * @return Validated tensor or an empty handle on malformed input.
 */
Surface Net() {
    auto u = ReadBasis(), v = ReadBasis();
    if (!u || !v) {
        return {};
    }
    auto poles = ReadPoles(u->Count() * v->Count());
    return Surface::Nurbs(Tensor{
        {std::move(*u), std::move(*v)},
        std::move(poles)
    });
}

/**
 * @brief Checks both refinement lists and every output scalar of one in-place sweep.
 * @param count Interpolation knot count.
 * @return False for an incomplete record.
 */
bool Replay(std::size_t count) {
    const auto inside = Read(count);
    std::cin >> count;
    const auto expectedInner = Read(count);
    std::cin >> count;
    const auto expectedOuter = Read(count);
    std::cin >> count;
    const auto rail   = Read(count);
    const auto source = Net();
    double     tolerance;
    std::cin >> tolerance;
    const auto expected = Net();
    if (!std::cin || !source || !expected) {
        return false;
    }

    std::vector<double> inner, outer, merged;
    const bool          match = Detail::VariableInsertions(inside, rail, inner, outer) &&
                       std::ranges::equal(inner, expectedInner, Same) &&
                       std::ranges::equal(outer, expectedOuter, Same);
    std::ranges::merge(inner, inside, std::back_inserter(merged));
    const auto  knots  = source.ControlNet()->basis_[0].Knots();
    const auto  result = source.RemoveKnotsConstrained(tolerance, rail, {}, 0);
    const auto* net    = result.ControlNet();
    const auto& ref    = *expected.ControlNet();
    const bool  space  = net &&
                       std::ranges::equal(net->basis_[0].Knots(), ref.basis_[0].Knots(), Same) &&
                       std::ranges::equal(net->basis_[1].Knots(), ref.basis_[1].Knots(), Same);
    const bool poles =
        net && std::ranges::equal(net->controls_, ref.controls_, [](const auto& a, const auto& b) {
            return Same(a.x, b.x) && Same(a.y, b.y) && Same(a.z, b.z) && Same(a.w, b.w);
        });
    std::cout << expectedInner.size() << ' ' << expectedOuter.size() << ' ' << knots.size() << ' '
              << ref.basis_[0].Knots().size() << ' ' << ref.controls_.size() << ' ' << match << ' '
              << std::ranges::equal(merged, knots, Same) << ' ' << space << ' ' << poles << '\n';
    return true;
}

}

/**
 * @brief Preserves model boundaries, including models that never reach the skin fitter.
 * @return Nonzero for malformed input.
 */
int main() {
    if (!CheckRuns()) {
        return 1;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    while (std::cin >> std::ws && !std::cin.eof()) {
        std::size_t value;
        if (std::cin.peek() == 'i') {
            std::string tag;
            if (!(std::cin >> tag >> value) || tag != "id") {
                return 1;
            }
            std::cout << tag << ' ' << value << '\n';
        } else if (!(std::cin >> value) || !Replay(value)) {
            return 1;
        }
    }
    return std::cin.bad();
}
