/**
 * @file solid-display-compare.cc
 * @brief Replays native display plans, exact chart lifts and ordered CPU meshes.
 */

#include "solid/held/held-kernel.h"
#include "solid/construct/region.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Requires the comparison to fail on inconsistent plan data.
 * @param test Invariant under test.
 */
void Require(bool test) {
    if (!test) {
        throw std::runtime_error("display plan invariant failed");
    }
}

/**
 * @brief Reads one binary64 scalar encoded as an unsigned decimal bit pattern.
 * @return Value without decimal rounding.
 */
double Read() {
    std::uint64_t x;
    Require(bool(std::cin >> x));
    return std::bit_cast<double>(x);
}

/**
 * @brief Writes a little-endian wire integer on the reference platform.
 * @param n Value.
 */
void Word(std::uint64_t n) {
    static_assert(std::endian::native == std::endian::little);
    std::cout.write(reinterpret_cast<const char*>(&n), sizeof(n));
}

/**
 * @brief Preserves the original binary64 payload.
 * @param n Scalar.
 */
void Scalar(double n) {
    Word(std::bit_cast<std::uint64_t>(n));
}

/**
 * @brief Writes a vector without padding.
 * @param p Value to export.
 */
void Vector(const auto& p) {
    for (int i = 0; i < p.length(); ++i) {
        Scalar(p[i]);
    }
}

/**
 * @brief Builds the requested checked operand.
 * @param kind Workload identifier.
 * @param p Origin.
 * @param s Primary dimensions.
 * @return A checked snapshot.
 */
HeldBody Build(char kind, glm::dvec3 p, glm::dvec3 s) {
    const PlaneForm frame{.origin_ = p};
    switch (kind) {
    case 'B': return HeldKernel::Hold(Box(s, p)).value();
    case 'C': return HeldKernel::Hold(Cylinder(s.x, s.z, frame)).value();
    case 'F': return HeldKernel::Hold(Frustum(s.x, s.y, s.z, frame)).value();
    case 'S': return HeldKernel::Ball(p, s.x).value();
    case 'T': return HeldKernel::Hold(Tube(s.x, .5 * s.x, s.z, frame)).value();
    case 'U':
        return HeldKernel::Hold(Cylinder(
                                    s.x,
                                    s.z,
                                    {
                                        p, {.6, .8, 0.},
                                         {0., 0., 1.}
        }))
            .value();
    case 'E': {
        glm::dmat4 m(1.);
        m[1][1] = 1.2;
        m[2][2] = -.8;
        m[3]    = glm::dvec4(p, 1.);
        return HeldKernel::Ball({}, s.x, m).value();
    }
    case 'H': {
        const double a = .25 * s.x;
        const Region region{
            {{0., 0.},
             {4. * a, 0.},
             {4. * a, 2. * a},
             {3. * a, 2. * a},
             {3. * a, 6. * a},
             {0., 6. * a}},
            {{{a, a}, {a, 4. * a}, {2. * a, 4. * a}, {2. * a, a}}},
            frame
        };
        return HeldKernel::Hold(Extrude(region, s.z)).value();
    }
    default: throw std::runtime_error("unknown display shape");
    }
}

/**
 * @brief Serializes the neutral edge and adjacency arrays.
 * @param plan Checked viewport plan.
 */
void Edges(const TessPlan& plan) {
    Word(plan.edges_.size());
    for (std::size_t e = 0; e < plan.edges_.size(); ++e) {
        Word(plan.edge_faces_[e].size());
        for (auto f : plan.edge_faces_[e]) {
            Word(f);
        }
        Word(plan.edges_[e].size());
        for (const auto p : plan.edges_[e]) {
            Vector(p);
        }
    }
}

/**
 * @brief Writes the chart in the exact knot and control order expected by cad_mesh.
 * @param s Native evaluator.
 */
void Chart(const Surface& s) {
    if (const auto* plane = std::get_if<PlaneForm>(s.Form())) {
        Word(0);
        Vector(plane->origin_);
        Vector(plane->du_);
        Vector(plane->dv_);
        return;
    }
    const auto* t = s.ControlNet();
    Require(t != nullptr);
    Word(1);
    for (const auto& b : t->basis_) {
        Word(b.Degree());
    }
    for (const auto& b : t->basis_) {
        Word(b.Knots().size());
        for (const double x : b.Knots()) {
            Scalar(x);
        }
    }
    Word(s.Domain().period_.x > 0.);
    Word(s.Domain().period_.y > 0.);
    for (const auto p : t->controls_) {
        Vector(p);
    }
}

/**
 * @brief Exports all face data for original Rust plan evaluation.
 * @param plan Borrowed C++ display plan.
 */
void Data(const TessPlan& plan) {
    Word(plan.faces_.size());
    for (const auto& f : plan.faces_) {
        Chart(plan.surfaces_[f.surface_]);
        Word(f.face_);
        Word(f.surface_);
        Word(f.flip_);
        Word(f.uv_.size());
        for (auto uv : f.uv_) {
            Vector(uv);
        }
        Word(f.fixed_.size());
        for (auto p : f.fixed_) {
            Vector(p);
        }
        Word(f.triangles_.size());
        for (auto t : f.triangles_) {
            Word(t.x);
            Word(t.y);
            Word(t.z);
        }
    }
    Edges(plan);
}

