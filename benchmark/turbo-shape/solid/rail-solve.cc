/**
 * @file rail-solve.cc
 * @brief Exercises the production box solver using stock dimensions and picks only.
 */

#include "rail-stock.h"

#include "solid/blend/rail-box.h"

#include <iomanip>
#include <limits>

namespace {

using RailStock::Require;
using XOS::TS::Solid::Detail::RailBox;
using Point = glm::dvec3;

/**
 * @brief Rejects degenerate stock, invalid radii, skew or parallel edges and off-center picks.
 */
void InvalidInputs() {
    const Point  size(8., 10., 12.), a(4., 0., 0.), b(0., 5., 0.);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    Require(bool(RailBox::Solve(size, {a, b}, {1., 2.})));
    for (double value : {-1., 0., nan, inf}) {
        Require(!RailBox::Solve({value, 10., 12.}, {a, b}, {1., 2.}));
        Require(!RailBox::Solve(size, {a, b}, {1., value}));
        Require(!RailBox::Solve(size, {a, b}, {value, 2.}));
    }
    Require(!RailBox::Solve(size, {a, b}, {2., 2.}));
    Require(!RailBox::Solve(size, {a, b}, {8., 2.}));
    for (Point bad :
         {a,
          Point(0.),
          Point(4., 10., 0.),
          Point(0., 5., 12.),
          Point(4., 5., 0.),
          Point(0., 4., 0.),
          Point(0., 5., nan)}) {
        Require(!RailBox::Solve(size, {a, bad}, {1., 2.}));
    }
}

}

/**
 * @brief Prints six ordered Cartesian endpoints for each requested edge.
 * @return Zero on success, nonzero on an unexpected rejection or malformed input.
 */
int main() {
    InvalidInputs();
    std::cout << std::setprecision(17);
    unsigned id;
    while (std::cin >> id) {
        unsigned kind, mode, offset, count;
        Point    size;
        Require(bool(std::cin >> kind >> size.x >> size.y >> size.z >> mode >> offset >> count));
        Require(kind == 5 && mode == 1 && offset == 0 && count == 2);
        std::array<Point, 2>  picks;
        std::array<double, 2> radii;
        for (int i = 0; i < 2; ++i) {
            auto& p = picks[i];
            Require(bool(std::cin >> p.x >> p.y >> p.z >> radii[i]));
        }
        const auto result = RailBox::Solve(size, picks, radii);
        if (!result) {
            std::cerr << "rejected " << id << '\n';
            return 1;
        }
        for (int i = 0; i < 2; ++i) {
            const auto& rail = (*result)[i];
            std::cout << id << ' ' << radii[i];
            for (const auto* line : {&rail.centers_, &rail.first_, &rail.second_}) {
                for (auto p : *line) {
                    std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
                }
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
