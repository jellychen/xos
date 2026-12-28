/**
 * @file solid-morph-compare.cc
 * @brief Compares held surface transfer on oriented planes and a crowned control face.
 */

#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/skin-separation.h"

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Kernel = HeldKernel;

/**
 * @brief Requires an invariant independently of assertion settings.
 * @param pass Expected condition.
 * @param reason Failure description.
 */
void Require(bool pass, const char* reason) {
    if (!pass) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Builds the independently checked destination control solid.
 * @param kind Plane layout or crowned face.
 * @param w Native U length.
 * @param h Native V length.
 * @param rise Offset of the middle Bezier control.
 * @return Held solid and index of its tested face.
 */
std::pair<HeldBody, std::size_t> Control(unsigned kind, double w, double h, double rise) {
    if (kind == 1) {
        return {Kernel::Hold(Box({1., w, h}, {3., -5., -6.})).value(), 3};
    }
    // Preserve the same top face and use clearance below the recessed control pole.
    const double depth  = kind == 2 && rise < 0. ? 1. - rise : 1.;
    auto         result = Box({w, h, depth}, {-5., -6., 4. - depth});
    if (kind == 2) {
        const auto&              shell = result.Shell();
        std::vector<TrimmedFace> faces(6);
        for (unsigned i = 0; i < 6; ++i) {
            for (const auto& use : result.FaceEdges(i)) {
                faces[i].outer_.push_back(use.vertex_);
            }
            faces[i].surface_ = Surface::Plane(shell.faces_[i].plane_);
        }
        std::vector<glm::dvec4> points;
        for (unsigned v = 0; v < 3; ++v) {
            for (unsigned u = 0; u < 3; ++u) {
                points.emplace_back(
                    -5. + .5 * w * u, -6. + .5 * h * v, 4. + (u == 1 && v == 1 ? rise : 0.), 1.);
            }
        }
        const auto basis  = Basis::Uniform(2).value();
        faces[1].surface_ = Surface::Nurbs(basis, basis, points);
        result            = Body::FromPatches(shell.vertices_, faces);
    }
    return {Kernel::Hold(result).value(), kind == 3 ? 77 : 1};
}

/**
 * @brief Writes every vertex and fitted edge and patch control in the same format as Rust.
 * @param result Held, fully checked geometry.
 */
void Emit(const HeldBody& result) {
    const auto& body = result.Native();
    const auto& s    = body.Shell();
    const auto& g    = s.geometry_;
    Require(
        body.Check(CheckLevel::ALL) && s.IsClosedManifold() && body.Volume() > 0., "invalid solid");
    std::cout << "ok " << s.vertices_.size() << ' ' << s.edges_.size() << ' ' << s.faces_.size()
              << ' ' << body.Volume();
    const auto print = [](const auto& p) { std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z; };
    for (auto p : s.vertices_) {
        print(p);
    }
    for (unsigned i = 0; i < s.edges_.size(); ++i) {
        if (!g || !g->curves_[i]) {
            std::cout << " 0";
            continue;
        }
        const auto& curve = *g->curves_[i];
        std::cout << ' ' << curve.Space().Count() << ' ' << curve.Space().Degree();
        for (auto p : curve.Controls()) {
            print(p);
        }
    }
    for (unsigned i = 0; i < s.faces_.size(); ++i) {
        const auto* net = g ? g->surfaces_[i].ControlNet() : nullptr;
        if (!net) {
            std::cout << " 0";
            continue;
        }
        const auto u = net->basis_[0].Count(), v = net->basis_[1].Count();
        std::cout << ' ' << u << ' ' << v << ' ' << net->basis_[0].Degree() << ' '
                  << net->basis_[1].Degree();
        for (unsigned j = 0; j < u; ++j) {
            for (unsigned k = 0; k < v; ++k) {
                print(net->controls_[k * u + j]);
            }
        }
    }
    std::cout << std::endl;
}

/**
 * @brief Replays one ordered input stream through the public held entry point.
 */
void Compare() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        unsigned           kind, flags;
        double             w, h, rise;
        Point              at, d;
        HeldMorph          options;
        if (!(in >> kind >> w >> h >> rise >> at.x >> at.y >> at.z >> options.scale_ >>
              options.tolerance_ >> flags >> d.x >> d.y >> d.z)) {
            throw std::runtime_error("fixture row");
        }
        if (flags & 16) {
            options.along_ = d;
        }
        options.swap_uv_   = flags & 4;
        options.flip_u_    = flags & 1;
        options.flip_v_    = flags & 2;
        options.translate_ = flags & 8;
        std::vector<std::size_t> faces;
        std::size_t              f;
        while (in >> f) {
            faces.push_back(f);
        }
        options.faces_             = faces;
        const auto source          = Kernel::Hold(Box({2., 4., 2.}, at)).value();
        const auto base            = Kernel::Hold(Box({10., 12., 1.}, {-5., -6., -1.})).value();
        const auto [control, face] = Control(kind, w, h, rise);
        const auto out = Kernel::Morph(source, base, 1, kind == 4 ? base : control, face, options);
        if (out) {
            Emit(*out);
        } else {
            std::cout << "rejected" << std::endl;
        }
    }
}

