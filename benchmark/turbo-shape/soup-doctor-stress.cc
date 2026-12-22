/**
 * @file soup-doctor-stress.cc
 * @brief Measures repair cost and two-way geometric errors on reproducible singular surfaces.
 */

#include <base/math/nearest.h>
#include <base/math/spatial/aabb/box-tree.h>
#ifdef TS_HAS_SOUP_ASSIST
#include <soup/doctor/assist/session.h>
#endif
#include <soup/doctor/doctor.h>
#include <soup/tess/triangulator.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::SoupDoctor;
using XOS::TS::Detail::Bounds;
using Point    = glm::dvec3;
using Ring     = std::vector<uint32_t>;
using Triangle = std::array<Point, 3>;

/**
 * @brief Names of the ten input families in deterministic round-robin order.
 */
constexpr std::array kFamilies{
    "pinch",
    "edge",
    "radial",
    "wall",
    "star-hole",
    "bipyramid",
    "nested",
    "chain",
    "seam",
    "crossing"};

/**
 * @brief Generates polygons directly, sharing only explicitly requested junctions.
 */
struct Fixture {
    /**
     * @brief Coordinates before a case-specific affine transform.
     */
    std::vector<Point> points_;

    /**
     * @brief Mixed triangle and polygon rings with outward material normals.
     */
    std::vector<Ring> faces_;

    /**
     * @brief Reuses a vertex at exactly the same coordinates when building a singularity.
     * @param point Position in the unscaled fixture.
     * @return Slot used by the new polygon.
     */
    uint32_t Vertex(Point point) {
        const auto found = std::ranges::find(points_, point);
        if (found != points_.end()) {
            return found - points_.begin();
        }

        points_.push_back(point);
        return points_.size() - 1;
    }

    /**
     * @brief Extrudes a counterclockwise section, optionally splitting its side quads.
     * @param section Ordered contour at the bottom.
     * @param height Extrusion distance.
     * @param split Whether to alternate triangles with quads.
     */
    void Prism(const std::vector<Point>& section, double height, bool split = false) {
        Ring bottom, top;
        for (const auto& point : section) {
            bottom.push_back(Vertex(point));
            top.push_back(Vertex(point + Point(0, 0, height)));
        }

        faces_.emplace_back(bottom.rbegin(), bottom.rend());
        for (size_t side = 0; side < section.size(); ++side) {
            const auto next = (side + 1) % section.size();
            if (split && side % 2) {
                faces_.push_back({bottom[side], bottom[next], top[side]});
                faces_.push_back({bottom[next], top[next], top[side]});
            } else {
                faces_.push_back({bottom[side], bottom[next], top[next], top[side]});
            }
        }
        faces_.push_back(std::move(top));
    }

    /**
     * @brief Adds six quads with consistent winding.
     * @param low Minimum coordinates.
     * @param high Maximum coordinates.
     */
    void Box(Point low, Point high) {
        Prism(
            {
                low, {high.x,  low.y, low.z},
                 {high.x, high.y, low.z},
                 { low.x, high.y, low.z}
        },
            high.z - low.z);
    }

    /**
     * @brief Builds a private Soup with a distinct UV chart on each face.
     * @param transform Linear transform shared by input and reference.
     * @return Single precision buffers used by the public API.
     */
    Soup Pack(const glm::dmat3& transform) const {
        size_t corners = 0;
        for (const auto& face : faces_) {
            corners += face.size();
        }

        Soup result(points_.size(), 0, 0, 0, 0, corners, 0, faces_.size(), corners);
        for (size_t vertex = 0; vertex < points_.size(); ++vertex) {
            result.Vertices()[vertex] = glm::vec3(transform * points_[vertex]);
        }

        size_t slot = 0;
        for (size_t face = 0; face < faces_.size(); ++face) {
            result.FacesVerticesCount()[face] = faces_[face].size();
            for (auto vertex : faces_[face]) {
                result.FacesIndices()[slot]      = vertex;
                result.FacesVerticesUv()[slot++] = {float(vertex), float(face)};
            }
        }
        return result;
    }
};

/**
 * @brief Extracts the boundary of two overlapping unit blocks on their exact coordinate grid.
 * @param shift Positive displacement in all three axes, each less than one.
 * @return Reference external quads without any buried faces.
 */
