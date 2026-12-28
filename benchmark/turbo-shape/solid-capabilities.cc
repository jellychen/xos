/**
 * @file solid-capabilities.cc
 * @brief Exercises each offered order and exports the exact jets used by the contact tests.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Kernel = HeldKernel;

/**
 * @brief Keeps all construction and geometry checks active in optimized builds.
 * @param ok Required invariant.
 * @param where Caller location for a failed check.
 */
void Check(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("capability check at line " + std::to_string(where.line()));
    }
}

/**
 * @brief Enumerates every request including unsupported operations and malformed enum values.
 */
void Report() {
    static_assert(Kernel::Backend() == "turbo-shape" && !Kernel::Version());

    /*
     * The row order follows the upstream construction enumeration. A zero mask means
     * this kernel cannot fulfill any order for the operation.
     */
    constexpr std::array kExpected{1u, 15u, 0u, 0u, 0u, 2u, 2u, 0u, 1u};
    for (unsigned i = 0; i < kExpected.size(); ++i) {
        const auto levels = Kernel::ContinuityLevels(static_cast<Construction>(i));
        unsigned   mask   = 0;
        if (levels) {
            Check(levels->lowest_ <= levels->highest_);
            for (unsigned j = 0; j <= 4; ++j) {
                if (levels->Builds(static_cast<Continuity>(j))) {
                    mask |= 1u << j;
                }
            }
            Check(mask && !levels->Builds(static_cast<Continuity>(255)));
        }
        Check(mask == kExpected[i]);
        std::cout << "levels " << i << ' ' << mask << '\n';
    }
    Check(!Kernel::ContinuityLevels(static_cast<Construction>(255)));
    std::cout << "backend " << Kernel::Backend() << ' ' << Kernel::Version().value_or("unknown")
              << '\n';
}

/**
 * @brief Checks positional contact against the picked top rim and the two input loft profiles.
 * @param box Source without any edits.
 * @param size Positive dimensions in model units.
 */
void CheckPosition(const HeldBody& box, Point size) {
    /*
     * Each trim must reproduce the actual straight rim in traversal order. Compare all
     * four edges with the input box to rule out coincident but misplaced trims.
     */
    const double     x = size.x, y = size.y, z = size.z;
    const std::array at{
        Point{x / 2.,      0, z},
        Point{     x, y / 2., z},
        Point{x / 2.,      y, z},
        Point{     0, y / 2., z}
    };
    const auto  patch = Kernel::PatchEdges(box, at).value();
    const auto& top   = patch.Incidence();
    Check(top.IsSheet() && top.CheckStructure() && top.Edges().Ids().size() == 4);
    const auto& chart = patch.Chart();
    const auto& frame = chart.frame_;
    const auto  loops = top.FaceLoops(0).value();
    Check(
        loops.size() == 1 && std::get<0>(loops.front()).size() == 4 && patch.Trims(0).size() == 4);
    unsigned    found = 0;
    std::size_t index = 0;
    for (const auto& [id, forward] : std::get<0>(loops.front())) {
        const auto& edge = patch.Edges()[top.Edges().Ids()[id]];
        const auto& trim = patch.Trims(0)[index++];
        const auto  a = edge.Space().Range(), b = trim.Space().Range();
        Check(edge.Space().Degree() == 1 && edge.Controls().size() == 2);
        for (unsigned i = 0; i <= 32; ++i) {
            const double t  = i / 32.;
            const auto   p  = edge.Point(std::lerp(a.x, a.y, forward ? t : 1. - t)).value();
            const auto   uv = trim.Point(std::lerp(b.x, b.y, t)).value() * chart.scale_;
            Check(glm::distance(p, frame.origin_ + frame.du_ * uv.x + frame.dv_ * uv.y) < 1.e-11);
            if (i == 0 || i == 32) {
                Check((p.x == 0. || p.x == x) && (p.y == 0. || p.y == y) && p.z == z);
            }
            if (i == 16) {
                for (unsigned j = 0; j < at.size(); ++j) {
                    if (glm::distance(p, at[j]) < 1.e-11) {
                        found |= 1u << j;
                    }
                }
            }
        }
    }
    Check(found == 15);

    /*
     * Offset the end profile to avoid accepting a simple normal extrusion. Require
     * exactly the prescribed eight vertices and the eight straight profile edges.
     */
    const Region base{
        {{0., 0.}, {x, 0.}, {x, y}, {0., y}},
        {},
        {}
    };
    auto end           = base;
    end.frame_.origin_ = {x / 16., -y / 8., z};
    const auto  loft   = Kernel::LoftRegions(std::array{base, end}).value();
    const auto& shell  = loft.Native().Shell();
    Check(
        bool(loft.Native().Check()) && !shell.geometry_ && shell.vertices_.size() == 8 &&
        shell.edges_.size() == 12);
    for (const auto& origin : {Point(0.), end.frame_.origin_}) {
        for (unsigned i = 0; i < 4; ++i) {
            const auto a = origin + Point(base.outer_[i], 0.);
            const auto b = origin + Point(base.outer_[(i + 1) % 4], 0.);
            Check(std::ranges::any_of(shell.edges_, [&](auto pair) {
                const auto p = shell.vertices_[shell.uses_[pair.x].vertex_];
                const auto q = shell.vertices_[shell.uses_[pair.y].vertex_];
                return (p == a && q == b) || (p == b && q == a);
            }));
        }
    }
}

