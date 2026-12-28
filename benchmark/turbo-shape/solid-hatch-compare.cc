/**
 * @file solid-hatch-compare.cc
 * @brief Checks analytic fixtures and replays hatch.py inputs using exact binary64 words.
 */

#include <solid/sketch/hatch/hatching.h>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Clock = std::chrono::steady_clock;
using Point = glm::dvec2;

/**
 * @brief Builds a square centred at the origin.
 * @param r Half the edge length.
 * @return Four connected sides.
 */
std::array<SketchSegment, 4> Square(double r) {
    const Point a{-r, -r}, b{r, -r}, c{r, r}, d{-r, r};
    return {
        PlanarLine{a, b},
        PlanarLine{b, c},
        PlanarLine{c, d},
        PlanarLine{d, a}
    };
}

/**
 * @brief Checks geometry independently of the reference program.
 * @return True for exact clips, open boundaries and transactional refusals.
 */
bool Fixtures() {
    const auto                       outer = Square(3.), hole = Square(1.);
    const std::array<ProfileLoop, 1> holes{hole};
    const ProfileRegion              region{outer, holes};
    std::array<HatchFamily, 1>       families{};
    std::string_view                 error  = "not cleared";
    const auto                       result = Hatching::ClipLineFamily(families, region, &error);
    std::vector<HatchMark>           expected;
    for (int y = -2; y <= 2; ++y) {
        if (std::abs(y) == 2) {
            expected.emplace_back(PlanarLine{
                Point{-3., y},
                Point{ 3., y}
            });
        } else {
            expected.emplace_back(PlanarLine{
                Point{-3., y},
                Point{-1., y}
            });
            expected.emplace_back(PlanarLine{
                Point{1., y},
                Point{3., y}
            });
        }
    }
    if (!result || !error.empty() || *result != expected) {
        return false;
    }
    families[0].dashes_  = {0., -1.};
    families[0].delta_y_ = -8.;
    const auto dots      = Hatching::ClipLineFamily(families, region);
    if (!dots || *dots != std::vector<HatchMark>{
                              Point{-2., 0.},
                              Point{ 2., 0.}
    }) {
        return false;
    }
    const auto disk = Hatching::DotRegion({}, 4.);
    if (!disk || Hatching::DotRegion({1.e20, 1.}, 1.) || Hatching::DotRegion({}, -1.)) {
        return false;
    }
    families[0].dashes_.clear();
    families[0].delta_y_ = 2.;
    const auto chord     = Hatching::ClipLineFamily(families, ProfileRegion{*disk});
    if (!chord || *chord != std::vector<HatchMark>{
                                PlanarLine{Point{-2., 0.}, Point{2., 0.}}
    }) {
        return false;
    }
    std::array<HatchFamily, 2> over{};
    over[1].delta_y_ = 1.e-5;
    if (Hatching::ClipLineFamily(over, region, &error) ||
        error != "candidate line budget exhausted") {
        return false;
    }
    over[1].dashes_ = {0., -0.};
    return !Hatching::ClipLineFamily(over, region, &error) &&
           error == "a nonempty dash sequence must have a positive finite period" &&
           Hatching::ClipLineFamily(std::span(over).first(1), region, &error) == result &&
           error.empty();
}

/**
 * @brief Reads an unsigned field.
 * @return Integer field or exception on a malformed test.
 */
std::uint64_t Count() {
    std::uint64_t n;
    if (!(std::cin >> n)) {
        throw std::runtime_error("missing input word");
    }
    return n;
}

/**
 * @brief Decodes a double without normalizing signed zero or special values.
 * @return Original value.
 */
double Number() {
    return std::bit_cast<double>(Count());
}

/**
 * @brief Reads both coordinates in file order.
 * @return Decoded point.
 */
Point ReadPoint() {
    return {Number(), Number()};
}

/**
 * @brief Reads a tagged drawing primitive.
 * @return Owned sketch segment.
 */