Fixture UnionBoundary(Point shift) {
    Fixture    result;
    const auto filled = [](glm::ivec3 cell) {
        const int low  = std::min({cell.x, cell.y, cell.z});
        const int high = std::max({cell.x, cell.y, cell.z});
        return low >= 0 && high <= 2 && (low > 0 || high < 2);
    };

    /*
     * Match the independent occupancy test to the six ordered faces of Box.
     */
    const std::array<glm::ivec3, 6> directions{
        {{0, 0, -1}, {0, -1, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}
    };
    const std::array<Point, 4> planes{Point(0), shift, Point(1), shift + 1.};
    for (int index = 0; index < 27; ++index) {
        const glm::ivec3 cell(index % 3, index / 3 % 3, index / 9);
        if (!filled(cell)) {
            continue;
        }

        const auto corner = [&](int offset) {
            return Point(
                planes[cell.x + offset].x, planes[cell.y + offset].y, planes[cell.z + offset].z);
        };
        result.Box(corner(0), corner(1));
        const auto first = result.faces_.size() - 6;
        for (int side = 5; side >= 0; --side) {
            if (filled(cell + directions[side])) {
                result.faces_.erase(result.faces_.begin() + first + side);
            }
        }
    }
    return result;
}

/**
 * @brief Produces paired surfaces before damage and after ideal recovery.
 * @param seed Unique case number controlling dimensions, topology and winding.
 * @return Non-manifold Soup followed by a geometric reference independent of the repair.
 */
std::tuple<Fixture, Fixture, glm::dmat3> MakeSite(uint32_t seed) {
    std::mt19937 random(seed);
    const auto   unit   = [&]() { return random() / 4294967296.; };
    const auto   family = seed % kFamilies.size();
    const double scale  = std::exp2(12 * unit() - 6);
    glm::dmat3   transform(scale);
    for (int axis = 0; axis < 3; ++axis) {
        transform[axis][axis] *= .45 + 1.8 * unit();
    }

    /*
     * Preserve exact axis-aligned planes for the independent union oracle.
     */
    if (family != 9) {
        const double angle = unit() * 6.;
        const double sine = std::sin(angle), cosine = std::cos(angle);
        transform = glm::dmat3(cosine, sine, 0, -sine, cosine, 0, 0, 0, 1) * transform;
    }

    Fixture        input, reference;
    const uint32_t count  = 3 + random() % 6;
    const double   turn   = 2 * std::numbers::pi;
    const auto     radial = [](double angle, double radius) {
        return Point(radius * std::cos(angle), radius * std::sin(angle), 0);
    };

    switch (family) {
    case 0:
    case 1:
    case 7: {
        const bool  chain = family == 7;
        const Point step(1, 1, family == 1 ? 0 : 1);
        for (uint32_t part = 0; part < (chain ? count : 2); ++part) {
            input.Box(double(part) * step, double(part) * step + 1.);
        }

        reference = input;
        if (chain) {
            input.faces_.pop_back();
            std::ranges::reverse(input.faces_[1]);
        }
        break;
    }
    case 2:
        for (uint32_t part = 0; part < count; ++part) {
            const double angle = turn * part / count;
            input.Prism(
                {Point(0),
                 radial(angle, .7 + unit()),
                 radial(angle + turn * .45 / count, .7 + unit())},
                1,
                part % 2);
        }
        reference = input;
        break;
    case 3:
        input.Box(Point(0), Point(1));
        input.Box({1, 0, 0}, {1.2 + unit(), 1, 1});
        reference = input;
        reference.faces_.erase(reference.faces_.begin() + 10);
        reference.faces_.erase(reference.faces_.begin() + 2);
        break;
    case 4:
    case 5: {
        std::vector<Point> section;
        const uint32_t     sides = 2 * (count + random() % 13);
        for (uint32_t side = 0; side < sides; ++side) {
            section.push_back(radial(turn * side / sides, side % 2 ? .4 + .35 * unit() : 1.));
        }

        if (family == 4) {
            input.Prism(section, .2 + unit(), true);
            /*
             * The lower ring must remain intact. The missing upper ring has a warped
             * rim and therefore exposes any accidental projection in the cap path.
             */
            for (auto& point : input.points_) {
                point.z += .035 * (unit() - .5);
            }
            reference = input;
            input.faces_.pop_back();
        } else {
            input.points_ = section;
            input.points_.emplace_back(0, 0, -.3 - unit());
            input.points_.emplace_back(0, 0, .4 + unit());
            for (uint32_t side = 0; side < sides; ++side) {
                const auto next = (side + 1) % sides;
                input.faces_.push_back({next, side, sides});
                input.faces_.push_back({side, next, sides + 1});
            }
            reference = input;
            std::ranges::reverse(input.faces_[random() % input.faces_.size()]);
        }
        break;
    }
    case 6:
        input.Box(Point(0), Point(1));
        input.Box(Point(.1), Point(.9));
        for (size_t face = 6; face < 12; ++face) {
            std::ranges::reverse(input.faces_[face]);
        }
        input.Box(Point(.3), Point(.7));
        input.Box({2, 0, 0}, {2.1 + unit(), 1, 1});
        reference = input;
        std::ranges::reverse(input.faces_[random() % 18]);
        break;
    case 8:
        input.Box(Point(0), Point(1));
        input.points_[input.faces_.back()[2]].z += .5 * unit();
        reference = input;
        for (auto& vertex : input.faces_.back()) {
            const auto point = input.points_[vertex];
            vertex           = input.points_.size();
            input.points_.push_back(point);
        }
        break;
    case 9: {
        const Point shift(.1 + .8 * unit(), .1 + .8 * unit(), .1 + .8 * unit());
        input.Box(Point(0), Point(1));
        input.Box(shift, shift + 1.);
        reference = UnionBoundary(shift);
        break;
    }
    }

    /*
     * Impose a third edge use in families without a welded fan or a shared wall.
     */
    if (family == 4 || family == 5 || family == 6 || family == 8 || family == 9) {
        auto duplicate = input.faces_[1];
        std::rotate(duplicate.begin(), duplicate.begin() + 1, duplicate.end());
        if (random() % 2) {
            std::ranges::reverse(duplicate);
        }
        input.faces_.push_back(std::move(duplicate));
    }
    return {std::move(input), std::move(reference), transform};
}

/**
 * @brief Defects that may occur when importing vertex and face streams from different tools.
 */
constexpr std::array kDefectFamilies{
    "unreferenced",
    "zero-edge",
    "tiny-edge",
    "stutter",
    "closing-copy",
    "collapsed-triangle",
    "thin-fin",
    "mixed-degeneracy"};

/**
 * @brief Injects redundant or below-tolerance elements into an otherwise exact box.
 * @param seed Controls dimensions, axis scales, incident corner and defect type.
 * @return Damaged box, intact ground truth and a shared anisotropic transform.
 */
std::tuple<Fixture, Fixture, glm::dmat3> MakeDegenerate(uint32_t seed) {
    std::mt19937 random(seed);
    const auto   unit    = [&]() { return random() / 4294967296.; };
    const auto   family  = seed % kDefectFamilies.size();
    const auto   include = [&](size_t id) { return family == id || family == 7; };
    glm::dmat3   transform(std::exp2(16 * unit() - 8));
    for (int axis = 0; axis < 3; ++axis) {
        transform[axis][axis] *= .5 + unit();
    }

    /*
     * The first side begins at the origin. Tiny offsets there survive the
     * conversion to float even when they are well below the model tolerance.
     */
    Fixture input;
    input.Box(Point(0), Point(.5 + unit(), .5 + unit(), .5 + unit()));
    const Fixture reference = input;
    const auto    extra     = [&](Point position) {
        input.points_.push_back(position);
        return uint32_t(input.points_.size() - 1);
    };
    if (include(0)) {
        extra(Point(0));
        extra(Point(unit(), unit(), unit()));
    }
    if (include(1) || include(2)) {
        auto&      side = input.faces_[1];
        const auto tip  = extra(Point(include(2) ? 1.e-10 * (1 + unit()) : 0., 0, 0));
        side.insert(side.begin() + 1, tip);
    }
    if (include(3)) {
        auto&      side     = input.faces_[2];
        const auto at       = random() % side.size();
        const auto repeated = side[at];
        side.insert(side.begin() + at, 1 + random() % 4, repeated);
    }
    if (include(4)) {
        auto& side = input.faces_[3];
        side.push_back(side.front());
    }
    if (include(5)) {
        input.faces_.push_back({0, 0, 2});
    }
    if (include(6)) {
        const auto tip = extra(.5 * input.points_[2] + Point(0, 0, 1.e-10));
        input.faces_.push_back({0, 2, tip});
    }
    return {std::move(input), reference, transform};
}

/**
 * @brief Failure-oriented families with independently constructed closed reference surfaces.
 */
constexpr std::array kHuntFamilies{
    "ngon-partition",
    "fan-partition",
    "double-skin",
    "warped-copy",
    "t-junction",
    "split-rim",
    "layered-wall",
    "warped-opening"};

/**
 * @brief Creates equivalent wall and rim representations that stress local connectivity.
 * @param seed Controls valence, scale, aspect ratio, cyclic order, direction and multiplicity.
 * @return Damaged mesh, expected exposed surface and common transform.
 */
std::tuple<Fixture, Fixture, glm::dmat3> MakeHunt(uint32_t seed) {
    /*
     * Use binary fractions for heights so both sides of a partition refer to
     * the same vertex slots. The expected shell never contains an internal wall.
     */
    std::mt19937 random(seed);
    const auto   family = seed % kHuntFamilies.size();
    const auto   unit   = [&]() { return random() / 4294967296.; };
    const auto   height = .5 + double(random() % 96) / 128.;
    glm::dmat3   transform(std::exp2(10 * unit() - 5));
    for (int axis = 0; axis < 3; ++axis) {
        transform[axis][axis] *= .75 + unit();
    }

    Fixture    input, reference;
    const auto copy = [&](Ring ring, bool reverse) {
        std::rotate(ring.begin(), ring.begin() + random() % ring.size(), ring.end());
        if (reverse) {
            std::ranges::reverse(ring);
        }
        input.faces_.push_back(std::move(ring));
    };

    if (family == 4 || family == 5) {
        /*
         * The long half-edge on the bottom has a shorter chain opposite it.
         * Every extra sample lies exactly on a straight segment of a unit box.
         */
        input.Box(Point(0), Point(1, 1, height));
        reference                = input;
        const unsigned divisions = family == 4 ? 2 : 3 + random() % 14;
        Ring           chain;
        for (unsigned sample = 1; sample < divisions; ++sample) {
            chain.push_back(input.Vertex(Point(double(sample) / divisions, 0, 0)));
        }
        auto& side = input.faces_[1];
        side.insert(side.begin() + 1, chain.begin(), chain.end());
        copy(input.faces_.back(), random() % 2);
        return {std::move(input), std::move(reference), transform};
    }

    /*
     * Radially ordered rings remain simple and star shaped, including concave outlines.
     * Perturb only the upper boundary of the two nonplanar families.
     */
    const unsigned     count = 5 + random() % 24;
    std::vector<Point> section;
    for (unsigned corner = 0; corner < count; ++corner) {
        const auto angle  = 2 * std::numbers::pi * corner / count;
        const auto radius = .6 + .4 * unit();
        section.emplace_back(radius * std::cos(angle), radius * std::sin(angle), 0);
    }
    input.Prism(section, height);
    if (family == 2 || family == 3 || family == 7) {
        if (family != 2) {
            for (auto& vertex : input.points_) {
                if (vertex.z > 0) {
                    vertex.z += .045 * (unit() - .5);
                }
            }
        }
        reference = input;
        if (family == 2) {
            for (const auto& face : reference.faces_) {
                copy(face, true);
            }
        } else if (family == 3) {
            copy(input.faces_.back(), random() % 2);
        } else {
            input.faces_.pop_back();
            copy(input.faces_[1 + random() % count], random() % 2);
        }
        return {std::move(input), std::move(reference), transform};
    }

    /*
     * Build two joined extrusions and replace the common cross section by
     * opposing copies. The fan representation has a vertex used only inside.
     */
    const auto partition = input.faces_.back();
    input.faces_.pop_back();
    for (auto& point : section) {
        point.z = height;
    }
    const auto base = input.faces_.size();
    input.Prism(section, height);
    input.faces_.erase(input.faces_.begin() + base);
    reference = input;
    if (family == 1) {
        const auto center = input.Vertex(Point(0, 0, height));
        for (unsigned corner = 0; corner < count; ++corner) {
            const Ring triangle{center, partition[corner], partition[(corner + 1) % count]};
            copy(triangle, false);
            copy(triangle, true);
        }
    } else {
        copy(partition, false);
        copy(partition, true);
        if (family == 6) {
            const unsigned copies = 1 + random() % 4;
            for (unsigned extra = 0; extra < copies; ++extra) {
                copy(partition, random() % 2);
            }
        }
    }
    return {std::move(input), std::move(reference), transform};
}

/**
 * @brief Families stressing connected surfaces, large contours and close local defects.
 */
constexpr std::array kComplexFamilies{
    "twisted-torus",
    "perforated",
    "lobed-cap",
    "bosses",
    "pinched-grid"};

/**
 * @brief Builds either a doubly periodic tube or a twisted column with two large concave caps.
 * @param seed Controls phase and radial resolution.
 * @param column Selects the capped surface instead of a torus.
 * @return Connected outward rings with nonplanar quads and periodic seams.
 */
Fixture Twisted(uint32_t seed, bool column) {
    /*
     * The higher seed band replays intentionally colliding rims. Positive references
     * instead hold the end sections fixed until the wall clears the warped cap.
     */
    const bool large     = seed >= 30000;
    const bool collision = seed >= 20000 && !large;
    if (collision) {
        seed -= 10000;
    }
    const uint32_t around =
        large ? (column ? 4096 : 328) : (column ? 512 + 64 * (seed % 13) : 104 + seed % 37);
    const uint32_t layers =
        large ? (column ? 27 : 320) : (column ? 1 + 12000 / around : 100 + seed % 41);
    const double turn  = 2 * std::numbers::pi;
    const double phase = std::fmod(seed * .732, turn);
    Fixture      result;

    for (uint32_t row = 0; row < layers; ++row) {
        const double height = double(row) / (layers - 1);
        const double sweep  = turn * row / layers;
        const double twist  = collision ? height : std::clamp((height - .15) / .7, 0., 1.);
        for (uint32_t index = 0; index < around; ++index) {
            const double angle = turn * index / around;
            if (column) {
                const double radius =
                    1 + .12 * std::cos(17 * angle + phase + twist) + .08 * std::sin(7 * angle);
                result.points_.emplace_back(
                    radius * std::cos(angle),
                    radius * std::sin(angle),
                    3 * height + .06 * std::sin(11 * angle + height));
            } else {
                const double radius = .6 + .12 * std::cos(4 * sweep + 3 * angle + phase);
                const double major  = 2 + radius * std::cos(sweep);
                result.points_.emplace_back(
                    major * std::cos(angle),
                    major * std::sin(angle),
                    radius * std::sin(sweep) + .2 * std::cos(7 * angle + phase));
            }
        }
    }

    const uint32_t bands = column ? layers - 1 : layers;
    for (uint32_t row = 0; row < bands; ++row) {
        for (uint32_t side = 0; side < around; ++side) {
            const auto next  = (side + 1) % around;
            const auto lower = row * around;
            const auto upper = (row + 1) % layers * around;
            if ((side + row) % 7 == 0) {
                result.faces_.push_back({lower + side, lower + next, upper + next});
                result.faces_.push_back({lower + side, upper + next, upper + side});
            } else {
                result.faces_.push_back({lower + side, lower + next, upper + next, upper + side});
            }
        }
    }

    if (column) {
        Ring bottom, top;
        for (uint32_t index = 0; index < around; ++index) {
            bottom.push_back(around - index - 1);
            top.push_back((layers - 1) * around + index);
        }
        result.faces_.push_back(std::move(bottom));
        result.faces_.push_back(std::move(top));
    }
    return result;
}

/**
 * @brief Features removed from a thin extrusion or a separate crowned component.
 */
constexpr std::array kProfileFamilies{
    "flat-side",
    "raised-boss",
    "slot",
    "ridge",
    "boss-slot",
    "slot-ridge",
    "three-gaps",
    "micro-ridge",
    "hidden-peak",
    "hidden-micro-peak"};

/**
 * @brief Variants of a folded opening where opposite edge vectors are no longer equal.
 */
constexpr std::array kAdaptiveFamilies{
    "draft-boss",
    "sloped-slot",
    "cut-ridge",
    "oblique-facets",
    "draft-facets",
    "single-sample",
    "staggered-samples",
    "unequal-rims",
    "draft-cut",
    "combined"};

/**
 * @brief Inserts a genuine indexed corner into both incident faces before removing a wall.
 * @param model Extrusion with end faces at slots zero and sixteen, followed by other shells.
 * @param side Zero-based edge in the counterclockwise section.
 * @param layer Zero selects the bottom, one selects the top.
 * @param fraction Strictly interior location on the selected section edge.
 */
void SampleSide(Fixture& model, uint32_t side, uint32_t layer, double fraction) {
    const auto from   = 2 * side + layer;
    const auto to     = from + 2;
    const auto vertex = model.Vertex(glm::mix(model.points_[from], model.points_[to], fraction));
    auto&      end    = layer ? model.faces_[16] : model.faces_.front();
    auto&      wall   = model.faces_[side + 1];
    end.insert(std::ranges::find(end, layer ? from : to) + 1, vertex);
    wall.insert(std::ranges::find(wall, layer ? to : from) + 1, vertex);
}

/**
 * @brief Intersects parallel or converging wall generators with a tilted cutting plane.
 * @param model Undamaged extrusion with alternating lower and upper vertices.
 * @param variant Selects slope, draft, orientation and asymmetric edge sampling.
 * @param random Case-local reproducible random stream.
 */
void ShapeSection(Fixture& model, size_t variant, std::mt19937& random) {
    const auto sample = [&](double low, double high) {
        return std::uniform_real_distribution<double>(low, high)(random);
    };

    /*
     * The top intersection is computed independently for every vertical pair.
     * All walls remain planar even with simultaneous draft and an inclined cut.
     */
    const auto  height = model.points_[1].z;
    const bool  draft  = variant == 0 || variant == 4 || variant >= 8;
    const bool  cut    = variant == 1 || variant == 2 || variant >= 7;
    const auto  taper  = draft ? sample(-.35, .35) : 0.;
    const Point slope  = cut ? Point(sample(.08, .21), sample(-.21, .21), 0.) : Point(0.);
    for (size_t slot = 0; slot < model.points_.size(); slot += 2) {
        const auto foot      = model.points_[slot];
        const auto offset    = foot - Point(2, .5, 0);
        const auto direction = Point(0, 0, 1) + taper * offset;
        const auto span =
            height * (1. + glm::dot(slope, offset)) / (1. - height * glm::dot(slope, direction));
        model.points_[slot + 1] = foot + span * direction;
    }

    /*
     * A non-axis-aligned import rounds the coordinates of each triangle separately.
     * Rotate about the section center to keep the neighboring shells disjoint.
     */
    if (variant == 3 || variant == 4 || variant == 9) {
        const auto  angle  = sample(.24, 1.22);
        const auto  cosine = std::cos(angle), sine = std::sin(angle);
        const Point center(2, .5, 0);
        for (auto& vertex : model.points_) {
            const auto point = vertex - center;
            const auto y     = cosine * point.y - sine * point.z;
            const auto z     = sine * point.y + cosine * point.z;
            vertex           = center + Point(.8 * point.x + .6 * z, y, -.6 * point.x + .8 * z);
        }
    }
}

/**
 * @brief Supplies already triangulated end faces without disclosing the original polygons.
 * @param model Damaged or intact profile with vertices alternating between both layers.
 */
void SplitEnds(Fixture& model) {
    /*
     * These thirteen positive triangles cover the stepped section for every
     * generated dimension. No triangulator from the repair code is involved.
     */
    constexpr uint32_t faces[][3] = {
        { 1,  2,  3},
        { 1,  3,  6},
        { 1,  6,  7},
        { 1,  7,  8},
        { 1,  8,  9},
        { 1,  9,  0},
        { 0,  9, 10},
        { 0, 10, 11},
        { 0, 11, 13},
        { 0, 13, 14},
        { 3,  4,  5},
        { 3,  5,  6},
        {11, 12, 13}
    };
    std::erase_if(model.faces_, [](const Ring& face) { return face.size() == 15; });
    for (const auto& [a, b, c] : faces) {
        model.faces_.push_back({2 * c, 2 * b, 2 * a});
        model.faces_.push_back({2 * a + 1, 2 * b + 1, 2 * c + 1});
    }
}

/**
 * @brief Builds an intact reference before cutting across the profile of a thin wall.
 * @param seed Reproducible feature dimensions, shear, winding offset and missing faces.
 * @param feature Receives the height or depth of the smallest damaged feature.
 * @param dense Add a second long folded gap and a separate high resolution torus.
 * @param facets Supply both end faces as independent triangles.
 * @param adaptive Select nonuniform and oblique wall cases.
 * @return Damaged solid and independently retained target, including a cavity and island.
 */
std::pair<Soup, Soup>
Profile(uint32_t seed, double& feature, bool dense, bool facets, bool adaptive) {
    /*
     * Map each adaptive variant to the corresponding missing section of the intact solid.
     */
    constexpr std::array<size_t, kAdaptiveFamilies.size()> kGaps{1, 2, 3, 1, 4, 1, 2, 6, 5, 6};
    const auto   variant = seed % kAdaptiveFamilies.size();
    const auto   family  = adaptive ? kGaps[variant] : seed % kProfileFamilies.size();
    std::mt19937 random(seed);
    const auto   sample = [&](double low, double high) {
        return std::uniform_real_distribution<double>(low, high)(random);
    };
    const double rise      = family == 7 || family == 9 ? sample(.001, .005) : sample(.06, .4);
    const double depth     = sample(.05, .36);
    const double thickness = sample(.012, .45);
    const double distance  = sample(600., 1200.);
    const double width     = sample(.25, .65);
    Fixture      reference;
    reference.Prism(
        {
            {          0,         0, 0},
            {          4,         0, 0},
            {          4,         1, 0},
            {        3.5,         1, 0},
            {        3.5,  1 + rise, 0},
            {3.5 - width,  1 + rise, 0},
            {3.5 - width,         1, 0},
            {        2.5,         1, 0},
            {        2.5, 1 - depth, 0},
            {          2, 1 - depth, 0},
            {          2,         1, 0},
            {        1.4,         1, 0},
            {          1,  1 + rise, 0},
            {         .6,         1, 0},
            {          0,         1, 0}
    },
        thickness);

    if (adaptive) {
        ShapeSection(reference, variant, random);
    }

    /*
     * Make the global bounding box and volume poor indicators of local damage.
     * Keep three nested shells intact so that edits on other islands are visible.
     */
    reference.Box({-6, 0, 0}, {-3, 3, 3});
    reference.Box({-5.5, .5, .5}, {-3.5, 2.5, 2.5});
    for (auto& face : std::span(reference.faces_).last(6)) {
        std::ranges::reverse(face);
    }
    reference.Box({-5, 1, 1}, {-4, 2, 2});
    reference.Box({distance, 0, 0}, {distance + 60, 60, 60});
    reference.Box({6, 0, 0}, {7, 1, 1});
    for (auto& face : reference.faces_) {
        std::rotate(face.begin(), face.begin() + random() % face.size(), face.end());
    }

    Fixture input = reference;
    if (adaptive) {
        /*
         * Keep the added corners on the correct end polygons after the wall disappears.
         * Matching corners by index or by equal arc length gives the wrong answer here.
         */
        if (variant == 5 || variant == 7 || variant == 9) {
            SampleSide(input, 4, 1, sample(.2, .8));
        }
        if (variant == 6 || variant == 7 || variant == 9) {
            SampleSide(input, 7, 0, sample(.2, .8));
            SampleSide(input, 8, 1, sample(.2, .8));
        }
        if (variant == 9) {
            SampleSide(input, 11, 0, sample(.2, .8));
            SampleSide(input, 5, 0, sample(.2, .8));
        }
    }
    feature = rise;
    if (family >= 8) {
        /*
         * Deliberately erase all evidence of a peak. The same four rim points
         * admit both a flat patch and infinitely many different pyramids.
         */
        const auto rim = reference.faces_.back();
        reference.faces_.pop_back();
        input.faces_.pop_back();
        const auto tip = reference.Vertex({6.5, .5, 1 + rise});
        for (size_t side = 0; side < rim.size(); ++side) {
            reference.faces_.push_back({rim[side], rim[(side + 1) % rim.size()], tip});
        }
    } else {
        const auto erase = [&](size_t first, size_t count) {
            auto start = input.faces_.begin() + first;
            input.faces_.erase(start, start + count);
        };
        if (family == 3 || family == 5 || family == 6 || family == 7) {
            erase(12, 2);
        }
        if (family == 2 || family == 4 || family == 5 || family == 6) {
            erase(8, 3);
            feature = family == 2 ? depth : std::min(rise, depth);
        }
        if (family == 1 || family == 4 || family == 6) {
            erase(4, 3);
        }
        if (!family) {
            erase(1, 1);
            feature = thickness;
        }
    }

    if (facets || (adaptive && (variant == 3 || variant == 4))) {
        SplitEnds(input);
    }
    /*
     * Use the known section triangulation as the oracle for every oblique end,
     * independently of how the tested kernel chooses its internal diagonals.
     */
    if (facets || adaptive) {
        SplitEnds(reference);
    }
    if (dense) {
        /*
         * Preserve a large untouched component alongside a corrugated wall.
         * The new opening has many alternating inward and outward creases.
         */
        const auto         tube = Twisted(seed % 10000, false);
        std::vector<Point> section{
            {10., 0., 0.},
            {14., 0., 0.}
        };
        const size_t folds = 12 + seed % 29;
        for (size_t side = 0; side <= folds; ++side) {
            section.emplace_back(14. - 4. * side / folds, 1. + (side % 2 ? .2 : -.2), 0.);
        }
        for (auto* model : {&input, &reference}) {
            const auto first = model->faces_.size();
            model->Prism(section, thickness);
            if (model == &input) {
                auto begin = model->faces_.begin() + first + 3;
                model->faces_.erase(begin, begin + folds);
            }

            const auto offset = model->points_.size();
            for (auto point : tube.points_) {
                model->points_.push_back(point + Point(20, 0, 0));
            }
            for (auto ring : tube.faces_) {
                for (auto& vertex : ring) {
                    vertex += offset;
                }
                model->faces_.push_back(std::move(ring));
            }
        }
        feature = std::min(feature, .4);
    }

    input.faces_.push_back(input.faces_.front());
    glm::dmat3 transform(1.);
    transform[2] = {sample(-.2, .2), sample(-.2, .2), 1};
    return {input.Pack(transform), reference.Pack(transform)};
}

/**
 * @brief Adds a raised square crossing one cell, or its independent boundary construction.
 * @param model Connected base or damaged crossing model.
 * @param cell Original top corners in counterclockwise order.
 * @param reference Whether to replace the buried top by an explicit four-quad frame.
 */
void Boss(Fixture& model, const Ring& cell, bool reference) {
    const auto origin = model.points_[cell[0]];
    const auto first  = model.faces_.size();
    const auto bottom = origin + Point(.25, .25, reference ? 0. : -.25);
    model.Box(bottom, origin + Point(.75, .75, .5));
    if (!reference) {
        return;
    }

    auto rim = model.faces_[first];
    std::ranges::reverse(rim);
    model.faces_.erase(model.faces_.begin() + first);
    for (size_t side = 0; side < 4; ++side) {
        const auto next = (side + 1) % 4;
        model.faces_.push_back({cell[side], cell[next], rim[next], rim[side]});
    }
}

/**
 * @brief Generates a plate with hundreds of through holes and optional interacting defects.
 * @param seed Controls grid dimensions and distortion.
 * @param family Selects a warped plate, embedded bosses or welded contact fans.
 * @return Corrupted and ideal polygon surfaces in identical model coordinates.
 */
std::pair<Fixture, Fixture> Plate(uint32_t seed, uint32_t family) {
    const int  width  = seed >= 30000 ? 224 : 72 + seed % 24;
    const auto point  = [&](int x, int y) { return uint32_t(2 * (y * (width + 1) + x)); };
    const auto filled = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < width && y < width &&
               !(x % 3 == 1 && y % 3 == 1 && x + 1 < width && y + 1 < width);
    };

    Fixture plate;
    for (int y = 0; y <= width; ++y) {
        for (int x = 0; x <= width; ++x) {
            const auto height = family == 1 ? .2 * std::sin(.31 * x + .27 * y + seed) : 0.;
            plate.points_.emplace_back(x, y, height);
            plate.points_.emplace_back(x, y, height + 1.);
        }
    }

    std::vector<Ring>            cells;
    constexpr std::array<int, 4> kAcross{0, 1, 0, -1};
    constexpr std::array<int, 4> kAlong{-1, 0, 1, 0};
    for (int y = 0; y < width; ++y) {
        for (int x = 0; x < width; ++x) {
            if (!filled(x, y)) {
                continue;
            }
            Ring lower{point(x, y), point(x + 1, y), point(x + 1, y + 1), point(x, y + 1)};
            Ring upper = lower;
            for (auto& vertex : upper) {
                ++vertex;
            }
            plate.faces_.emplace_back(lower.rbegin(), lower.rend());
            for (size_t side = 0; side < 4; ++side) {
                if (!filled(x + kAcross[side], y + kAlong[side])) {
                    const auto next = (side + 1) % 4;
                    plate.faces_.push_back({lower[side], lower[next], upper[next], upper[side]});
                }
            }

            if (x % 9 == 3 && y % 9 == 3 && family != 1) {
                cells.push_back(std::move(upper));
            } else {
                plate.faces_.push_back(std::move(upper));
            }
        }
    }

    Fixture reference = plate;
    for (const auto& cell : cells) {
        plate.faces_.push_back(cell);
        if (family == 3) {
            Boss(plate, cell, false);
            Boss(reference, cell, true);
        } else {
            /*
             * A tetrahedral part meets exactly one grid vertex. Splitting its fan
             * without resolving geometric contact would leave a non-printable result.
             */
            const auto tip    = cell.front();
            const auto origin = plate.points_[tip];
            const auto first  = uint32_t(plate.points_.size());
            plate.points_.insert(
                plate.points_.end(),
                {origin + Point(.8, 0, 1), origin + Point(0, .8, 1), origin + Point(-.4, -.4, 1)});
            plate.faces_.push_back({first, first + 1, first + 2});
            for (uint32_t side = 0; side < 3; ++side) {
                plate.faces_.push_back({tip, first + (side + 1) % 3, first + side});
            }
        }
    }
    if (family == 4) {
        reference = plate;
    }
    return {std::move(plate), std::move(reference)};
}

