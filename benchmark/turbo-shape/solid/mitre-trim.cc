/**
 * @file mitre-trim.cc
 * @brief Isolates generator conversion by supplying only the reference V intervals.
 * @details The production chart comparison runs separately and never receives these bounds.
 */

#include "solid/blend/fillet-roll.h"
#include "solid/blend/rail-box.h"

#include <array>
#include <iomanip>
#include <iostream>

/**
 * @brief Constructs both native stock rolls and emits the clipped homogeneous control nets.
 * @return Nonzero for malformed stock, invalid intervals or a failed fit.
 */
int main() {
    using namespace XOS::TS::Solid::Detail;

    std::cout << std::setprecision(17);
    unsigned id;
    while (std::cin >> id) {
        glm::dvec3                size;
        std::array<glm::dvec3, 2> picks;
        std::array<double, 2>     radii;
        std::cin >> size.x >> size.y >> size.z;
        for (unsigned i = 0; i < 2; ++i) {
            auto& p = picks[i];
            std::cin >> p.x >> p.y >> p.z >> radii[i];
        }
        if (!std::cin) {
            return 1;
        }
        const auto rails = RailBox::Solve(size, picks, radii);
        if (!rails) {
            return 1;
        }
        for (unsigned i = 0; i < 2; ++i) {
            double low, high;
            if (!(std::cin >> low >> high)) {
                return 1;
            }
            const auto& rail = (*rails)[i];
            const auto  roll = FilletRoll::Create(rail.centers_, rail.first_, rail.second_);
            if (!roll) {
                return 1;
            }
            const auto  surface = roll->chart_.Trim(low, high);
            const auto* net     = surface.ControlNet();
            if (!net || net->controls_.size() != 6 ||
                net->basis_[1].Range() != glm::dvec2(low, high)) {
                return 1;
            }
            std::cout << id << ' ' << (radii[i] > radii[1 - i] ? 5 : 4);
            for (const auto& p : net->controls_) {
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
