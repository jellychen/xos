/**
 * @file solid-region-compare.cc
 * @brief Replays profile and planar section queries on closed extrusion snapshots.
 */

#include <solid/solid.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>

namespace {

using namespace XOS::TS::Solid;
using UV       = glm::dvec2;
using Segments = std::vector<SketchSegment>;

/**
 * @brief Reads a closed polygon or a curved test contour.
 * @param n Vertex count or curved fixture selector.
 * @param vertices Destination polygon for extrusion.
 * @return Ordered sketch segments.
 */
Segments ReadLoop(int n, std::vector<UV>& vertices) {
    Segments segments;
    if (n <= 0) {
        double x, y, r;
        std::cin >> x >> y >> r;
        constexpr double kPi = std::numbers::pi;
        if (!n) {
            return {
                CircularArc{{x, y}, r, 0., 2. * kPi}
            };
        }
        const UV a{x, y - r}, b{x + r, y - r}, c{x + r, y + r}, e{x, y + r};
        if (n == -1) {
            return {
                PlanarLine{a, b},
                CircularArc{{x + r, y}, r, -.5 * kPi, kPi},
                PlanarLine{c, e},
                CircularArc{{x, y}, r, .5 * kPi, kPi}
            };
        }
        if (n == -2) {
            return {
                PlanarCubic{a, b, c, e},
                PlanarLine{e, a}
            };
        }
        return {
            ConicSegment{a, {x + r, y}, e, .5},
            PlanarLine{e, a}
        };
    }
    vertices.resize(n);
    for (auto& v : vertices) {
        std::cin >> v.x >> v.y;
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        segments.emplace_back(PlanarLine{vertices[i], vertices[(i + 1) % vertices.size()]});
    }
    return segments;
}

/**
 * @brief Serializes oriented rings with their hole ownership.
 * @param regions Regions in query order.
 */
void PrintRegions(const std::vector<Region>& regions) {
    std::cout << ' ' << regions.size();
    const auto print = [](const auto& ring) {
        std::cout << ' ' << ring.size();
        for (auto p : ring) {
            std::cout << ' ' << p.x << ' ' << p.y;
        }
    };
    for (const auto& region : regions) {
        std::cout << ' ' << region.holes_.size();
        print(region.outer_);
        for (const auto& hole : region.holes_) {
            print(hole);
        }
    }
}

/**
 * @brief Checks undefined geometry, collapsed offsets and unrepresentable planes.
 * @return True only when all invalid operations are refused.
 */
bool Refusals() {
    const BodyQuery empty(Body{}), box(Box(glm::dvec3(2.))), round(Cylinder(1., 2.));
    const PlaneForm singular{{}, {}, {}};
    const auto      nan = std::numeric_limits<double>::quiet_NaN();
    const std::array<SketchSegment, 1> bad{
        ConicSegment{{}, {}, {}, 0.}
    };
    const std::array<SketchSegment, 1> arc{
        CircularArc{{}, 1., 0., 2. * std::numbers::pi}
    };
    return !ClassifyRegion({bad}, {}) && !ClassifyRegion({arc}, {nan, 0.}) &&
           !RegionReachLower({bad}, {}, {1., 0.}) && !RegionReachLower({}, {}, {1., 0.}) &&
           !OffsetLoop(arc, -1.) && !RegionsOverlap({arc}, {arc}, 0.) && !empty.ParallelFaces({}) &&
           !box.ParallelFaces(singular) && !box.PlanarFacesOn({}, nan) &&
           !box.PlaneSectionRegions({}, 0.) && !round.PlaneSectionRegions({}, 1.e-6);
}

/**
 * @brief Runs one region case without publishing any modified body.
 * @param n Vertex count or curved profile code.
 * @return True for a valid fixture with intact topology.
 */
bool Replay(int n) {
    Region     region;
    const auto outer = ReadLoop(n, region.outer_);
    int        holes;
    std::cin >> holes;
    Segments inner;
    if (holes) {
        inner = ReadLoop(holes, region.holes_.emplace_back());
    }
    const ProfileLoop   hole = inner;
    const ProfileRegion profile{
        outer, {&hole, static_cast<std::size_t>(holes != 0)}
    };
    std::vector<UV> target;
    const auto      other = ReadLoop(4, target);
    UV              p, d;
    double          distance, z, h;
    PlaneForm       plane;
    auto            read = [](auto& v) { std::cin >> v.x >> v.y >> v.z; };
    std::cin >> p.x >> p.y >> d.x >> d.y >> distance >> z >> h;
    read(plane.origin_);
    read(plane.du_);
    read(plane.dv_);
    if (!std::cin) {
        return false;
    }
    const auto place     = ClassifyRegion(profile, p);
    const auto overlap   = RegionsOverlap(profile, {other}, .001);
    const auto reach     = RegionReachLower(profile, p, d);
    const auto projected = RegionReachLower(profile, p, plane, glm::dvec3(d, .75));
    const auto reverse   = RegionsOverlap({other}, profile, .001);
    if (!place || !reach || !projected || (overlap && reverse && *overlap != *reverse)) {
        return false;
    }
    std::cout << static_cast<int>(*place) << ' ' << *reach << ' ' << *projected << ' '
              << (overlap ? int(*overlap) : -1) << ' ' << (reverse ? int(*reverse) : -1) << " |";
    const auto offset = OffsetLoop(outer, distance);
    if (offset) {
        std::cout << ' ' << offset->size();
        for (const auto& segment : *offset) {
            if (!segment) {
                std::cout << " 0";
            } else if (const auto* line = std::get_if<PlanarLine>(&*segment)) {
                std::cout << " 1";
                for (auto v : *line) {
                    std::cout << ' ' << v.x << ' ' << v.y;
                }
            } else if (const auto* arc = std::get_if<CircularArc>(&*segment)) {
                std::cout << " 2 " << arc->center_.x << ' ' << arc->center_.y << ' ' << arc->radius_
                          << ' ' << arc->start_ << ' ' << arc->sweep_;
            } else {
                return false;
            }
        }
    }
    if (n <= 0) {
        std::cout << '\n';
        return true;
    }

    region.frame_.origin_.z = z;
    const auto body         = Extrude(region, h);
    if (!body || !body.Check() || !body.Shell().IsClosedManifold()) {
        return false;
    }
    const BodyQuery query(body);
    const auto      on       = query.PlanarFacesOn(plane, 1.e-6);
    const auto      parallel = query.ParallelFaces(plane);
    const auto      section  = query.PlaneSectionRegions(plane, 1.e-6);
    if (!on || !parallel) {
        return false;
    }
    std::cout << " | " << on->size();
    for (const auto& face : *on) {
        const auto v = face.outward_;
        std::cout << " | " << face.face_ << ' ' << v.x << ' ' << v.y << ' ' << v.z;
        PrintRegions(face.regions_);
    }
    std::cout << " | " << parallel->walls_ << ' ' << parallel->other_ << ' ' << parallel->tolerance_
              << ' ' << parallel->faces_.size();
    for (const auto& face : parallel->faces_) {
        std::cout << " | " << face.level_ << ' ' << face.up_;
        PrintRegions(face.regions_);
    }
    std::cout << " |";
    if (section) {
        PrintRegions(*section);
    } else {
        std::cout << " -1";
    }
    std::cout << '\n';
    return body.Shell().IsClosedManifold() && body.Check();
}

}

/**
 * @brief Processes newline separated numeric fixtures.
 * @return Zero on success, nonzero for invalid input or failed invariants.
 */
int main() {
    if (!Refusals()) {
        return 2;
    }
    std::cout << std::setprecision(17);
    std::size_t row = 0;
    int         n;
    while (std::cin >> n) {
        ++row;
        if (!Replay(n)) {
            std::cerr << "Failed region fixture " << row << '\n';
            return 3;
        }
    }
    return std::cin.eof() ? 0 : 4;
}