/**
 * @brief Writes tensor charts and the corresponding native derivative inputs or results.
 * @param plan Display support table.
 * @param input Selects control nets and UVs instead of CPU results.
 */
void Tensors(const TessPlan& plan, bool input) {
    for (const auto& f : plan.faces_) {
        const auto& s = plan.surfaces_[f.surface_];
        if (!s.ControlNet()) {
            continue;
        }
        if (input) {
            Chart(s);
            Word(f.uv_.size());
        }
        for (auto uv : f.uv_) {
            if (input) {
                Vector(uv);
            } else {
                const auto sample = s.Jet(uv.x, uv.y, 1).value();
                Vector(s.Point(uv.x, uv.y).value());
                Vector(sample.du_);
                Vector(sample.dv_);
            }
        }
    }
}

/**
 * @brief Writes evaluated CPU streams in the layout used by the reference program.
 * @param plan Complete viewport data.
 */
void Emit(const TessPlan& plan) {
    const auto  mesh  = plan.Evaluate().value();
    std::size_t fixed = 0, covered = 0;
    for (const auto& f : plan.faces_) {
        fixed += f.fixed_.size();
    }
    for (bool yes : plan.FacesWithTriangles(plan.faces_.size())) {
        covered += yes;
    }
    Word(plan.surfaces_.size());
    Word(plan.VertexCount());
    Word(covered);
    Word(fixed);
    Word(mesh.positions_.size());
    for (std::size_t i = 0; i < mesh.positions_.size(); ++i) {
        Vector(mesh.positions_[i]);
        Vector(mesh.normals_[i]);
    }
    Word(mesh.triangles_.size());
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto t = mesh.triangles_[i];
        Word(t.x);
        Word(t.y);
        Word(t.z);
        Word(mesh.triangle_faces_[i]);
    }
    Edges(plan);
}

/**
 * @brief Verifies source identity, native coordinates, seam incidence and all node ranges.
 * @param body Held snapshot.
 * @param chord Requested chord.
 * @param angle Requested facet angle.
 * @return Complete independent viewport plan.
 */
std::shared_ptr<const TessPlan> Checked(HeldBody body, double chord, double angle) {
    const auto& source = body.Native();
    const auto* shell  = &source.Shell();
    const auto  plan   = body.DisplayPlan(chord, angle);
    Require(plan && shell == &source.Shell() && shell->IsClosedManifold());
    Require(
        plan->surfaces_.size() == shell->faces_.size() &&
        plan->faces_.size() == shell->faces_.size());
    Require(
        plan->edges_.size() == shell->edges_.size() &&
        plan->edge_faces_.size() == shell->edges_.size());
    Require(!plan->Node(plan->faces_.size(), 0));
    for (std::size_t e = 0; e < plan->edges_.size(); ++e) {
        const auto  pair     = source.EdgeVertices(e).value();
        const auto  faces    = source.EdgeFaces(e).value();
        const auto& points   = plan->edges_[e];
        const auto& adjacent = plan->edge_faces_[e];
        Require(
            points.front() == shell->vertices_[pair.x] &&
            points.back() == shell->vertices_[pair.y]);
        Require(
            adjacent.size() == (faces.x == faces.y ? 1U : 2U) && adjacent.front() == faces.x &&
            adjacent.back() == faces.y);
    }
    for (std::size_t i = 0; i < plan->faces_.size(); ++i) {
        const auto& f = plan->faces_[i];
        Require(f.face_ == i && f.surface_ == i && !plan->Node(i, f.uv_.size()));
        std::size_t k = 0;
        for (const auto& loop : source.FaceLoops(i)) {
            for (auto u = loop.first_; u < loop.first_ + loop.size_; ++u) {
                const auto  edge = shell->uses_[u].edge_;
                const auto& line = plan->edges_[edge];
                for (std::size_t j = 0; j + 1 < line.size(); ++j) {
                    Require(
                        f.fixed_.at(k++) ==
                        line[shell->edges_[edge].x == u ? j : line.size() - 1 - j]);
                }
            }
        }
        Require(k == f.fixed_.size());
        for (std::size_t j = 0; j < f.uv_.size(); ++j) {
            const auto p         = shell->FacePoint(i, f.uv_[j]).value();
            const auto [lift, n] = plan->Node(i, j).value();
            Require(glm::distance(p, lift) < 1.e-9 && std::abs(glm::length(n) - 1.) < 1.e-12);
        }
    }
    return plan;
}
}

/**
 * @brief Replays the fixed comparison workload.
 * @param argc Argument count.
 * @param argv Optional wire export mode.
 * @return Zero when all checks passed.
 */
int main(int argc, char** argv) {
    using namespace XOS::TS::Solid;
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    const std::string_view mode = argc == 2 ? argv[1] : "";
    char                   kind;
    while (std::cin >> kind) {
        const glm::dvec3 p{Read(), Read(), Read()}, s{Read(), Read(), Read()};
        const double     chord = Read(), angle = Read();
        const auto       plan = Checked(Build(kind, p, s), chord, angle);
        if (mode == "--data") {
            Data(*plan);
        } else if (mode == "--tensors" || mode == "--jets") {
            Tensors(*plan, mode == "--tensors");
        } else {
            Emit(*plan);
        }
    }
    return 0;
}