/**
 * @brief Introduces distributed duplicates, flipped rings and missing patches on one large mesh.
 * @param seed Case id at or above 10000.
 * @return Paired damaged mesh and reference with no dependence on repair internals.
 */
std::pair<Soup, Soup> Connected(uint32_t seed) {
    const auto family = seed % kComplexFamilies.size();
    Fixture    model, reference;
    if (family == 0 || family == 2) {
        model     = Twisted(seed, family == 2);
        reference = model;
        if (family == 2) {
            model.faces_.pop_back();
        }
    } else {
        std::tie(model, reference) = Plate(seed, family);
    }

    /*
     * Preserve the starting corner during reversal. Adjacent high-curvature
     * regions must retain their modeling diagonal when the winding is restored.
     */
    const auto count = model.faces_.size();
    for (size_t face = 19; face + 2 < count; face += 97) {
        model.faces_.push_back(model.faces_[face]);
    }
    for (size_t face = 7; face + 2 < count; face += 113) {
        auto& ring = model.faces_[face];
        std::reverse(ring.begin() + 1, ring.end());
    }
    if (family == 0 || family == 1) {
        for (size_t face = count / 500 * 500; face >= 500; face -= 500) {
            const auto& ring = model.faces_[face - 1];
            if (ring.front() == *std::ranges::min_element(ring)) {
                model.faces_.erase(model.faces_.begin() + face - 1);
            }
        }
    }

    const double scale =
        .4 + std::fmod((seed >= 20000 && seed < 30000 ? seed - 10000 : seed) * .143153, 1.);
    const glm::dmat3 transform = family == 3 ? glm::dmat3(1.) : glm::dmat3(scale);
    return {model.Pack(transform), reference.Pack(transform)};
}

