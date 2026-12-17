/**
 * @file doctor-matrix.cc
 * @brief Tests cavities, curved solids, pinches, crushed edges and disjoint damaged regions.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>

#include <cstdio>
#include <cstdlib>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::Doctor;
using namespace XOS::TS::Test;

/**
 * @brief Samples closed triangulated spheres and elongated ellipsoids.
 * @param sides Longitude count.
 * @param rows Latitude intervals.
 * @param aspect Polar radius.
 * @return Checked connectivity with identical pole handles for every meridian.
 */
std::shared_ptr<Mesh> Ellipsoid(unsigned sides, unsigned rows, double aspect) {
    auto       mesh  = std::make_shared<Mesh>();
    const auto south = mesh->AddVertex(0, 0, -aspect), north = mesh->AddVertex(0, 0, aspect);
    for (unsigned j = 1; j < rows; ++j) {
        const double v = std::numbers::pi * (double(j) / rows - .5);
        for (unsigned i = 0; i < sides; ++i) {
            const double u = 2 * std::numbers::pi * i / sides;
            mesh->AddVertex(
                std::cos(u) * std::cos(v), std::sin(u) * std::cos(v), aspect * std::sin(v));
        }
    }
    for (unsigned j = 0; j < rows - 1; ++j) {
        for (unsigned i = 0; i < sides; ++i) {
            const unsigned a = 2 + j * sides + i, b = 2 + j * sides + (i + 1) % sides;
            if (!j) {
                mesh->AddTriangle(south, Vertex(b), Vertex(a));
            }
            if (j + 2 == rows) {
                mesh->AddTriangle(north, Vertex(a), Vertex(b));
            } else {
                mesh->AddTriangle(Vertex(a), Vertex(b), Vertex(b + sides));
                mesh->AddTriangle(Vertex(a), Vertex(b + sides), Vertex(a + sides));
            }
        }
    }
    return mesh;
}

/**
 * @brief Checks topology, analytic or reference volume, typed properties and idempotence.
 * @param mesh Damaged sample.
 * @param expected Signed reference volume. Zero requires refusal with no input writes.
 * @param euler Expected Euler characteristic on success.
 * @param seed Case identifier.
 */
void Audit(Mesh& mesh, double expected, int euler, unsigned seed) {
    LabelSurface(mesh, seed);
    auto       parent = mesh.MakeSnapshot();
    const auto state  = SurfaceState(mesh);
    Report     report;
    const bool ok = Repair(mesh, {}, &report);
    if (ok != (expected > 0)) {
        std::fprintf(
            stderr,
            "seed=%u expected=%.10g error=%d crossings=%zu\n",
            seed,
            expected,
            int(report.repair_error_),
            report.intersections_.size());
        throw std::runtime_error("Incorrect acceptance");
    }
    RequireSurface(SurfaceState(*parent) == state, "Modified a saved version");
    if (!ok) {
        RequireSurface(
            mesh.SharesStateWith(*parent) && SurfaceState(mesh) == state &&
                report.repair_error_ != RepairError::NONE,
            "Failure was not atomic");
        return;
    }
    RequireSurface(report.IsClean() && Inspect(mesh).IsClean(), "Incomplete repair");
    CheckTopology(mesh, 0, euler);
    const auto volume = Solids::Volume(mesh);
    RequireSurface(std::abs(volume - expected) < expected * 2e-6, "Unexpected volume change");
    const auto finished = mesh.MakeSnapshot();
    RequireSurface(
        Repair(mesh) && mesh.SharesStateWith(*finished), "Repeated repair changed a solid");
    mesh = *parent;
    RequireSurface(SurfaceState(mesh) == state, "COW history changed");
    mesh = *finished;
}

/**
 * @brief Damages a closed surface with known signed volume and Euler characteristic.
 * @param seed Deterministic generator input and defect type.
 * @param large Generate at least one hundred thousand faces.
 * @return Original face count for coverage accounting.
 */
