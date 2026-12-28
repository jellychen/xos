/**
 * @file solid-placement-compare.cc
 * @brief Compares boundary placements with SMLib and checks independent held-body invariants.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmMatrix.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#include <solid/affine/principal-scales.h>
#include <solid/topo/affine-audit.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {
using Matrix = double[4][4];
using Triple = std::array<double, 3>;

/**
 * @brief Requires an independently measured invariant.
 * @param valid Test result.
 * @param message Failure diagnostic.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Emits all bits including signed zero.
 * @param value Binary64 quantity.
 */
void Write(double value) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
}

/**
 * @brief Recovers the vertex slot from the original box, independent of native incidence order.
 * @param x First coordinate.
 * @param y Second coordinate.
 * @param z Third coordinate.
 * @return Canonical corner id.
 */
unsigned Corner(double x, double y, double z) {
    return unsigned(x > 0.) + 2 * unsigned(y > 0.) + 4 * unsigned(z > 0.);
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Executes the scale-aware matrix overload on the original kernel.
 * @param size Box dimensions.
 * @param m Column-major placement.
 */
void BoxCase(Triple size, Matrix& m) {
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmPrimitiveCreation     create(body->GetInfiniteRegion());
    Require(create.CreateBox(size[0], size[1], size[2], SmAxis2Placement()) == SM_SUCCESS, "box");
    SmTArray<SmVertex*> verts;
    body->GetVertices(verts);
    std::array<SmVertex*, 8> corners{};
    for (auto* vertex : verts) {
        const auto p                   = vertex->GetPoint();
        corners[Corner(p.x, p.y, p.z)] = vertex;
    }
    if (body->Transform(m, true) != SM_SUCCESS) {
        std::cout << 0 << '\n';
        return;
    }
    SmTArray<SmEdge*> edges;
    SmTArray<SmFace*> faces;
    body->GetFaces(faces);
    body->GetEdges(edges);
    body->GetVertices(verts);
    std::cout << 1 << ' ' << int(body->IsManifoldSolid()) << ' ' << verts.GetSize() << ' '
              << edges.GetSize() << ' ' << faces.GetSize();
    for (auto* v : corners) {
        Require(v && std::find(verts.begin(), verts.end(), v) != verts.end(), "vertex identity");
        const auto p = v->GetPoint();
        Write(p.x);
        Write(p.y);
        Write(p.z);
        Write(SmTol::GetZoneTol3d(v));
    }
    for (auto* edge : edges) {
        Write(SmTol::GetZoneTol3d(edge));
    }
    SmTArray<SmVector3d> moments;
    double               area = 0., volume = 0., mass = 0.;
    const bool           measured =
        body->ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) ==
        SM_SUCCESS;
    std::cout << ' ' << int(measured);
    Write(area);
    Write(volume);
    std::cout << '\n';
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Checks COW, record exchange and the topology of both history revisions.
 * @param source Original solid.
 * @param placed Placed candidate.
 * @param map Requested affine transformation.
 */
void Inspect(const HeldBody& source, const HeldBody& placed, const glm::dmat4& map) {
    const auto&  before   = source.Native();
    const auto&  after    = placed.Native();
    const auto&  shell    = after.Shell();
    const double expected = std::abs(glm::determinant(glm::dmat3(map))) * before.Volume();
    Require(
        after.Check() && std::abs(after.Volume() - expected) <= 1.e-9 * expected,
        "volume or shell");
    const auto want = glm::dvec3(map * glm::dvec4(before.Centroid(), 1.));
    Require(glm::length(after.Centroid() - want) <= 1.e-9 * (1. + glm::length(want)), "centroid");
    auto detached = placed.Export();
    if (detached.placement_zone_ > 0.) {
        Require(BodyQuery(after).ZoneTolerance() == detached.placement_zone_, "query zone");
        auto invalid = detached;
        invalid.vertex_tolerances_.front() *= .5;
        Require(!HeldKernel::Import(invalid), "inconsistent zone");
    }
    const auto record = HeldKernel::Import(detached);
    Require(
        record && record->body_.Native().Shell().vertices_ == shell.vertices_ &&
            record->body_.VertexTolerance(0) == placed.VertexTolerance(0) &&
            record->body_.Native().EdgeTolerance(0) == after.EdgeTolerance(0),
        "exchange");
    if (&before.Shell() == &shell) {
        return;
    }
    BodyHistory history(3);
    Require(
        history.Commit(before) && history.Commit(after) && history.Undo() &&
            &history.Current().Shell() == &before.Shell() && history.Redo() &&
            &history.Current().Shell() == &shell,
        "history");
}

/**
 * @brief Performs independent hole, round, mirrored, invalid-input and rollback probes.
 */
void Smoke() {
    auto skew       = glm::dmat4(1.);
    skew[1].x       = .5;
    const auto tube = HeldKernel::Hold(Tube(2., 1., 4.));
    Require(bool(tube), "source tube");
    const auto bore = tube->Transformed(skew);
    Require(bool(bore), "skew tube");
    for (unsigned i = 0; i < 5; ++i) {
        auto shell      = bore->Native().Shell();
        auto geometry   = std::make_shared<TrimGeometry>(*shell.geometry_);
        shell.geometry_ = geometry;
        Require(Detail::IsSeparatedSkin(shell, 1.e-10), "regular elliptical annulus");
        if (i < 2) {
            geometry->reversed_[i ? 4 : 0] ^= 1;
        } else {
            auto& face = geometry->surfaces_[4];
            auto  net  = *face.ControlNet();
            if (i == 2) {
                net.controls_[1].w *= .5;
            } else if (i == 3) {
                net.controls_[7].y += 3.;
            } else {
                net = *geometry->surfaces_[2].ControlNet();
            }
            face = Surface::Nurbs(std::move(net));
        }
        Require(!Detail::IsSeparatedSkin(shell, 1.e-10), "invalid elliptical annulus");
    }
    Require(bool(bore->Native().Check()), "modified original tube");

    Region region;
    region.outer_ = {
        {0., 0.},
        {9., 0.},
        {9., 8.},
        {0., 8.}
    };
    region.holes_ = {
        {{1., 1.}, {1., 4.}, {4., 4.}, {4., 1.}}
    };
    glm::dmat4 rotation(1.);
    rotation[0] = {.6, .8, 0., 0.};
    rotation[1] = {-.8, .6, 0., 0.};
    rotation[3] = {2., 3., 6., 1.};
    for (const auto& body :
         {Extrude(region, 4.),
          Cylinder(2., 4.),
          Frustum(2., 1., 4.),
          Tube(2., 1., 4.),
          Ball({1., 2., 3.}, 2.)}) {
        const auto source = HeldKernel::Hold(body);
        Require(bool(source), "fixture");
        const auto saved    = source->Export();
        const auto noChange = source->Moved(glm::dmat4(1.));
        Require(noChange && &noChange->Native().Shell() == &body.Shell(), "identity");
        const auto moved = source->Moved(rotation);
        Require(moved && moved->Native().Shell().edges_ == body.Shell().edges_, "rotation");
        Inspect(*source, *moved, rotation);
        auto scale  = glm::dmat4(1.);
        scale[0][0] = scale[1][1] = scale[2][2] = 3.;
        const auto scaled                       = source->Transformed(scale);
        Require(!source->Moved(scale) && scaled, "scale");
        Inspect(*source, *scaled, scale);
        auto reflection  = glm::dmat4(1.);
        reflection[0][0] = -1.;
        auto shear       = rotation;
        shear[1] += .5 * shear[0];
        for (const auto& map : {reflection, shear, reflection * shear}) {
            const auto placed = source->Transformed(map);
            Require(!source->Moved(map) && placed, "mirror or shear");
            Inspect(*source, *placed, map);
        }
        for (int k = 0; k < 6; ++k) {
            auto bad = rotation;
            if (k == 0) {
                bad[0] = bad[1];
            }
            if (k == 1) {
                bad[3].y = std::numeric_limits<double>::infinity();
            }
            if (k == 2) {
                bad[0].x = std::numeric_limits<double>::quiet_NaN();
            }
            if (k == 3) {
                bad[0].w = 1.e-18;
            }
            if (k == 4) {
                bad[3].w = 0.;
            }
            if (k == 5) {
                bad[3].x = 1.e28;
            }
            Require(!source->Moved(bad) && !source->Transformed(bad), "invalid map");
        }
        Require(
            source->Native().Shell().vertices_ == saved.shell_.vertices_ &&
                source->Native().Shell().edges_ == saved.shell_.edges_ &&
                source->Export().vertex_tolerances_ == saved.vertex_tolerances_,
            "changed source");
    }
}

/**
 * @brief Compares transformed box vertices, edge tolerances and mass in source order.
 * @param size Box dimensions.
 * @param m Column-major placement.
 */
void BoxCase(Triple size, Matrix& m) {
    glm::dmat4 map(1.);
    for (int j = 0; j < 4; ++j) {
        map[j] = {m[j][0], m[j][1], m[j][2], m[j][3]};
    }
    const auto held = HeldKernel::Hold(Box({size[0], size[1], size[2]}));
    Require(bool(held), "box");
    const auto placed = held->Transformed(map);
    const auto rigid  = held->Moved(map);
    if (!placed) {
        std::cout << 0 << '\n';
        return;
    }
    const auto& body   = placed->Native();
    const auto& shell  = body.Shell();
    const auto& origin = held->Native().Shell();
    std::cout << 1 << ' ' << int(shell.IsClosedManifold()) << ' ' << shell.vertices_.size() << ' '
              << shell.edges_.size() << ' ' << shell.faces_.size();
    std::array<unsigned, 8> order{};
    for (unsigned i = 0; i < 8; ++i) {
        const auto p                 = origin.vertices_[i];
        order[Corner(p.x, p.y, p.z)] = i;
        const auto want              = glm::dvec3(map * glm::dvec4(p, 1.));
        Require(
            glm::length(want - shell.vertices_[i]) < 1.e-10 * (1. + glm::length(want)),
            "wrong vertex");
    }
    for (auto i : order) {
        const auto p = shell.vertices_[i];
        Write(p.x);
        Write(p.y);
        Write(p.z);
        Write(*placed->VertexTolerance(i));
    }
    for (unsigned i = 0; i < shell.edges_.size(); ++i) {
        Require(body.EdgeVertices(i) == held->Native().EdgeVertices(i), "edge direction");
        Write(*body.EdgeTolerance(i));
    }
    std::cout << " 1";
    Write(body.Area());
    Write(body.Volume());
    std::cout << ' ' << int(bool(rigid)) << '\n';
    if (rigid) {
        Require(
            rigid->Native().Shell().vertices_ == shell.vertices_ &&
                rigid->Native().Shell().edges_ == origin.edges_,
            "rigid history");
    }
    Inspect(*held, *placed, map);
}
#endif

/**
 * @brief Records the native outcomes of edits that can lose an analytic support.
 * @param sphere Whether to use a sphere instead of a cylinder.
 * @param m Column-major placement.
 */
void RoundCase(bool sphere, Matrix& m) {
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmPrimitiveCreation     create(body->GetInfiniteRegion());
    const auto              status = sphere ? create.CreateSphere(2., 0., 360., SmAxis2Placement())
                                            : create.CreateCylinder(4., 2., SmAxis2Placement());
    Require(status == SM_SUCCESS, "round fixture");
    const bool valid = body->Transform(m, true) == SM_SUCCESS;
    std::cout << valid << ' ' << (valid && body->IsManifoldSolid());
    if (valid) {
        SmTArray<SmVector3d> moments;
        double               area = 0., volume = 0., mass = 0.;
        const bool           measured = body->ComputePreciseProperties(
                                  1.e-9,
                                  SmPoint3d(0., 0., 0.),
                                  SmMassPropertyBehavior(),
                                  area,
                                  volume,
                                  mass,
                                  moments) == SM_SUCCESS;
        std::cout << ' ' << measured;
        Write(area);
        Write(volume);
    }
#else
    glm::dmat4 map(1.);
    for (int j = 0; j < 4; ++j) {
        map[j] = {m[j][0], m[j][1], m[j][2], m[j][3]};
    }
    const auto source = HeldKernel::Hold(sphere ? Ball({}, 2.) : Cylinder(2., 4.));
    Require(bool(source), "round fixture");
    const auto before = source->Export();
    const auto placed = source->Transformed(map);
    Require(
        source->Native().Shell().vertices_ == before.shell_.vertices_ &&
            source->Native().Shell().geometry_ == before.shell_.geometry_,
        "round edit modified input");
    std::cout << bool(placed) << ' ' << (placed && placed->Native().Shell().IsClosedManifold());
    if (placed) {
        Inspect(*source, *placed, map);
        std::cout << " 1";
        Write(placed->Native().Area());
        Write(placed->Native().Volume());
    }
#endif
    std::cout << '\n';
}

/**
 * @brief Outputs both factors and unsorted scales for a nontrivial matrix.
 * @param m Linear map in reference row order.
 */
void Factors(Matrix& m) {
#ifdef TS_REFERENCE_SMLIB
    SmMatrix         a(3, 3), b(3, 3);
    SmTArray<double> d;
#else
    glm::dmat3 a, b;
    glm::dvec3 d;
#endif
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            a[i][j] = m[i][j];
        }
    }
#ifdef TS_REFERENCE_SMLIB
    const bool valid = a.SVDecompose(d, b) == SM_SUCCESS;
#else
    const bool valid = Detail::PrincipalScales(a, d, b);
    if (valid) {
        b = glm::transpose(b);
    }
#endif
    Require(valid, "SVD");
    std::cout << 1;
    for (int i = 0; i < 3; ++i) {
        Write(d[i]);
        for (int j = 0; j < 3; ++j) {
            Write(a[i][j]);
            Write(b[i][j]);
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Processes a deterministic batch from standard input.
 * @return Zero after complete records and all independent invariants pass.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
#ifndef TS_REFERENCE_SMLIB
    Smoke();
#endif
    Triple size;
    while (std::cin >> size[0] >> size[1] >> size[2]) {
        Matrix m{};
        m[3][3] = 1.;
        for (auto& row : m) {
            if (!(std::cin >> row[0] >> row[1] >> row[2])) {
                return 1;
            }
        }
        if (!size[0]) {
            Factors(m);
        } else if (size[0] < 0.) {
            RoundCase(size[0] == -1., m);
        } else {
            BoxCase(size, m);
        }
    }
    return std::cin.eof() ? 0 : 1;
}