/**
 * @brief Scales the number of defects without changing the nominal single-case face budget.
 * @param seed Determines the source defect and material dimensions.
 * @param multiplier Number of sites. Zero chooses at least 100 sites and over 10000 faces.
 * @param hunt Use failure-oriented wall, duplication and rim cases.
 * @param degenerate Inject zero-length sides and other collapsed elements.
 * @return Input and reference sharing the same model-space transform.
 */
std::pair<Soup, Soup>
Generate(uint32_t seed, uint32_t multiplier, bool hunt = false, bool degenerate = false) {
    if (!hunt && !degenerate && seed >= 10000 && seed < 100000) {
        return Connected(seed);
    }
    auto [input, reference, transform] = degenerate ? MakeDegenerate(seed)
                                         : hunt     ? MakeHunt(seed)
                                                    : MakeSite(seed);
    if (!hunt && !degenerate && seed >= 100000) {
        /*
         * Add an independent irregular prism and permute all three axes. Keep
         * material winding positive under the two cyclic coordinate rotations.
         */
        std::mt19937       extra(seed ^ 0xa385d3u);
        const auto         unit   = [&]() { return double(extra()) / 4294967296.; };
        const unsigned     sides  = 3 + extra() % 14;
        const auto         height = .15 + unit();
        std::vector<Point> contour;
        for (unsigned corner = 0; corner < sides; ++corner) {
            const double angle  = 2 * std::numbers::pi * corner / sides;
            const double radius = .3 + .5 * unit();
            contour.emplace_back(-4 + radius * std::cos(angle), radius * std::sin(angle), 0.);
        }
        const bool split = extra() % 2;
        input.Prism(contour, height, split);
        reference.Prism(contour, height, split);

        const Point translation(unit() - .5, unit() - .5, unit() - .5);
        const auto  axis = extra() % 3;
        for (auto* fixture : {&input, &reference}) {
            for (auto& point : fixture->points_) {
                point += translation;
                point = Point(point[axis], point[(axis + 1) % 3], point[(axis + 2) % 3]);
            }
        }
    }
    if (!multiplier) {
        const auto count = input.faces_.size();
        multiplier       = std::max<size_t>(100, 10000 / count + 1);
    }
    if (multiplier == 1) {
        return {input.Pack(transform), reference.Pack(transform)};
    }

    /*
     * Link neighboring blocks into chains of twenty, so that a common wall, point
     * or edge is reused across successive operations on a single connected model.
     */
    Fixture    damaged, ideal;
    const auto family = hunt || degenerate ? kFamilies.size() : seed % kFamilies.size();
    const auto append = [](Fixture& target, const Fixture& source, Point offset, double scale) {
        const auto start = target.points_.size();
        for (auto point : source.points_) {
            target.points_.push_back(offset + scale * point);
        }
        for (const auto& face : source.faces_) {
            auto& ring = target.faces_.emplace_back();
            ring.reserve(face.size());
            for (auto vertex : face) {
                ring.push_back(start + vertex);
            }
        }
    };

    for (uint32_t site = 0; site < multiplier; ++site) {
        if (family == 0 || family == 1 || family == 3) {
            const Point step(1, family == 3 ? 0 : 1, family == 0 ? 1 : 0);
            const Point start = double(2 * (site % 10)) * step +
                                Point(0, 3 * (int(site / 10 % 10) - 5), 3 * (int(site / 100) - 5));
            for (int block = 0; block < 2; ++block) {
                const Point origin = start + double(block) * step;
                damaged.Box(origin, origin + 1.);
                ideal.Box(origin, origin + 1.);
                if (family == 3 && (site % 10 || block)) {
                    auto& faces = ideal.faces_;
                    faces.erase(faces.end() - 2);
                    const bool firstNeighbor = site % 10 == 0 && block == 1;
                    faces.erase(faces.end() - (firstNeighbor ? 9 : 8));
                }
            }
            continue;
        }

        /*
         * Scale each site independently. Spacing prevents unintended contact across
         * islands, keeping a closed-form reference even for a hundred crossings.
         */
        const double spacing = family == 7 ? 11. : 4.;
        const Point  offset =
            spacing *
            Point(int(site % 5) - 2, int(site / 5 % 5) - 2, int(site / 25) - int(multiplier / 50));
        const double scale = .75 + .25 * double((site * 37 + seed) % 101) / 100;
        append(damaged, input, offset, scale);
        append(ideal, reference, offset, scale);
    }
    return {damaged.Pack(transform), ideal.Pack(transform)};
}

