/**
 * @file solid-proof-compare.cc
 * @brief Replays native drilling clearance queries with lossless binary64 inputs.
 */

#include "solid/construct/region.h"
#include "solid/held/held-kernel.h"

#include <bit>
#include <cmath>
#include <glm/geometric.hpp>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Parses a required binary64 value including infinity or a NaN payload.
 * @return Decoded value.
 */
double Number() {
    std::uint64_t bits;
    if (!(std::cin >> bits)) {
        throw std::runtime_error("incomplete proof case");
    }
    return std::bit_cast<double>(bits);
}

/**
 * @brief Parses three consecutive binary64 inputs.
 * @return Decoded vector.
 */
glm::dvec3 Point() {
    return {Number(), Number(), Number()};
}

/**
 * @brief Creates the corresponding native checked primitive.
 * @param kind Reference primitive code.
 * @return Inspected immutable body.
 */
HeldBody Primitive(char kind) {
    const auto      p    = Point();
    const auto      size = Point();
    const PlaneForm base{.origin_ = p};
    switch (kind) {
    case 'B': return HeldKernel::Hold(Box(size, p)).value();
    case 'C': return HeldKernel::Hold(Cylinder(size.x, size.z, base)).value();
    case 'F': return HeldKernel::Hold(Frustum(size.x, size.y, size.z, base)).value();
    case 'S': return HeldKernel::Ball(p, size.x).value();
    case 'T': return HeldKernel::Hold(Tube(size.x, .5 * size.x, size.z, base)).value();
    case 'E': {
        glm::dmat4 place(1.);
        place[1][1] = 1.5;
        place[2][2] = .5;
        place[3]    = glm::dvec4(p, 1.);
        return HeldKernel::Ball({}, size.x, place).value();
    }
    case 'U': {
        const PlaneForm tilted{
            p, {.6, .8, 0.},
             {0., 0., 1.}
        };
        return HeldKernel::Hold(Cylinder(size.x, size.z, tilted)).value();
    }
    case 'W': {
        const double a = size.x / 4.;
        const Region region{
            {{0., 0.},
             {4. * a, 0.},
             {4. * a, 2. * a},
             {3. * a, 2. * a},
             {3. * a, 6. * a},
             {0., 6. * a}},
            {{{a, a}, {a, 4. * a}, {2. * a, 4. * a}, {2. * a, a}}},
            base
        };
        return HeldKernel::Hold(Extrude(region, size.z)).value();
    }
    default: throw std::runtime_error("unknown proof solid");
    }
}

/**
 * @brief Checks immutable ownership and manifold incidence before and after a query batch.
 * @param body Checked solid.
 * @param shell Borrowed snapshot before the first query.
 */
void Check(const HeldBody& body, const Boundary* shell) {
    if (!shell || shell != &body.Native().Shell() || !shell->IsClosedManifold()) {
        throw std::runtime_error("clearance changed the shell");
    }
}

/**
 * @brief Writes one binary64 field in the reference wire format.
 * @param value Field to encode.
 */
void Scalar(double value) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
}

/**
 * @brief Writes vector components without ABI padding.
 * @param N Component count.
 * @param point Native coordinates or homogeneous controls.
 */
template <int N>
void Vector(const glm::vec<N, double>& point) {
    for (int i = 0; i < N; ++i) {
        Scalar(point[i]);
    }
}

/**
 * @brief Writes the complete knot vector of a curve or tensor axis.
 * @param basis Native spline space.
 */
void Knots(const Basis& basis) {
    std::cout << ' ' << basis.Knots().size();
    for (const auto knot : basis.Knots()) {
        Scalar(knot);
    }
}

/**
 * @brief Exports all face support inputs consumed by the independent record query.
 * @param body Checked operand.
 * @param face Native local face number.
 */
