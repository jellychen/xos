/**
 * @file variable-velocity.cc
 * @brief Compares offset tangent formation and the projected derivative separately.
 */

#include "solid/query/drop-jet.h"

#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using XOS::TS::Solid::SurfaceJet;
using XOS::TS::Solid::Detail::DropJet;
using Point = glm::dvec3;

/**
 * @brief Reads one Cartesian triple from a captured call.
 * @param p Input vector after extraction.
 * @return True when the complete vector was read.
 */
bool Read(Point& p) {
    return bool(std::cin >> p.x >> p.y >> p.z);
}

/**
 * @brief Writes the projection result without rounding away subnormal velocities.
 * @param rate UV velocity, absent on projection failure.
 */
void Write(std::optional<glm::dvec2> rate) {
    if (rate) {
        std::cout << rate->x << ' ' << rate->y;
    } else {
        std::cout << "refused refused";
    }
}

/**
 * @brief Checks the regular plane, zero offset, invalid data and pole branches.
 * @return True when unsupported offsets and invalid data are rejected.
 */
bool Smoke() {
    SurfaceJet base;
    base.du_        = {1., 0., 0.};
    base.dv_        = {0., 1., 0.};
    base.duu_       = {0., 0., 2.};
    const auto pair = DropJet::OffsetTangents(base, .25);
    if (!pair || (*pair)[0] != Point(.5, 0., 0.) || (*pair)[1] != base.dv_) {
        return false;
    }
    const auto invalid = std::numeric_limits<double>::infinity();
    if (DropJet::Velocity(base.du_, base.dv_, Point(invalid)) ||
        DropJet::OffsetTangents(base, invalid)) {
        return false;
    }
    base.dv_ = {};
    return !DropJet::OffsetTangents(base, .25) && DropJet::OffsetTangents(base, 0.);
}

}

/**
 * @brief Replays captured surface jets or direct tangent triples.
 * @param argc Argument count.
 * @param argv Optional --vectors selects only the linear solve.
 * @return Zero for complete streams and passing smoke checks.
 */
int main(int argc, char** argv) {
    const bool vectors = argc == 2 && std::string_view(argv[1]) == "--vectors";
    if ((argc != 1 && !vectors) || !Smoke()) {
        return 1;
    }
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    Point direction, u, v;
    if (vectors) {
        while (Read(u)) {
            if (!Read(v) || !Read(direction)) {
                return 1;
            }
            Write(DropJet::Velocity(u, v, direction));
            std::cout << '\n';
        }
    } else {
        double distance;
        while (std::cin >> distance) {
            SurfaceJet base;
            for (auto* p :
                 {&direction,
                  &u,
                  &v,
                  &base.point_,
                  &base.du_,
                  &base.dv_,
                  &base.duu_,
                  &base.duv_,
                  &base.dvv_}) {
                if (!Read(*p)) {
                    return 1;
                }
            }
            Write(DropJet::Velocity(u, v, direction));
            const auto pair = DropJet::OffsetTangents(base, distance);
            if (!pair) {
                std::cout << " refused\n";
                continue;
            }
            for (const auto& p : *pair) {
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
            std::cout << ' ';
            Write(DropJet::Velocity((*pair)[0], (*pair)[1], direction));
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