/**
 * @brief Families with many non-manifold edges, vertices and embedded partitions.
 */
constexpr std::array kJunctionFamilies{
    "radial-fans",
    "contact-chain",
    "stacked-walls",
    "mixed-junctions",
    "remote-fans",
    "broken-partitions"};

/**
 * @brief Builds independent blades around a welded axis, a chain of touching blocks
 * or a column with double-sided internal partitions at every floor.
 * @param kind Zero for blades, one for blocks, two for stacks, three for damaged partitions.
 * @param random Seeded dimension and topology stream.
 * @return Input and its ideal uncut surface before separating point or edge contacts.
 */
std::pair<Fixture, Fixture> JunctionSite(size_t kind, std::mt19937& random) {
    Fixture    input, target;
    const auto sample = [&]() { return random() / 4294967296.; };
    const auto turn   = 2. * std::numbers::pi;
    if (kind == 0) {
        /*
         * Up to 32 faces use exactly the same geometric edge. The fan shapes
         * have different radii, angular spans and optional triangulated flanks.
         */
        const auto count  = 4 + random() % 13;
        const auto phase  = sample() * turn;
        const auto height = .5 + sample();
        const auto radial = [&](double angle) {
            const auto radius = .8 + sample() * .4;
            return Point(radius * std::cos(angle), radius * std::sin(angle), 0);
        };
        for (size_t i = 0; i < count; ++i) {
            const auto angle = phase + turn * i / count;
            input.Prism(
                {Point(0), radial(angle), radial(angle + (.25 + .25 * sample()) * turn / count)},
                height,
                i % 2);
        }
        target = input;
    } else if (kind == 1) {
        /*
         * Branches alternate between a common edge and a common vertex.
         * Dyadic increments give exact welded indices without tolerance merges.
         */
        const auto count = 6 + random() % 9;
        Point      origin(0);
        for (size_t i = 0; i < count; ++i) {
            const Point step(.25 + .0625 * (random() % 5), .25 + .0625 * (random() % 5), .5);
            input.Box(origin, origin + step);
            origin += Point(step.x, step.y, i % 3 == 1 ? step.z : 0.);
        }
        target = input;
        input.faces_.erase(input.faces_.begin() + 1);
    } else {
        /*
         * Assemble the reference without internal caps. Adjacent end rings
         * use opposite winding and include several levels of re-entrant corners.
         */
        const auto         count = 8 + 2 * (random() % 6), layers = 4 + random() % 6;
        std::vector<Point> section;
        for (size_t i = 0; i < count; ++i) {
            const auto angle  = turn * i / count;
            const auto radius = (i % 2 ? .67 : 1.) + .15 * sample();
            section.emplace_back(radius * std::cos(angle), radius * std::sin(angle), 0.);
        }
        for (size_t level = 0; level < layers; ++level) {
            for (auto& point : section) {
                point.z = .375 * level;
            }
            const auto first = input.faces_.size();
            input.Prism(section, .375);
            target.faces_.insert(
                target.faces_.end(),
                input.faces_.begin() + first + (level > 0),
                input.faces_.end() - (level + 1 < layers));
        }
        target.points_ = input.points_;
        if (kind == 2) {
            input.faces_.pop_back();
        } else {
            input.faces_.erase(input.faces_.begin() + 2);
        }
    }

    /*
     * Impose overlapping duplicate and orientation defects independently of
     * the reference. Preserve each first corner on flipped non-triangular faces.
     */
    const auto size = input.faces_.size();
    for (size_t slot = 3; slot < size; slot += 17) {
        auto duplicate = input.faces_[slot];
        std::rotate(
            duplicate.begin(), duplicate.begin() + random() % duplicate.size(), duplicate.end());
        input.faces_.push_back(std::move(duplicate));
    }
    for (size_t slot = 2; slot < size; slot += 13) {
        auto& face = input.faces_[slot];
        if (kind < 2 || (face.size() == 4 && (kind == 3 || slot % 17 != 3))) {
            std::reverse(face.begin() + 1, face.end());
        }
    }
    return {std::move(input), std::move(target)};
}

/**
 * @brief Scales independently randomized junctions to hundreds of thousands of faces.
 * @param seed Reproducible family, scale and topology seed.
 * @param sites Explicit site count or zero for at least 100,000 input polygons.
 * @return Damaged input and independent reference in the same coordinate frame.
 */
std::pair<Soup, Soup> JunctionBatch(uint32_t seed, size_t sites) {
    std::mt19937 random(seed);
    const auto   family = seed % kJunctionFamilies.size();
    Fixture      input, target;
    for (size_t index = 0; sites ? index < sites : input.faces_.size() < 100000; ++index) {
        const auto kind = family == 3 ? index % 3 : family == 4 ? 0 : family == 5 ? 3 : family;
        auto [source, reference] = JunctionSite(kind, random);

        /*
         * Exercise distant coordinates separately from the centered lattice.
         * Distinct sites have no shared points, even at the largest layer count.
         */
        const auto  width   = sites ? size_t(std::ceil(std::cbrt(double(sites)))) : 16u;
        const auto  spacing = family == 0 || family == 4 ? Point(3., 3., 2.) : Point(9., 9., 5.);
        const Point cell(index % width, index / width % width, index / (width * width));
        const auto  offset =
            (family == 4 ? Point(96.) : Point(.25)) + spacing * (cell - Point(.5 * (width - 1)));
        const auto append = [&](Fixture& batch, Fixture& model) {
            const auto base = batch.points_.size();
            for (const auto& point : model.points_) {
                batch.points_.push_back(point + offset);
            }
            for (auto& ring : model.faces_) {
                for (auto& id : ring) {
                    id += base;
                }
                batch.faces_.push_back(std::move(ring));
            }
        };
        append(input, source);
        append(target, reference);
    }
    return {input.Pack(glm::dmat3(1)), target.Pack(glm::dmat3(1))};
}

/**
 * @brief Indexes an independent checked triangulation for point-to-surface comparisons.
 */
class SurfaceSamples {
public:

    /**
     * @brief Builds an immutable tree over all input triangles.
     * @param soup Original, repaired or reference polygon buffers.
     * @throws std::runtime_error When distance samples would cover an incomplete surface.
     */
    explicit SurfaceSamples(const Soup& soup) {
        SoupTrianglesIndicesContainer stream;
        if (!SoupTriangulator::PerformReadOnly(&soup, &stream, false, TriangulationMode::CHECKED) ||
            stream.Indices().Count() == 0) {
            throw std::runtime_error("incomplete distance reference");
        }

        std::vector<Bounds> boxes(stream.Indices().Count() / 3);
        triangles_.resize(boxes.size());
        for (size_t index = 0; index < boxes.size(); ++index) {
            auto& triangle = triangles_[index];
            for (size_t corner = 0; corner < 3; ++corner) {
                triangle[corner] = soup.Vertices()[stream.Indices().Data()[3 * index + corner]];
                boxes[index].Extend(triangle[corner]);
            }

            bounds_.Extend(boxes[index]);
            volume_ += glm::dot(triangle[0], glm::cross(triangle[1], triangle[2])) / 6.;
        }
        tree_.Build(boxes);
    }