/**
 * @brief Records rational supports and their actual first derivatives for an independent SMLib run.
 */
struct Replay {
    /**
     * @brief Input of the existing tensor evaluator and the binary native results.
     */
    std::ofstream input_, native_;

    /**
     * @brief Counts all contact stations and singular spherical parameter corners.
     */
    unsigned stations_ = 0, poles_ = 0;

    /**
     * @brief Stores one homogeneous tensor and one parameter pair in the tensor replay format.
     * @param net Original support of this seam.
     * @param uv Unmodified point returned by the trim.
     * @param jet Value and first derivatives used to measure the seam.
     */
    void Write(const Tensor& net, glm::dvec2 uv, const SurfaceJet& jet) {
        if (!input_.is_open()) {
            return;
        }
        const auto& [a, b] = net.basis_;
        input_ << a.Count() << ' ' << b.Count() << ' ' << a.Degree() << ' ' << b.Degree()
               << " 1 1\n";
        for (const auto& basis : net.basis_) {
            for (double knot : basis.Knots()) {
                input_ << knot << ' ';
            }
            input_ << '\n';
        }
        for (const auto& p : net.controls_) {
            input_ << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w << '\n';
        }
        input_ << uv.x << ' ' << uv.y << '\n';

        /*
         * The original tensor driver's first-order mode stores S, Sv and Su.
         */
        for (const auto& p : {jet.point_, jet.dv_, jet.du_}) {
            const std::array data{p.x, p.y, p.z};
            native_.write(reinterpret_cast<const char*>(data.data()), 3 * sizeof(double));
        }
    }
};

/**
 * @brief Measures every strip seam and all three boundaries of the rolling sphere.
 * @param body Accepted one-edge fillet or three-way junction.
 * @param center Center of the sphere tangent to the selected box planes.
 * @param radius Requested fillet radius in model units.
 * @param corner True when three perpendicular edges were selected.
 * @param replay Contact counters and optional independent evaluator inputs.
 */