size_t Curved(unsigned seed, bool large) {
    const unsigned width  = large ? 256 + seed % 23 : 7 + seed % 15;
    const unsigned height = large ? 208 + seed % 13 : 5 + (seed / 3) % 12;
    const bool     sphere = seed % 3 == 0, torus = seed % 3 == 1;
    auto           mesh =
        sphere
                      ? Ellipsoid(width, height, .2 + seed % 13)
                      : MakeSample(torus ? SampleKind::TORUS : SampleKind::PRISM, width, height, true, seed);
    const double expected = Solids::Volume(*mesh);
    const auto   count    = mesh->FacesCount();
    RequireSurface(expected > 0 && (!large || count > 100000), "Generator error");
    switch ((seed / 3) % 4) {
    case 0: mesh->DeleteFace(Face(seed % (count - 2))); break;
    case 1:
        mesh->InsertVertex(
            Edge(seed % mesh->EdgesCount()),
            mesh->GetPosition(mesh->GetVertex(Edge(seed % mesh->EdgesCount()), 0)));
        break;
    case 2:
        mesh->DeleteFace(Face(width + 1));
        mesh->DeleteFace(Face(count / 2));
        break;
    default: mesh->AddVertex(0, 0, 0); break;
    }
    Audit(*mesh, expected, torus ? 0 : 2, seed);
    return count;
}

/**
 * @brief Tests seams at multiple scales, internal cavities, exact contact and broken inputs.
 * @param seed Reproducible generator index.
 */
void Adversarial(unsigned seed) {
    Mesh        mesh;
    const float r = std::ldexp(1.f, int(seed % 25) - 12);
    switch (seed % 8) {
    case 0:
        Solids::Box(mesh, {-r, -r, -r}, {r, r, r});
        Solids::Box(mesh, {-.5f * r, -.5f * r, -.5f * r}, {.5f * r, .5f * r, .5f * r});
        Audit(mesh, 7. * r * r * r, 4, seed);
        break;
    case 1:
    case 2:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r});
        Solids::Box(mesh, {r, r, seed % 8 == 1 ? r : 0.f}, {2 * r, 2 * r, 2 * r});
        Audit(mesh, 0, 0, seed);
        break;
    case 3:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r}, true, false);
        Solids::Box(mesh, {0, 0, r * (1 + 4e-7f)}, {r, r, 2 * r}, false, true);
        Audit(mesh, 2. * r * r * r, 2, seed);
        break;
    case 4:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r});
        Solids::Box(mesh, {0, 0, 0}, {r, r, r}, true, true, true);
        Audit(mesh, 1. * r * r * r, 2, seed);
        break;
    case 5:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r});
        Solids::Box(mesh, {r, 0, 0}, {2 * r, r, r});
        Audit(mesh, 2. * r * r * r, 2, seed);
        break;
    case 6:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r}, true, false);
        {
            const auto center = mesh.AddVertex(.5 * r, .5 * r, -(1. + seed % 5) * double(r));
            for (unsigned i = 0; i < 4; ++i) {
                mesh.AddTriangle(Vertex(4 + i), Vertex(4 + (i + 1) % 4), center);
            }
        }
        Audit(mesh, 1. * r * r * r, 2, seed);
        break;
    default:
        Solids::Box(mesh, {0, 0, 0}, {r, r, r});
        mesh.SetHalfedge(Face(0), Halfedge());
        Audit(mesh, 0, 0, seed);
        break;
    }
}

}

/**
 * @brief Runs the selected number of mixed and large independent damaged models.
 * @param argc Argument count.
 * @param argv Optional mixed case count and large case count.
 * @return Zero when all expected outcomes and rollback checks match.
 */
int main(int argc, char** argv) {
    const unsigned count = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 1000,
                   large = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 0;
    size_t total         = 0;
    for (unsigned i = 0; i < count; ++i) {
        Adversarial(i);
        total += Curved(i, false);
    }
    std::printf("mixed=%u curved_faces=%zu\n", 2 * count, total);
    std::fflush(stdout);
    total = 0;
    for (unsigned i = 0; i < large; ++i) {
        total += Curved(i, true);
    }
    std::printf("large=%u large_faces=%zu\n", large, total);
    return 0;
}
