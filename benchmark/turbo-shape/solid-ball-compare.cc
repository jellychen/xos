/**
 * @file solid-ball-compare.cc
 * @brief Compares native ball records and independently checks the placed shell and mesh.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmLoop.h>
#include <SmPrimitiveCreation.h>
#include <SmSphere.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#include <glm/glm.hpp>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <limits>
#include <memory>
#include <numbers>
#include <string_view>

namespace {
/**
 * @brief Writes a group of numeric fields in native order.
 * @param values Fields to serialize.
 */
template <class... Values>
void Write(Values... values) {
    ((std::cout << values << ' '), ...);
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Writes the complete parameter vector including endpoint multiplicities.
 * @param s Native face support.
 * @param direction Parameter direction.
 * @return True if all knots are available.
 */
bool Knots(const SmBSplineSurface& s, SmSurfParamType direction) {
    SmTArray<double> knots;
    SmTArray<ULONG>  counts;
    if (s.GetKnots(direction, knots, &counts) != SM_SUCCESS) {
        return false;
    }
    for (unsigned i = 0; i < knots.GetSize(); ++i) {
        for (unsigned j = 0; j < counts[i]; ++j) {
            Write(knots[i]);
        }
    }
    return true;
}

/**
 * @brief Reads both the native edge and the original unprojected support.
 * @param body Newly created reference ball.
 * @return True if the record has a single oriented meridian and valid spline data.
 */
bool Report(SmBrep& body) {
    SmTArray<SmFace*>   faces;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmVertex*> vertices;
    body.GetFaces(faces);
    body.GetEdges(edges);
    body.GetVertices(vertices);
    if (faces.GetSize() != 1 || edges.GetSize() != 1 || vertices.GetSize() != 2) {
        return false;
    }
    SmTArray<SmLoop*>    loops;
    SmTArray<SmEdgeuse*> uses;
    faces[0]->GetLoops(loops);
    if (loops.GetSize() != 1) {
        return false;
    }
    loops[0]->GetEdgeuses(uses);
    if (uses.GetSize() != 2 || uses[0]->GetEdge() != edges[0] || uses[1]->GetEdge() != edges[0]) {
        return false;
    }
    const auto* s = dynamic_cast<const SmBSplineSurface*>(faces[0]->GetSurface());
    const auto* c = dynamic_cast<const SmBSplineCurve*>(edges[0]->GetCurve());
    if (!s || !c) {
        return false;
    }
    Write(
        1,
        faces.GetSize(),
        edges.GetSize(),
        vertices.GetSize(),
        uses[0]->GetOrientation() == SM_OT_SAME,
        uses[1]->GetOrientation() == SM_OT_SAME,
        dynamic_cast<const SmSphere*>(s) != nullptr);
    for (auto* v : {edges[0]->GetStartVertex(), edges[0]->GetEndVertex()}) {
        const auto p = v->GetPoint();
        Write(p.x, p.y, p.z);
    }
    if (!Knots(*s, SM_SP_U) || !Knots(*s, SM_SP_V)) {
        return false;
    }
    SmPoint3d p;
    double    w;
    for (unsigned u = 0; u < 9; ++u) {
        for (unsigned v = 0; v < 5; ++v) {
            if (s->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, u, v, p, w) != SM_SUCCESS) {
                return false;
            }
            Write(p.x, p.y, p.z, w);
        }
    }
    SmTArray<double> knots;
    if (c->GetKnotsAll(knots) != SM_SUCCESS) {
        return false;
    }
    for (unsigned i = 0; i < knots.GetSize(); ++i) {
        Write(knots[i]);
    }
    for (unsigned j = 0; j < c->GetNumberControlPoints(); ++j) {
        if (c->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, j, p, w) != SM_SUCCESS) {
            return false;
        }
        Write(p.x, p.y, p.z, w);
    }
    Write(double(SmTol::GetZoneTol3d(edges[0])));
    return true;
}
#else
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks welded incidence, winding and the true native parameter coordinates.
 * @param body Placed body.
 * @param center Placed center in world space.
 * @param inverse Inverse of the placed linear axes.
 * @param tolerance Positive chord budget.
 * @return True if every triangle and each pair of adjacent triangles passes.
 */