    /**
     * @brief Measures deviation at all vertices, midpoints and centroids.
     * @param other Target triangle index.
     * @return Largest sampled distance in model units.
     */
    double DistanceTo(const SurfaceSamples& other) const {
        double     worst = 0.;
        const auto probe = [&](Point point) {
            double distance = std::numeric_limits<double>::infinity();
            other.tree_.Search(
                distance,
                [&](const Bounds& box) { return box.DistanceSquared(point); },
                [&](uint32_t index) {
                    const auto& [a, b, c] = other.triangles_[index];
                    const auto nearest    = Math::Nearest::OnTriangle(point, a, b, c);
                    distance = std::min(distance, Math::Nearest::Squared(point - nearest));
                });
            worst = std::max(worst, distance);
        };

        for (const auto& [a, b, c] : triangles_) {
            probe(a);
            probe(b);
            probe(c);
            probe((a + b) * .5);
            probe((b + c) * .5);
            probe((c + a) * .5);
            probe((a + b + c) / 3.);
        }
        return std::sqrt(worst);
    }

    /**
     * @brief Returns the normalization length of the undamaged geometry.
     * @return Bounding box diagonal in model units.
     */
    double Diagonal() const {
        return glm::length(bounds_.high_ - bounds_.low_);
    }

    /**
     * @brief Measures material volume with negative contributions from cavities.
     * @return Signed volume in cubic model units.
     */
    double Volume() const {
        return volume_;
    }

private:

    /**
     * @brief Double precision coordinates of the checked triangle stream.
     */
    std::vector<Triangle> triangles_;

    /**
     * @brief Immutable nearest-neighbor index over triangles.
     */
    XOS::TS::Detail::BoxTree tree_;

    /**
     * @brief Combined bounds of all nonempty patches.
     */
    Bounds bounds_;

    /**
     * @brief Sum of signed tetrahedral contributions.
     */
    double volume_ = 0;
};

/**
 * @brief Compares direct selections with independent raw side counts and full diagnostic pairs.
 * @param seed Fixture id in the output row.
 * @param soup Source soup before repair or normalization.
 * @return True after checking the entire query response, including incomplete diagnoses.
 * @throws std::runtime_error For a discrepancy in selections, status or original numbering.
 */
bool Query(uint32_t seed, const Soup& soup) {
    /*
     * Build a reference using an ordered table, preserving the first directed use.
     * Padded input is covered separately by the small regression suite.
     */
    std::map<Edge, std::pair<size_t, Edge>> incidence;
    const auto                              indices = soup.FacesIndices().View();
    size_t                                  offset  = 0;
    for (auto count : soup.FacesVerticesCount().View()) {
        const auto ring     = indices.subspan(offset, count);
        auto       previous = ring.back();
        for (auto vertex : ring) {
            const auto [low, high]  = std::minmax(previous, vertex);
            auto& [uses, direction] = incidence[{low, high}];
            if (++uses == 1) {
                direction = {previous, vertex};
            }
            previous = vertex;
        }
        offset += count;
    }
    std::vector<Edge> expectedRadial, expectedOpen;
    for (const auto& [edge, entry] : incidence) {
        if (entry.first > 2) {
            expectedRadial.push_back(edge);
        } else if (entry.first == 1) {
            expectedOpen.push_back(entry.second);
        }
    }

    /*
     * Include result allocation in timings but exclude reference construction.
     */
    using Clock = std::chrono::steady_clock;
    std::vector<Edge> radial, open;
    Ring              faces;
    const auto        start    = Clock::now();
    const bool        complete = FindEdgeDefects(soup, radial, open);
    const auto        middle   = Clock::now();
    const auto        status   = FindSelfIntersectingFaces(soup, faces);
    const auto        end      = Clock::now();
    if (!complete || radial != expectedRadial || open != expectedOpen) {
        throw std::runtime_error("raw source incidence mismatch");
    }

    /*
     * Reconstruct the flat face selection from the report's pair stream. This
     * checks grouping and id translation, not the underlying triangle predicate.
     */
    const auto        scan = Inspect(soup);
    std::vector<bool> hit(soup.FacesCount());
    for (const auto& group : scan.intersections_) {
        for (const auto& pair : group.pairs_) {
            hit.at(pair[0]) = hit.at(pair[1]) = true;
        }
    }
    Ring expected;
    for (uint32_t face = 0; face < hit.size(); ++face) {
        if (hit[face]) {
            expected.push_back(face);
        }
    }
    const auto decision = !scan.complete_    ? IntersectionStatus::INCOMPLETE
                          : expected.empty() ? IntersectionStatus::CLEAR
                                             : IntersectionStatus::INTERSECTING;
    if (faces != expected || decision != status) {
        throw std::runtime_error("source face selection mismatch");
    }

    using Microseconds = std::chrono::duration<double, std::micro>;
    std::cout << seed << ',' << soup.FacesCount() << ',' << radial.size() << ',' << open.size()
              << ',' << faces.size() << ',' << int(status) << ','
              << Microseconds(middle - start).count() << ',' << Microseconds(end - middle).count()
              << '\n';
    return true;
}

/**
 * @brief Rechecks points and sides using only published buffers and independent distance math.
 * @param soup Accepted output in its actual float representation.
 * @param options Length and area floors used for this repair.
 * @throws std::runtime_error If any invalid point, side or polygon survived publication.
 */
void AuditElements(const Soup& soup, const Options& options) {
    /*
     * Sort coordinates lexicographically, including signed zero. Check all slots
     * independently of the topology, including slots unreferenced by any polygon.
     */
    const auto points = soup.Vertices().View();
    if (points.empty() || !soup.FacesCount()) {
        throw std::runtime_error("empty publication");
    }
    std::vector<std::array<float, 3>> positions;
    positions.reserve(points.size());
    Point low(points.front()), high(low);
    for (const auto point : points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            throw std::runtime_error("nonfinite published vertex");
        }
        low  = glm::min(low, Point(point));
        high = glm::max(high, Point(point));
        positions.push_back({point.x, point.y, point.z});
    }
    std::ranges::sort(positions);
    if (std::adjacent_find(positions.begin(), positions.end()) != positions.end()) {
        throw std::runtime_error("coincident published vertices");
    }

    /*
     * Recompute thresholds from the output bounds. Walk closing sides too,
     * respecting non-contiguous source layouts where the model was unchanged.
     */
    const auto extent  = high - low;
    const auto scale   = std::hypot(extent.x, extent.y, extent.z);
    const auto length  = std::max(options.minimum_length_, options.relative_tolerance_ * scale);
    const auto area    = std::max(options.minimum_area_, .5 * length * length);
    const auto indices = soup.FacesIndices().View();
    const auto starts  = soup.FacesVerticesStart().View();
    std::vector<uint32_t> lastFace(points.size(), UINT32_MAX);
    size_t                end = 0;
    for (uint32_t face = 0; face < soup.FacesCount(); ++face) {
        const auto first = starts.empty() ? end : starts[face];
        const auto size  = soup.FacesVerticesCount()[face];
        if (size < 3 || first < end || first > indices.size() || size > indices.size() - first) {
            throw std::runtime_error("invalid published ring");
        }

        end             = first + size;
        const auto ring = indices.subspan(first, size);
        for (auto vertex : ring) {
            if (vertex >= points.size() || lastFace[vertex] == face) {
                throw std::runtime_error("invalid or repeated published corner");
            }
            lastFace[vertex] = face;
        }
        const Point origin(points[ring.front()]);
        Point       previous(points[ring.back()]);
        Point       normal(0);
        double      longest = 0;
        for (auto vertex : ring) {
            const Point current(points[vertex]);
            const auto  delta = current - previous;
            const auto  side  = std::hypot(delta.x, delta.y, delta.z);
            if (!(side > length)) {
                throw std::runtime_error("zero or short published edge");
            }
            longest = std::max(longest, side);
            normal += glm::cross(previous - origin, current - origin);
            previous = current;
        }
        if (glm::length(normal) <= std::max(2 * area, length * longest)) {
            throw std::runtime_error("degenerate published face");
        }
    }
    if (std::ranges::find(lastFace, UINT32_MAX) != lastFace.end()) {
        throw std::runtime_error("isolated published vertex");
    }
}

/**
 * @brief Independently checks unchanged source rings and a second repair of a clean result.
 * @param seed Identifies the exact set of injected defects.
 * @param degenerate Selects the collapsed-element family instead of wall and seam cases.
 * @param profile Requires the entire input except the injected duplicate to remain intact.
 * @param source Original fixture, with dense corner indices and per-corner charts.
 * @param result Published polygon buffers.
 * @param reference Intact model defining the expected number of exterior polygons.
 * @param report Commit diagnostics to compare with the independently known edit set.
 * @throws std::runtime_error If an intact face, chart, vertex or clean model was rewritten.
 */