SketchSegment Segment() {
    char kind{};
    std::cin >> kind;
    switch (kind) {
    case 'L': return PlanarLine{ReadPoint(), ReadPoint()};
    case 'A': return CircularArc{ReadPoint(), Number(), Number(), Number()};
    case 'C': return PlanarCubic{ReadPoint(), ReadPoint(), ReadPoint(), ReadPoint()};
    case 'Q': return ConicSegment{ReadPoint(), ReadPoint(), ReadPoint(), Number()};
    default:  throw std::runtime_error("invalid segment");
    }
}

/**
 * @brief Reads one contour.
 * @return Storage kept alive for the entire clip.
 */
std::vector<SketchSegment> Boundary() {
    std::vector<SketchSegment> loop(Count());
    for (auto& edge : loop) {
        edge = Segment();
    }
    return loop;
}

/**
 * @brief Writes all bits of a single field.
 * @param v Double field.
 */
void Write(double v) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(v);
}

/**
 * @brief Writes a point in XY order.
 * @param p Point on a mark or a circle.
 */
void Write(Point p) {
    Write(p.x);
    Write(p.y);
}

/**
 * @brief Times disk creation and emits both directed arcs.
 * @return Elapsed time excluding transport.
 */
Clock::duration Disk() {
    const auto at      = ReadPoint();
    const auto width   = Number();
    const auto begin   = Clock::now();
    const auto result  = Hatching::DotRegion(at, width);
    const auto elapsed = Clock::now() - begin;
    if (!result) {
        std::cout << "N";
    } else {
        std::cout << "A";
        for (const auto& seg : *result) {
            const auto& arc = std::get<CircularArc>(seg);
            Write(arc.center_);
            Write(arc.radius_);
            Write(arc.start_);
            Write(arc.sweep_);
        }
    }
    return elapsed;
}

/**
 * @brief Times one complete clip and emits its marks in production order.
 * @return Elapsed time excluding transport.
 */
Clock::duration Clip() {
    std::vector<HatchFamily> families(Count());
    for (auto& f : families) {
        f.angle_   = Number();
        f.origin_  = ReadPoint();
        f.delta_x_ = Number();
        f.delta_y_ = Number();
        f.dashes_.resize(Count());
        for (auto& v : f.dashes_) {
            v = Number();
        }
    }
    const auto                              outer = Boundary();
    std::vector<std::vector<SketchSegment>> storage(Count());
    std::vector<ProfileLoop>                holes;
    for (auto& loop : storage) {
        loop = Boundary();
        holes.emplace_back(loop);
    }
    std::string_view error;
    const auto       begin   = Clock::now();
    const auto       result  = Hatching::ClipLineFamily(families, {outer, holes}, &error);
    const auto       elapsed = Clock::now() - begin;
    if (!result) {
        std::cout << "E " << error;
    } else {
        std::cout << "M " << result->size();
        for (const auto& mark : *result) {
            if (const auto* line = std::get_if<PlanarLine>(&mark)) {
                std::cout << " L";
                Write((*line)[0]);
                Write((*line)[1]);
            } else {
                std::cout << " P";
                Write(std::get<Point>(mark));
            }
        }
    }
    return elapsed;
}
}

/**
 * @brief Runs analytic checks followed by any supplied comparison stream.
 * @return Nonzero for broken fixtures or invalid input.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (!Fixtures()) {
        std::cerr << "independent hatch fixture failed\n";
        return 1;
    }
    Clock::duration elapsed{};
    std::uint64_t   id;
    while (std::cin >> id) {
        char op{};
        if (!(std::cin >> op) || (op != 'H' && op != 'D')) {
            return 2;
        }
        std::cout << id << ' ';
        elapsed += op == 'D' ? Disk() : Clip();
        std::cout << '\n';
    }
    std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    return std::cin.eof() ? 0 : 3;
}