bool Mesh(const Body& body, Point center, const glm::dmat3& inverse, double tolerance) {
    const auto m = body.Triangulate(tolerance, center);
    if (!m || m.deviation_ > tolerance || m.triangles_.empty() ||
        m.triangles_.size() != m.triangle_faces_.size()) {
        return false;
    }
    const auto gradient = glm::transpose(inverse) * inverse;
    std::map<std::pair<unsigned, unsigned>, std::pair<int, int>> edges;
    std::size_t                                                  vertices = 0;
    for (std::size_t i = 0; i < m.positions_.size(); ++i) {
        const auto j = m.weld_[i];
        const auto p = body.Shell().FacePoint(0, m.uvs_[i]);
        if (j >= m.positions_.size() || m.weld_[j] != j || m.positions_[i] != m.positions_[j] ||
            !p || glm::length(*p - center - Point(m.positions_[i])) > tolerance * 1.e-3 ||
            std::abs(glm::length(m.normals_[i]) - 1.) > 1.e-6 ||
            !(glm::length(glm::normalize(gradient * (*p - center)) - Point(m.normals_[i])) <
              1.e-6)) {
            return false;
        }
        vertices += j == i;
    }
    for (std::size_t i = 0; i < m.triangles_.size(); ++i) {
        const auto  t = m.triangles_[i];
        const Point a(m.positions_[t.x]), b(m.positions_[t.y]), c(m.positions_[t.z]);
        if (m.triangle_faces_[i] != 0 || !(glm::dot(glm::cross(b - a, c - a), a) > 0.)) {
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            const auto u = m.weld_[t[j]], v = m.weld_[t[(j + 1) % 3]];
            auto& [count, balance] = edges[std::minmax(u, v)];
            ++count;
            balance += u < v ? 1 : -1;
        }
    }
    return vertices + m.triangles_.size() == edges.size() + 2 &&
           std::ranges::all_of(edges, [](const auto& p) { return p.second == std::pair{2, 0}; });
}

/**
 * @brief Rejects a seam break, a displaced pole and interior corruption of a copied shell.
 * @param body Immutable original.
 * @return True if only the untouched copy passes.
 */
bool Corruption(const Body& body) {
    const auto held     = HeldTopology::FromBody(body);
    const auto topology = held ? Topology::Canonical(*held) : std::nullopt;
    if (!topology || !topology->CheckStructure() || topology->IsSheet() ||
        !topology->FaceNeighbours(0).empty()) {
        return false;
    }
    auto shell           = body.Shell();
    shell.uses_[1].twin_ = 1;
    if (shell.IsClosedManifold()) {
        return false;
    }
    shell = body.Shell();
    shell.vertices_[0].z += .001;
    if (shell.Check()) {
        return false;
    }
    shell           = body.Shell();
    auto   geometry = std::make_shared<TrimGeometry>(*shell.geometry_);
    Tensor net      = *geometry->surfaces_[0].ControlNet();
    net.controls_[20].x += .125;
    geometry->surfaces_[0] = Surface::Nurbs(std::move(net));
    shell.geometry_        = geometry;
    return !shell.IsClosedManifold() && body.Check();
}

/**
 * @brief Tests the ball against its affine equation and mass invariants.
 * @param body Local body.
 * @param center Unplaced center.
 * @param r Source radius.
 * @param map Placement in column order.
 * @param mesh Request the more expensive mesh checks.
 * @return True on correct geometry and topology.
 */