void Support(const Body& body, std::size_t face) {
    const auto exact   = body.ExactFace(face).value();
    const auto surface = exact.Parameters();
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        std::cout << " plane";
        Vector(plane->origin_);
        Vector(plane->du_);
        Vector(plane->dv_);
        return;
    }
    if (const auto* form = std::get_if<AxialForm>(&exact.surface_)) {
        if (form->kind_ == AxialKind::SPHERE) {
            std::cout << " sphere";
        } else if (form->kind_ == AxialKind::LINEAR && form->radius_ == form->end_radius_) {
            std::cout << " cylinder";
        } else {
            std::cout << " cone";
        }
        Vector(form->origin_);
        Vector(form->x_);
        Vector(glm::cross(form->z_, form->x_));
        Scalar(form->radius_);
        Scalar(std::atan2(form->end_radius_ - form->radius_, form->height_));
    } else {
        std::cout << " net";
    }
    const auto* net = surface.ControlNet();
    if (!net) {
        throw std::runtime_error("unsupported reference chart");
    }
    Knots(net->basis_[0]);
    Knots(net->basis_[1]);
    const auto nu = net->basis_[0].Count();
    const auto nv = net->basis_[1].Count();
    std::cout << ' ' << nu << ' ' << nv;
    for (std::size_t u = 0; u < nu; ++u) {
        for (std::size_t v = 0; v < nv; ++v) {
            Vector(net->controls_[v * nu + u]);
        }
    }
}

/**
 * @brief Serializes only data read by SolidCraft's run-on query. UV trims are never evaluated.
 * @param held Checked immutable operand.
 */
void Dump(const HeldBody& held) {
    const auto& body  = held.Native();
    const auto& shell = body.Shell();
    std::cout << "R";
    constexpr double zone = 2. * ZoneTolerance();
    Scalar(zone);
    std::cout << ' ' << shell.vertices_.size();
    for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
        Vector(shell.vertices_[i]);
        Scalar(held.VertexTolerance(i).value());
    }
    std::cout << ' ' << shell.edges_.size();
    for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
        const auto pair = body.EdgeVertices(i).value();
        std::cout << ' ' << pair.x << ' ' << pair.y;
        Scalar(body.EdgeTolerance(i).value());
        if (shell.geometry_ && shell.geometry_->curves_[i]) {
            const auto& curve = *shell.geometry_->curves_[i];
            std::cout << " nurbs";
            Knots(curve.Space());
            std::cout << ' ' << curve.Controls().size();
            for (const auto h : curve.Controls()) {
                Vector(h);
            }
        } else {
            std::cout << " line";
        }
    }
    std::cout << ' ' << shell.faces_.size();
    for (std::size_t f = 0; f < shell.faces_.size(); ++f) {
        Support(body, f);
        const auto& face = shell.faces_[f];
        std::cout << ' ' << face.size_;
        for (std::size_t i = face.first_; i < face.first_ + face.size_; ++i) {
            const auto edges = body.LoopEdges(i);
            std::cout << ' ' << edges.size();
            for (const auto& use : edges) {
                std::cout << ' ' << use.edge_ << ' '
                          << (use.vertex_ == body.EdgeVertices(use.edge_)->x);
                Vector(use.uv_);
                Vector(shell.uses_[use.next_].uv_);
            }
        }
    }
    std::cout << '\n';
}

}

/**
 * @brief Runs the same ordered queries as the reference executable.
 * @param argc Argument count.
 * @param argv Optional --records mode emits the checked support data.
 * @return Zero if all input was consumed and the solids remained intact.
 */
int main(int argc, char** argv) {
    const bool records = argc == 2 && std::string_view(argv[1]) == "--records";
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    char                    op;
    std::optional<HeldBody> current;
    const Boundary*         shell = nullptr;
    while (std::cin >> op) {
        if (op == 'Q') {
            const RunOnColumn column{
                Point(), Point(), Number(), Number(), Point(), Point(), Number(), Number()};
            std::cout << current.value().FacesClearOfRunOn(column) << '\n';
        } else {
            if (current) {
                Check(*current, shell);
            }
            current = Primitive(op);
            shell   = &current->Native().Shell();
            if (records) {
                Dump(*current);
            }
            Check(*current, shell);
        }
    }
    if (current) {
        Check(*current, shell);
    }
    return 0;
}