void AuditLocality(
    uint32_t      seed,
    bool          degenerate,
    bool          profile,
    const Soup&   source,
    const Soup&   result,
    const Soup&   reference,
    const Report& report) {
    /*
     * Defects are injected at known slots. None of these fixtures requires moving
     * an existing point. Only a coarse side or a malformed ring may be replaced.
     */
    const auto family  = seed % (degenerate ? kDefectFamilies.size() : kHuntFamilies.size());
    const auto changed = [&](uint32_t face) {
        if (profile) {
            return face + 1 == source.FacesCount();
        }
        if (face >= reference.FacesCount()) {
            return true;
        }
        if (!degenerate) {
            return ((family == 4 || family == 5) && !face) ||
                   (family == 7 && face + 1 == reference.FacesCount());
        }
        return (face == 1 && (family == 1 || family == 2 || family == 7)) ||
               (face == 2 && (family == 3 || family == 7)) ||
               (face == 3 && (family == 4 || family == 7));
    };
    if ((!profile && result.FacesCount() != reference.FacesCount()) ||
        report.details_.moved_vertices_ ||
        result.FacesVerticesUv().Count() != result.FacesIndices().Count()) {
        throw std::runtime_error("unnecessary subdivision, motion or chart loss");
    }

    /*
     * Compare the actual buffers, including the starting corner and the direction.
     * Face counts may change before an untouched slot, so advance both offsets.
     */
    size_t inputSlot = 0, outputSlot = 0;
    Ring   edits;
    for (uint32_t face = 0; face < source.FacesCount(); ++face) {
        const auto inputCount  = source.FacesVerticesCount()[face];
        const auto outputCount = face < result.FacesCount() ? result.FacesVerticesCount()[face] : 0;
        if (changed(face)) {
            edits.push_back(face);
        } else {
            if (inputCount != outputCount) {
                throw std::runtime_error("intact polygon changed its valence");
            }
            for (size_t i = 0; i < inputCount; ++i) {
                const auto old = source.FacesIndices()[inputSlot + i];
                if (result.FacesIndices()[outputSlot + i] != old ||
                    result.Vertices()[old] != source.Vertices()[old] ||
                    result.FacesVerticesUv()[outputSlot + i] !=
                        source.FacesVerticesUv()[inputSlot + i]) {
                    throw std::runtime_error("unrelated corner, winding, position or UV changed");
                }
            }
        }
        inputSlot += inputCount;
        outputSlot += outputCount;
    }
    if (edits != report.changed_faces_ ||
        report.retained_faces_ + edits.size() != source.FacesCount()) {
        throw std::runtime_error("reported edits do not match the injected damage");
    }

    /*
     * A second repair must not publish anything or replace the backing buffers.
     */
    auto        clean   = result;
    const Soup& view    = clean;
    const auto* points  = view.Vertices().Data();
    const auto* indices = view.FacesIndices().Data();
    const auto* sizes   = view.FacesVerticesCount().Data();
    const auto* uv      = view.FacesVerticesUv().Data();
    Report      second;
    if (!Repair(clean, {}, &second) || !second.IsClean() || second.details_.committed_ ||
        !second.changed_faces_.empty() || points != view.Vertices().Data() ||
        indices != view.FacesIndices().Data() || sizes != view.FacesVerticesCount().Data() ||
        uv != view.FacesVerticesUv().Data()) {
        throw std::runtime_error("clean model was rebuilt");
    }
}

/**
 * @brief Verifies a conservative distance budget can prevent a speculative flat closure.
 * @param source Open shell with no point left inside the missing pyramid.
 * @param pipeline Same representation used in the unrestricted experiment.
 * @throws std::runtime_error For an accepted fill, wrong reason or altered original.
 */
void AuditMissingPeak(const Soup& source, const Pipeline& pipeline) {
    auto        candidate = source;
    const Soup& view      = candidate;
    const auto* points    = view.Vertices().Data();
    const auto* indices   = view.FacesIndices().Data();
    const auto* sizes     = view.FacesVerticesCount().Data();
    const auto* uv        = view.FacesVerticesUv().Data();

    Options limits;
    limits.max_deviation_ = .01;
    Report report;
    if (pipeline.Run(candidate, limits, &report) || !report.preservation_failed_ ||
        report.repair_error_ != RepairError::PRESERVATION || report.details_.committed_ ||
        points != view.Vertices().Data() || indices != view.FacesIndices().Data() ||
        sizes != view.FacesVerticesCount().Data() || uv != view.FacesVerticesUv().Data() ||
        !std::ranges::equal(source.Vertices().View(), view.Vertices().View()) ||
        !std::ranges::equal(source.FacesIndices().View(), view.FacesIndices().View()) ||
        !std::ranges::equal(source.FacesVerticesCount().View(), view.FacesVerticesCount().View()) ||
        !std::ranges::equal(source.FacesVerticesUv().View(), view.FacesVerticesUv().View())) {
        throw std::runtime_error("unverified large cap escaped the preservation budget");
    }

    Options measured;
    measured.require_measured_surface_ = true;
    if (pipeline.Run(candidate, measured, &report) || !report.preservation_failed_ ||
        !report.details_.inferred_surface_ || points != view.Vertices().Data() ||
        indices != view.FacesIndices().Data() || uv != view.FacesVerticesUv().Data()) {
        throw std::runtime_error("unmeasured surface was published");
    }
}

/**
 * @brief Writes a local byte comparison stream without elapsed times or object padding.
 * @param seed Input identifier in the comparison sequence.
 * @param soup Retained input or published result.
 * @param report Repair decision, affected source ids and deterministic counters.
 * @param accepted Whether the public repair call succeeded.
 */
void Snapshot(uint32_t seed, const Soup& soup, const Report& report, bool accepted) {
    /*
     * Prefix each buffer with its byte length so a different partition cannot compare equal.
     */
    const auto write = [](const auto& values) {
        const auto     bytes = std::as_bytes(std::span(values));
        const uint64_t count = bytes.size();
        std::cout.write(reinterpret_cast<const char*>(&count), sizeof(count));
        if (count) {
            std::cout.write(reinterpret_cast<const char*>(bytes.data()), count);
        }
    };
    const auto& details = report.details_;
    write(std::array<uint64_t, 26>{
        seed,
        accepted,
        uint64_t(report.repair_error_),
        report.IsClean(),
        report.retained_faces_,
        details.committed_,
        details.input_faces_,
        details.output_faces_,
        details.split_vertices_,
        details.removed_faces_,
        details.collapsed_edges_,
        details.flipped_faces_,
        details.boundary_edges_,
        details.stitched_pairs_,
        details.conformed_edges_,
        details.contact_pairs_,
        details.flipped_diagonals_,
        details.moved_vertices_,
        details.triangulated_faces_,
        details.discarded_components_,
        details.excised_triangles_,
        details.patch_passes_,
        details.reconstructed_exterior_,
        report.manifold_,
        report.watertight_,
        report.complete_});
    write(std::array{details.max_displacement_});
    write(std::array{
        details.triangulation_.status_,
        details.manifold_.status_,
        details.watertight_.status_,
        details.self_intersections_.status_,
        details.validation_.status_});
    write(details.cap_sizes_);
    write(details.rejected_faces_);
    write(report.changed_faces_);
    write(soup.Vertices().View());
    write(soup.VerticesColor().View());
    write(soup.VerticesNormal().View());
    write(soup.VerticesUv().View());
    write(soup.FacesNormal().View());
    write(soup.FacesVerticesStart().View());
    write(soup.FacesVerticesCount().View());
    write(soup.FacesIndices().View());
    write(soup.FacesVerticesUv().View());
    write(soup.LooseEdgesIndices().View());
}

/**
 * @brief Measures the public repair call separately from generation and verification.
 * @param seed Reproducible fixture number.
 * @param mode Selects a pipeline, external evaluation or pure timing pass.
 * @param file OFF input or output for the external executable.
 * @param multiplier Number of defect sites per input.
 * @return True for a clean published solid matching the target surface and volume.
 * @throws std::runtime_error For broken fixtures, invalid output or failed rollback.
 */