bool Verify(const Body& body, Point center, double r, const glm::dmat4& map, bool mesh) {
    const auto& shell  = body.Shell();
    const auto  exact  = body.ExactFace(0);
    const auto  bounds = body.Bounds();
    const auto  report = body.Check();
    const auto  counts = body.Counts();
    if (!report || !exact || !bounds || counts.faces_ != 1 || counts.edges_ != 1 ||
        counts.vertices_ != 2 || !body.FaceNeighbours(0).empty() ||
        body.FaceEdgeIndices(0) != std::vector<std::uint32_t>{0} ||
        body.EdgeFaces(0) != glm::uvec2(0) || body.EdgeVertices(0) != glm::uvec2(0, 1) ||
        !body.FaceArea(0) || *body.FaceArea(0) != body.Area() || !body.CentralMoments()) {
        return false;
    }
    const Point      o(map * glm::dvec4(center, 1.));
    const glm::dmat3 a(map);
    const auto       inv = glm::inverse(a);
    const double volume  = 4. * std::numbers::pi * r * r * r * std::abs(glm::determinant(a)) / 3.;
    const double size    = r * std::max({glm::length(a[0]), glm::length(a[1]), glm::length(a[2])});
    if (std::abs(body.Volume() / volume - 1.) > 1.e-8 ||
        glm::length(body.Centroid() - o) > 1.e-8 * size ||
        !(body.Area() > 0. && std::isfinite(body.Area()))) {
        return false;
    }
    const auto moments = (volume * r * r / 5.) * a * glm::transpose(a);
    for (int k = 0; k < 3; ++k) {
        const double span = r * glm::length(glm::transpose(a)[k]);
        if (std::abs(bounds->first[k] - o[k] + span) > 1.e-8 * size ||
            std::abs(bounds->second[k] - o[k] - span) > 1.e-8 * size ||
            glm::length((*body.CentralMoments())[k] - moments[k]) > 1.e-7 * volume * size * size) {
            return false;
        }
    }
    if (const auto* tag = std::get_if<AxialForm>(&exact->surface_)) {
        if (tag->kind_ != AxialKind::SPHERE || exact->FormTurns() != (glm::determinant(a) < 0.) ||
            std::abs(body.Area() / (4. * std::numbers::pi * tag->radius_ * tag->radius_) - 1.) >
                1.e-12 ||
            std::abs(report.minimum_length_ / (std::numbers::pi * tag->radius_) - 1.) > 1.e-8) {
            return false;
        }
    }
    const auto read = ControlNets::FaceNet(body, 0);
    if (std::holds_alternative<AxialForm>(exact->surface_)
            ? read.status_ != NetStatus::NOT_SPLINE
            : (!read || read.points_.size() != 45 || read.trimmed_)) {
        return false;
    }
    for (unsigned j = 0; j <= 8; ++j) {
        const double t    = j / 8.;
        const auto   edge = shell.EdgePoint(0, t);
        for (unsigned i = 0; i <= 8; ++i) {
            const auto p = shell.FacePoint(0, {i / 8., t});
            if (!p || std::abs(glm::length(inv * (*p - o)) / r - 1.) > 1.e-8) {
                return false;
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto uv = shell.TrimPoint(i, i ? t : 1. - t);
            if (!edge || !uv || *uv != glm::dvec2(glm::determinant(a) < 0. ? 1 - i : i, t)) {
                return false;
            }
            const auto p = shell.FacePoint(0, *uv);
            if (!p || glm::length(*p - *edge) > 1.e-9 * size) {
                return false;
            }
        }
    }
    return !mesh || (Mesh(body, o, inv, .025 * size) && Corruption(body));
}

/**
 * @brief Emits the immutable native record without projecting or reordering weights.
 * @param body Verified one-face body.
 */
void Report(const Body& body) {
    const auto& shell = body.Shell();
    const auto  edge  = *body.EdgeVertices(0);
    const auto& g     = *shell.geometry_;
    const auto& curve = *g.curves_[0];
    const auto& net   = *g.surfaces_[0].ControlNet();
    Write(
        1,
        shell.faces_.size(),
        shell.edges_.size(),
        shell.vertices_.size(),
        shell.edges_[0].x == 0,
        shell.edges_[0].x == 1,
        std::holds_alternative<AxialForm>(body.ExactFace(0)->surface_));
    for (unsigned i : {edge.x, edge.y}) {
        const auto p = shell.vertices_[i];
        Write(p.x, p.y, p.z);
    }
    for (const auto& basis : net.basis_) {
        for (double t : basis.Knots()) {
            Write(t);
        }
    }
    for (unsigned u = 0; u < 9; ++u) {
        for (unsigned v = 0; v < 5; ++v) {
            const auto h = net.controls_[u + 9 * v];
            Write(h.x, h.y, h.z, h.w);
        }
    }
    for (double t : curve.Space().Knots()) {
        Write(t);
    }
    for (const auto h : curve.Controls()) {
        Write(h.x, h.y, h.z, h.w);
    }
    Write(*body.EdgeTolerance(0));
}

/**
 * @brief Checks invalid inputs, immutable history and packed-coordinate budgets.
 * @return True on safe refusal or exact restoration of the source.
 */
bool Guards() {
    const auto inf      = std::numeric_limits<double>::infinity();
    auto       singular = glm::dmat4(1.);
    singular[1]         = singular[0];
    auto projective     = glm::dmat4(1.);
    projective[1].w     = .1;
    if (Ball({}, 0.) || Ball({}, -1.) || Ball({}, 1.e-12) || Ball({}, inf) ||
        Ball(Point(inf), 1.) || Ball({}, 1., singular) || Ball({}, 1., projective)) {
        return false;
    }
    const auto  a = Ball({}, 1.);
    const auto  b = Ball(Point(1.e6), 2.);
    BodyHistory history;
    if (!a || !b || !history.Commit(a) || !history.Commit(b) ||
        b.Triangulate(.001).status_ != MeshStatus::PRECISION ||
        !b.Triangulate(.001, b.Centroid()) || a.Triangulate(2.e-7).status_ != MeshStatus::BUDGET) {
        return false;
    }
    for (unsigned i = 0; i < 128; ++i) {
        if (!history.Undo() || history.Current().Shell().geometry_ != a.Shell().geometry_ ||
            !history.Redo() || history.Current().Shell().geometry_ != b.Shell().geometry_) {
            return false;
        }
    }
    return true;
}
#endif
}