/**
 * @brief Exercises the tighter full-rim bound with independent mutations of a copied seam.
 * @param body Accepted curved morph with separately interpolated spatial edges.
 */
void Seams(const Body& body) {
    auto shell                  = body.Shell();
    auto geometry               = std::make_shared<TrimGeometry>(*shell.geometry_);
    shell.geometry_             = geometry;
    auto&            g          = *geometry;
    constexpr double resolution = 1.e-9;
    bool             checked    = false;
    for (const auto edge : shell.edges_) {
        const auto a = edge.x, b = edge.y;
        if (g.maps_[a].gap_ + g.maps_[b].gap_ <= resolution) {
            continue;
        }
        const auto first  = shell.loops_[shell.uses_[a].loop_].face_;
        const auto second = shell.loops_[shell.uses_[b].loop_].face_;
        const auto pass   = [&](std::size_t budget = 100000) {
            return Detail::SeparateSeam(shell, first, second, resolution, budget);
        };
        Require(pass(), "matched natural rims");
        Require(!pass(1), "seam budget");
        auto& nodes = g.maps_[a].nodes_;
        std::swap(nodes.front(), nodes.back());
        Require(!pass(), "wrong edge direction");
        std::swap(nodes.front(), nodes.back());

        auto&       surface  = g.surfaces_[first];
        const auto  original = surface;
        const auto& net      = *original.ControlNet();
        const auto  side     = g.sides_[a];
        const auto  w = net.basis_[0].Count(), h = net.basis_[1].Count();
        const auto  mid      = side < 2 ? w * ((side & 1) ? h - 1 : 0) + w / 2
                                        : w * (h / 2) + ((side & 1) ? w - 1 : 0);
        auto        controls = net.controls_;
        controls[mid].x += 4. * resolution;
        surface = Surface::Nurbs(net.basis_[0], net.basis_[1], controls);
        Require(surface && !pass(), "over-tolerance interior pole");
        controls[mid] = net.controls_[mid] * 2.;
        surface       = Surface::Nurbs(net.basis_[0], net.basis_[1], controls);
        Require(surface && !pass(), "rational weights");

        auto  basis  = net.basis_;
        auto& axis   = basis[side < 2 ? 0 : 1];
        auto  knots  = std::vector<double>(axis.Knots().begin(), axis.Knots().end());
        auto& center = knots[axis.Degree() + 1];
        center       = std::nextafter(center, axis.Range().y);
        axis         = Basis::Adopt(axis.Degree(), std::move(knots)).value();
        surface      = Surface::Nurbs(basis[0], basis[1], net.controls_);
        Require(surface && !pass(), "one-ulp knot mismatch");
        surface = original;
        Require(pass(), "seam restoration");
        checked = true;
    }
    Require(checked, "no independently fitted seam tested");
}

/**
 * @brief Checks projection options, cancellation, invalid data and immutable identity.
 */
void Smoke() {
    const auto source        = Kernel::Hold(Box({2., 4., 2.}, {-1., -2., 1.})).value();
    const auto base          = Kernel::Hold(Box({10., 12., 1.}, {-5., -6., -1.})).value();
    const auto [control, id] = Control(0, 10., 12., 0.);
    const auto moved         = Kernel::Morph(source, base, 1, control, id);
    Require(
        moved && glm::distance(moved->Native().Centroid(), Point{0., 0., 6.}) < 1.e-12,
        "rigid transfer");
    const auto [stretched, to] = Control(0, 12., 24., 0.);
    const auto edit            = Kernel::Morph(source, base, 1, stretched, to);
    Require(edit && std::abs(edit->Native().Volume() - 38.4) < 1.e-10, "bicubic fit");
    const auto mesh = edit->Native().Triangulate(.02);
    Require(mesh && !mesh.triangles_.empty(), "display");
    const auto [crown, face] = Control(2, 10., 12., 2.);
    const auto curved        = Kernel::Morph(source, base, 1, crown, face);
    Require(curved && curved->Native().Check(CheckLevel::ALL), "curved lift");
    Seams(curved->Native());
    HeldMorph options;
    options.scale_  = 0.;
    const auto same = Kernel::Morph(source, base, 1, control, id, options);
    Require(same && &same->Native().Shell() == &source.Native().Shell(), "zero scale");
    options.along_ = Point{};
    Require(!Kernel::Morph(source, base, 1, control, id, options), "zero direction");
    options.along_ = Point{std::numeric_limits<double>::quiet_NaN(), 0., 1.};
    Require(!Kernel::Morph(source, base, 1, control, id, options), "nonfinite");
    Require(source.Native().Centroid() == Point(0., 0., 2.), "source mutation");
    CancelToken token;
    token.Cancel();
    WorkScope scope(token);
    Require(!Kernel::Morph(source, base, 1, control, id), "cancel");
}
}

/**
 * @brief Runs the local checks or emits records for cross-implementation comparison.
 * @param argc Argument count.
 * @param argv Optional comparison flag.
 * @return Zero after all requested checks.
 */
int main(int argc, char** argv) {
    std::cout << std::setprecision(17);
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        Compare();
    } else {
        Smoke();
        std::cout << "morph checks passed\n";
    }
}
