/**
 * @file bridge-local.cc
 * @brief Evaluates two top rails with the same longitudinal orientation as the native driver.
 */
#include "solid/held/held-kernel.h"
#include <array>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Builds one box with the requested top rail.
 * @param start First station.
 * @param length Rail length.
 * @param axis Direction across the bridge.
 * @param maximum Whether the rail is on the upper coordinate side.
 * @return Retained stock.
 */
HeldBody Stock(Point start, double length, unsigned axis, bool maximum) {
    const auto  offset = maximum ? 3. : 0.;
    const Point bottom = start - Point(axis ? 0. : offset, axis ? offset : 0., 2.);
    return HeldKernel::Hold(Box({axis ? length : 3., axis ? 3. : length, 2.}, bottom)).value();
}

/**
 * @brief Builds the second tilted box with a prescribed top support.
 * @param p First top station.
 * @param length Rail length.
 * @param u Unit tangent across the top.
 * @param v Unit tangent along the rail.
 * @return Retained box.
 */
HeldBody Skew(Point p, double length, Point u, Point v) {
    const auto           n = glm::normalize(glm::cross(u, v));
    const std::array     top{p, p + 3. * u, p + 3. * u + length * v, p + length * v};
    std::array<Point, 8> corners{};
    for (unsigned i = 0; i < 4; ++i) {
        corners[i]     = top[i] - 2. * n;
        corners[i + 4] = top[i];
    }
    std::array<PlanarFace, 6> sides{};
    for (unsigned i = 0; i < 4; ++i) {
        const auto j    = (i + 1) % 4;
        sides[i].outer_ = {i, j, j + 4, i + 4};
    }
    sides[4].outer_ = {3, 2, 1, 0};
    sides[5].outer_ = {4, 5, 6, 7};
    sides[5].plane_ = PlaneForm{p, u, v};
    return HeldKernel::Hold(Body::FromFaces(corners, sides)).value();
}

/**
 * @brief Prints knot vectors and U-major control rows.
 * @param net Surface control net.
 */
void Net(const Tensor& net) {
    for (unsigned i = 0; i < 2; ++i) {
        std::cout << "\n" << (i == 0 ? "U" : "V");
        for (double t : net.basis_[i].Knots()) {
            std::cout << ' ' << t;
        }
    }
    const auto count = net.basis_[0].Count();
    for (std::size_t i = 0; i < count; ++i) {
        std::cout << "\nP " << i;
        for (std::size_t j = i; j < net.controls_.size(); j += count) {
            const auto c = net.controls_[j];
            if (c.w != 1.) {
                throw std::runtime_error("Unexpected rational bridge");
            }
            std::cout << ' ' << c.x << ' ' << c.y << ' ' << c.z;
        }
    }
}

/**
 * @brief Writes the same unit-square positions and transverse derivatives as the native driver.
 * @param surface Completed sheet.
 */
void Sample(const Surface& surface) {
    const auto& net = *surface.ControlNet();
    std::cout << " ok " << net.basis_[0].Degree() << ' ' << net.basis_[1].Degree() << ' '
              << net.basis_[0].Count() << ' ' << net.basis_[1].Count() << " 0";
    for (unsigned i = 0; i <= 8; ++i) {
        for (unsigned j = 0; j <= 8; ++j) {
            const auto jet = surface.Partials(i / 8., j / 8.).value();
            for (unsigned k = 0; k <= ((j == 0 || j == 8) ? 3u : 0u); ++k) {
                const auto p = jet[0][k];
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
        }
    }
}

}

/**
 * @brief Runs equal contact orders with zero crown and explicitly matched starts.
 * @param argc Argument count.
 * @param argv Optional --support, --skew, --net or --stations flags.
 * @return Zero for a complete input.
 */
int main(int argc, char** argv) {
    bool net = false, skew = false, support = false;
    auto method = BridgeMethod::AUTOMATIC;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--support") {
            support = true;
        } else if (option == "--skew") {
            skew = true;
        } else if (option == "--net") {
            net = true;
        } else if (option == "--stations") {
            method = BridgeMethod::STATIONS;
        } else {
            return 1;
        }
    }
    std::cout << std::setprecision(17);
    unsigned id, order, count, axis;
    Point    p, q;
    double   a, b;
    while (std::cin >> id) {
        if (!(std::cin >> order >> count >> axis >> p.x >> p.y >> p.z >> a >> q.x >> q.y >> q.z >>
              b) ||
            axis > 1 || order < 1 || order > 3) {
            return 1;
        }
        const bool plus = q[axis] > p[axis];
        Point      u{}, v{};
        if (skew && (axis || !plus || !(std::cin >> u.x >> u.y >> u.z >> v.x >> v.y >> v.z))) {
            return 1;
        }
        const auto first  = Stock(p, a, axis, plus),
                   second = skew ? Skew(q, b, u, v) : Stock(q, b, axis, !plus);
        if (support) {
            if (!skew) {
                return 1;
            }
            const auto& shell = second.Native().Shell();
            const auto& plane = shell.faces_.at(5).plane_;
            std::cout << id;
            for (auto d : {shell.vertices_.at(4), shell.vertices_.at(7), plane.du_, plane.dv_}) {
                std::cout << ' ' << d.x << ' ' << d.y << ' ' << d.z;
            }
            std::cout << '\n';
            continue;
        }
        const Point      rail = axis ? Point(1., 0., 0.) : Point(0., 1., 0.);
        const std::array start{p + .5 * a * rail}, finish{q + .5 * b * (skew ? v : rail)};
        const auto       result = HeldKernel::BlendBetween(
            first,
            start,
            second,
            finish,
            {Continuity(order), Continuity(order)},
            {},
            {},
            std::array{p, q},
            count,
            method);
        std::cout << id;
        if (!result) {
            std::cout << " refused";
        } else if (net) {
            Net(*result->surface_.ControlNet());
        } else {
            Sample(result->surface_);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