/**
 * @brief Processes center, radius and three Cartesian entries of each placement column.
 * @param argc Argument count.
 * @param argv Optional mesh, held placement or timing mode.
 * @return Nonzero on an invalid record or failed invariant.
 */
int main(int argc, char** argv) {
#ifndef TS_REFERENCE_SMLIB
    if (!Guards()) {
        return 6;
    }
#endif
    const auto mode = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    const bool time = mode == "--time";
    std::cout << std::setprecision(17);
    double   x, y, z, r;
    unsigned row = 0;
    while (std::cin >> x >> y >> z >> r) {
        double m[4][4]{};
        m[3][3] = 1.;
        for (auto& a : m) {
            if (!(std::cin >> a[0] >> a[1] >> a[2])) {
                return 1;
            }
        }
#ifdef TS_REFERENCE_SMLIB
        SmContext               context;
        const SmAxis2Placement  frame(x, y, z, 1., 0., 0., 0., 1., 0.);
        const auto              start = std::chrono::steady_clock::now();
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        const bool valid = r > 1.e-12 && create.CreateSphere(r, 0., 360., frame) == SM_SUCCESS &&
                           body->Transform(m, true) == SM_SUCCESS;
#else
        const Point center{x, y, z};
        glm::dmat4  map(1.);
        for (int i = 0; i < 4; ++i) {
            map[i] = {m[i][0], m[i][1], m[i][2], m[i][3]};
        }
        const auto start = std::chrono::steady_clock::now();
        Body       body;
        if (mode == "--held" || mode == "--held-mesh") {
            const auto source = HeldKernel::Ball(center, r);
            if (source) {
                if (const auto placed = source->Transformed(map)) {
                    body = placed->Native();
                }
            }
        } else {
            body = Ball(center, r, map);
        }
        const bool valid = bool(body);
#endif
        if (time) {
            const auto elapsed = std::chrono::steady_clock::now() - start;
            Write(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count(), valid);
        } else if (!valid) {
            Write(0);
        } else {
#ifdef TS_REFERENCE_SMLIB
            if (!Report(*body)) {
                return 2;
            }
#else
            if (!Verify(body, center, r, map, mode == "--mesh" || mode == "--held-mesh")) {
                std::cerr << "Invalid ball at row " << row << '\n';
                return 3;
            }
            Report(body);
#endif
        }
        std::cout << '\n';
        ++row;
    }
    return 0;
}