bool Run(uint32_t seed, std::string_view mode, const char* file, uint32_t multiplier) {
    const bool junctions  = mode == "--junctions" || mode == "--junctions-triangles";
    const bool hunt       = mode == "--hunt" || mode == "--hunt-triangles";
    const bool degenerate = mode == "--degenerate" || mode == "--degenerate-triangles";
    const bool facets     = mode == "--facets" || mode == "--facets-triangles";
    const bool adaptive   = mode == "--adaptive" || mode == "--adaptive-triangles";
    const bool peak       = mode == "--peaks" || mode == "--peaks-triangles";
    if (peak && (seed % kProfileFamilies.size() < 8 || multiplier != 1)) {
        throw std::runtime_error("measured peaks require single sites and seeds ending in 8 or 9");
    }
    const bool profile =
        peak || adaptive || facets || mode == "--fidelity" || mode == "--fidelity-triangles";
    double feature     = 0.;
    auto [soup, ideal] = junctions ? JunctionBatch(seed, multiplier)
                         : profile ? Profile(seed, feature, !multiplier, facets, adaptive)
                                   : Generate(seed, multiplier, hunt, degenerate);
    if ((!multiplier && soup.FacesCount() <= 10000) ||
        (!junctions && !profile && !hunt && !degenerate && seed >= 30000 && seed < 100000 &&
         soup.FacesCount() <= 100000)) {
        throw std::runtime_error("insufficient stress input");
    }
    if (!degenerate && IsManifold(soup)) {
        throw std::runtime_error("input lacks a non-manifold singularity");
    }

    if (!junctions &&
        (profile || hunt || degenerate ||
         (seed >= 10000 && seed < 100000 && (seed < 20000 || seed >= 30000) && seed % 5 != 4)) &&
        !Inspect(ideal).IsClean()) {
        throw std::runtime_error("reference failed solid validation");
    }
    if (mode == "--queries") {
        return Query(seed, soup);
    }
    if (mode == "--export") {
        return file && SoupIO::SaveFile(&soup, file);
    }
    const bool                    external = mode == "--external";
    Pipeline                      pipeline;
    Options                       options;
    const std::array<uint32_t, 1> invalidLock{UINT32_MAX};
    const bool                    reject = mode == "--reject";
    if (reject) {
        pipeline.strategy_ = seed % 2 ? RepairStrategy::TRIANGLES : RepairStrategy::POLYGONS;
        switch ((seed / 2) % 6) {
        case 0: soup.FacesIndices()[seed % soup.FacesIndices().Count()] = UINT32_MAX; break;
        case 1:
            soup.Vertices()[seed % soup.VerticesCount()].y = std::numeric_limits<float>::infinity();
            break;
        case 2: soup.FacesVerticesCount()[seed % soup.FacesCount()] = UINT32_MAX; break;
        case 3: options.protected_faces_ = invalidLock; break;
        case 4: pipeline.repair_manifold_ = false; break;
        case 5: options.max_changed_faces_ = 0; break;
        }
    }
    const Soup original = soup;
    if (mode.ends_with("-triangles") || mode == "--largest") {
        pipeline.strategy_               = RepairStrategy::TRIANGLES;
        pipeline.keep_largest_component_ = mode == "--largest";
    }
    const auto* points = soup.Vertices().Data();
    Report      report;
    const auto  start    = std::chrono::steady_clock::now();
    bool        accepted = false;
    if (peak) {
#ifdef TS_HAS_SOUP_ASSIST
        /*
         * Supply exactly the missing coordinate as a known measurement.
         * The rest of the reference is reserved for independent scoring.
         */
        if (ideal.VerticesCount() != original.VerticesCount() + 1) {
            throw std::runtime_error("unexpected peak fixture");
        }
        Session edit(soup);
        if (!edit.SetPeak(ideal.Vertices().View().back())) {
            throw std::runtime_error("missing simple peak rim");
        }
        accepted = edit.Repair(pipeline);
        report   = edit.LastPreview().Audit();
#else
        throw std::runtime_error("measured peaks require turbo_shape_soup_assist");
#endif
    } else if (external && file) {
        auto reference = SoupIO::LoadFile(file);
        if (!reference) {
            throw std::runtime_error("invalid external output");
        }
        soup     = std::move(*reference);
        report   = Inspect(soup);
        accepted = true;
    } else {
        accepted = pipeline.Run(soup, options, &report);
    }
    const auto elapsed =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start);
    if (mode == "--snapshot" || mode == "--snapshot-triangles") {
        Snapshot(seed, soup, report, accepted);
        return std::cout.good();
    }
    const char* family = kFamilies[seed % kFamilies.size()];
    if (junctions) {
        family = kJunctionFamilies[seed % kJunctionFamilies.size()];
    } else if (adaptive) {
        family = kAdaptiveFamilies[seed % kAdaptiveFamilies.size()];
    } else if (profile) {
        family = kProfileFamilies[seed % kProfileFamilies.size()];
    } else if (degenerate) {
        family = kDefectFamilies[seed % kDefectFamilies.size()];
    } else if (hunt) {
        family = kHuntFamilies[seed % kHuntFamilies.size()];
    } else if (seed >= 10000 && seed < 100000) {
        family = kComplexFamilies[seed % kComplexFamilies.size()];
    }
    std::cout << seed << ',' << family << ',' << original.FacesCount() << ','
              << (external ? 0. : elapsed.count()) << ',' << int(report.repair_error_) << ',';

    if (reject && accepted) {
        throw std::runtime_error("published a deliberately forbidden repair");
    }
    if (!accepted) {
        if (report.details_.committed_ || report.repair_error_ == RepairError::NONE ||
            points != soup.Vertices().Data() ||
            !std::ranges::equal(original.Vertices().View(), soup.Vertices().View()) ||
            !std::ranges::equal(original.FacesIndices().View(), soup.FacesIndices().View()) ||
            !std::ranges::equal(
                original.FacesVerticesCount().View(), soup.FacesVerticesCount().View()) ||
            !std::ranges::equal(original.FacesVerticesUv().View(), soup.FacesVerticesUv().View())) {
            throw std::runtime_error("failed edit changed input");
        }
        std::cout << (profile ? "rejected,,,,,,,\n" : "rejected,,,,,,\n");
        return reject;
    }

    if (!report.IsClean() || !soup.Check() || !soup.IsManifoldSurface(true) ||
        CheckSelfIntersections(soup) != IntersectionStatus::CLEAR) {
        if (external) {
            std::cout << "invalid," << soup.FacesCount() << ",,,,,\n";
            return false;
        }
        throw std::runtime_error("invalid publication");
    }
    bool preserved = true;
    if (!external) {
        AuditElements(soup, options);
        /*
         * Log damage to a valid end face as a separate failure so the rest
         * of an adversarial batch can run and all failing seeds are saved.
         */
        if (adaptive) {
            preserved = std::ranges::equal(original.Vertices().View(), soup.Vertices().View());
            if (pipeline.strategy_ == RepairStrategy::POLYGONS) {
                preserved &= report.changed_faces_.size() == 1 &&
                             report.changed_faces_.front() + 1 == original.FacesCount();
            }
        }
        if (profile && !adaptive && seed % kProfileFamilies.size() >= 8) {
            AuditMissingPeak(original, pipeline);
        }
        const auto& expected = peak ? ideal : original;
        if (profile && preserved &&
            !std::ranges::equal(expected.Vertices().View(), soup.Vertices().View())) {
            throw std::runtime_error("profile repair changed existing coordinates");
        }
        if (preserved && (profile || ((degenerate || hunt) && multiplier == 1)) &&
            pipeline.strategy_ == RepairStrategy::POLYGONS) {
            AuditLocality(seed, degenerate, profile, original, soup, ideal, report);
        }
    }
    if (!external && pipeline.strategy_ == RepairStrategy::TRIANGLES &&
        std::ranges::any_of(
            soup.FacesVerticesCount().View(), [](auto size) { return size != 3; })) {
        throw std::runtime_error("non-triangular publication");
    }
    if (mode == "--timing") {
        std::cout << "timed," << soup.FacesCount() << ',' << report.retained_faces_ << ",,,,\n";
        return true;
    }

    /*
     * Distinguish intended repairs to missing and buried faces from accidental shape loss.
     */
    const SurfaceSamples after(soup), reference(ideal);
    const double         scale = reference.Diagonal();
    const double         deviation =
        std::max(reference.DistanceTo(after), after.DistanceTo(reference)) / scale;
    const double volume       = std::abs(after.Volume() / reference.Volume() - 1.);
    const double featureError = profile ? deviation * scale / feature : 0.;
    const bool   known        = profile && (peak || adaptive || seed % kProfileFamilies.size() < 8);
    const auto   variant      = seed % kAdaptiveFamilies.size();
    const auto   extra        = adaptive && variant != 3 && variant != 4 ? 24u : 0u;
    const bool   topology     = !known || pipeline.strategy_ == RepairStrategy::TRIANGLES ||
                          soup.FacesCount() + extra == ideal.FacesCount();
    const bool valid =
        preserved && topology && deviation <= 1.e-5 && volume <= 1.e-5 && featureError <= 1.e-4;
    std::cout << (!preserved ? "invalid"
                  : valid    ? "clean"
                             : "deviated")
              << ',' << soup.FacesCount() << ',' << report.retained_faces_ << ',';
    if (degenerate) {
        /*
         * The damaged stream may lack a valid triangulation. Leave its two
         * distance columns empty and always compare with the known intact box.
         */
        std::cout << ",,";
    } else {
        const SurfaceSamples before(original);
        std::cout << before.DistanceTo(after) / scale << ',' << after.DistanceTo(before) / scale
                  << ',';
    }
    std::cout << deviation << ',' << volume;
    if (profile) {
        std::cout << ',' << featureError;
    }
    std::cout << '\n';
    return valid;
}

}

/**
 * @brief Emits one reproducible CSV row per case, including rejected cases.
 * @param argc Number of arguments including the executable.
 * @param argv Case count, first seed, mode, site count, then stride or external OFF path.
 * @return Nonzero for any rejection or fidelity violation.
 */
int main(int argc, char** argv) {
    const auto             count     = argc > 1 ? std::stoul(argv[1]) : 10000;
    const auto             first     = argc > 2 ? std::stoul(argv[2]) : 0;
    const std::string_view mode      = argc > 3 ? argv[3] : "--verify";
    const bool             transport = mode == "--export" || mode == "--external";
    const char*            file      = transport && argc > 5 ? argv[5] : nullptr;
    const auto             stride    = !transport && argc > 5 ? std::stoul(argv[5]) : 1;
    if (!transport && mode != "--verify" && mode != "--triangles" && mode != "--largest" &&
        mode != "--reject" && mode != "--timing" && mode != "--snapshot" &&
        mode != "--snapshot-triangles" && mode != "--queries" && mode != "--hunt" &&
        mode != "--hunt-triangles" && mode != "--degenerate" && mode != "--degenerate-triangles" &&
        mode != "--peaks" && mode != "--peaks-triangles" && mode != "--fidelity" &&
        mode != "--fidelity-triangles" && mode != "--facets" && mode != "--facets-triangles" &&
        mode != "--adaptive" && mode != "--adaptive-triangles" && mode != "--junctions" &&
        mode != "--junctions-triangles") {
        return 2;
    }
    if ((mode == "--export" || mode == "--external") && (!file || count != 1)) {
        return 2;
    }
    if (mode == "--queries") {
        std::cout
            << "seed,faces,non_manifold,open,intersecting_faces,status,edges_us,contacts_us\n";
    } else if (!mode.starts_with("--snapshot")) {
        std::cout
            << std::setprecision(12)
            << "seed,family,faces,repair_us,error,status,output,retained,lost,added,shape,volume"
            << (mode.starts_with("--peaks") || mode.starts_with("--adaptive") ||
                        mode.starts_with("--fidelity") || mode.starts_with("--facets")
                    ? ",feature_error\n"
                    : "\n");
    }
    const auto multiplier = argc > 4 ? std::stoul(argv[4]) : 1;
    if (multiplier > 2000 || !count || !stride || first >= UINT32_MAX ||
        count - 1 > (UINT32_MAX - 1 - first) / stride) {
        return 2;
    }
    size_t failed = 0;
    for (size_t iteration = 0; iteration < count; ++iteration) {
        const auto seed = first + iteration * stride;
        try {
            failed += !Run(seed, mode, file, multiplier);
        } catch (const std::exception& error) {
            std::cerr << "seed=" << seed << " " << error.what() << '\n';
            return 2;
        }
    }
    std::cerr << count << " cases, " << failed << " unexpected outcomes\n";
    return failed ? 1 : 0;
}