void CheckTangency(const HeldBody& body, Point center, double radius, bool corner, Replay& replay) {
    const auto& shell = body.Native().Shell();
    Check(
        bool(body.Native().Check()) && shell.geometry_ && shell.faces_.size() == (corner ? 10 : 7));
    const auto& geometry = *shell.geometry_;
    unsigned    strips = 0, junctions = 0;
    for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
        /*
         * Straight rails join the strip to each support plane. Curved ends of a strip
         * require contact only where a spherical face joins them across that arc.
         */
        const auto  pair = shell.edges_[e];
        const auto  face = [&](auto use) { return shell.loops_[shell.uses_[use].loop_].face_; };
        const auto* a    = geometry.surfaces_[face(pair.x)].ControlNet();
        const auto* b    = geometry.surfaces_[face(pair.y)].ControlNet();
        if (a && b) {
            ++junctions;
        } else if (
            (a || b) && (!geometry.curves_[e] || geometry.curves_[e]->Space().Degree() == 1)) {
            ++strips;
        } else {
            continue;
        }

        for (unsigned i = 0; i <= 32; ++i) {
            const double         t = i / 32.;
            std::array<Point, 2> positions, normals;
            for (unsigned j = 0; j < 2; ++j) {
                const auto  use = pair[j], id = face(use);
                const auto  uv      = shell.TrimPoint(use, j ? 1. - t : t).value();
                const auto& surface = geometry.surfaces_[id];
                const auto  jet     = surface.Jet(uv.x, uv.y, 1).value();
                const auto* net     = surface.ControlNet();
                if (net) {
                    replay.Write(*net, uv, jet);
                }
                positions[j] = jet.point_;

                /*
                 * A spherical octant has a collapsed row at its pole. Resolve its normal
                 * there by the exact radius and check that same direction at every regular
                 * sample. Reject a missing normal anywhere else.
                 */
                const bool sphere = net && net->basis_[1].Degree() == 2;
                const auto normal = jet.Normal();
                if (normal) {
                    normals[j] = geometry.reversed_[id] ? -*normal : *normal;
                } else {
                    Check(sphere && (i == 0 || i == 32));
                    normals[j] = (jet.point_ - center) / radius;
                    ++replay.poles_;
                }
                if (sphere) {
                    const auto radial = (jet.point_ - center) / radius;
                    Check(std::abs(glm::length(radial) - 1.) < 1.e-11);
                    Check(glm::distance(normals[j], radial) < 1.e-11);
                }
            }
            Check(glm::distance(positions[0], positions[1]) < 1.e-11);
            Check(glm::distance(normals[0], normals[1]) < 1.e-11);
            ++replay.stations_;
        }
    }
    Check(strips == (corner ? 6u : 2u) && junctions == (corner ? 3u : 0u));
}

/**
 * @brief Exercises all eight corner orientations on boxes with independent side lengths.
 * @param seed Deterministic sample number.
 * @param replay Contact counters and optional tensor dump.
 */
void Exercise(unsigned seed, Replay& replay) {
    const Point size{
        4. + (seed * 13 % 71) / 8., 3. + (seed * 17 % 67) / 8., 2. + (seed * 19 % 59) / 8.};
    const double radius = (1. + seed % 13) / 32.;
    const auto   box    = Kernel::Hold(Box(size)).value();
    CheckPosition(box, size);

    /*
     * Select three edge midpoints at the same corner and derive the expected sphere
     * center directly from the box dimensions.
     */
    const Point corner{
        (seed & 1) ? size.x : 0., (seed & 2) ? size.y : 0., (seed & 4) ? size.z : 0.};
    const auto       center = corner + radius * (Point(1.) - 2. * corner / size);
    const std::array picks{
        Point{size.x / 2.,    corner.y,    corner.z},
        Point{   corner.x, size.y / 2.,    corner.z},
        Point{   corner.x,    corner.y, size.z / 2.}
    };
    const auto one = std::span{picks}.subspan(seed % 3, 1);
    CheckTangency(Kernel::Fillet(box, one, radius).value(), center, radius, false, replay);
    CheckTangency(Kernel::Fillet(box, picks, radius).value(), center, radius, true, replay);

    /*
     * The oversized edit must fail without changing the retained source.
     */
    Check(!Kernel::Fillet(box, picks, size.x + size.y + size.z));
    Check(bool(box.Native().Check()) && box.Native().Shell().faces_.size() == 6);
}
}

/**
 * @brief Runs capability checks with optional export for the pinned SMLib tensor driver.
 * @param argc Argument count including the executable.
 * @param argv Optional input fixture path and native binary output path.
 * @return Zero after validating all reported orders.
 */
int main(int argc, char** argv) {
    Check(argc == 1 || argc == 3);
    Report();
    Replay replay;
    if (argc == 3) {
        replay.input_.open(argv[1]);
        replay.native_.open(argv[2], std::ios::binary);
        replay.input_ << std::setprecision(17);
        Check(replay.input_ && replay.native_);
    }

    constexpr unsigned kCases = 128;
    for (unsigned i = 0; i < kCases; ++i) {
        Exercise(i, replay);
    }
    if (argc == 3) {
        replay.input_.close();
        replay.native_.close();
        Check(replay.input_ && replay.native_);
    }
    Check(replay.stations_ == 11 * 33 * kCases && replay.poles_ == 2 * kCases);
    std::cout << "cases " << kCases << " stations " << replay.stations_ << " poles "
              << replay.poles_ << '\n';
    return 0;
}
