/**
 * @file remesh-test.cc
 * @brief Verifies repair shells, quadrilateral topology and asynchronous publication.
 */

#include <soup/embedded/shapes.h>
#include <soup/repairman/repairman.h>
#include <tris/quad.h>
#include <tris/quad-async.h>

#include <cmath>
#include <set>
#include <stdexcept>

namespace {
using namespace XOS::TS;

/**
 * @brief Reports the first broken topology or job invariant in all build modes.
 * @param valid Whether the invariant holds.
 * @param reason Diagnostic for the failed invariant.
 * @throws std::runtime_error When the condition is false.
 */
void Verify(bool valid, const char* reason) {
    if (!valid) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Checks directed edge uniqueness, boundary closure and nonzero polygon areas.
 * @param mesh Shared result under test.
 * @param degree Required face degree.
 * @param open Whether the result should contain a boundary.
 * @return Signed volume for a closed surface, or the signed tetrahedron sum for a sheet.
 */
double Check(const std::shared_ptr<Soup>& mesh, unsigned degree, bool open) {
    Verify(mesh && !mesh->Empty() && mesh->Check(), "Invalid soup");
    const auto&                             points  = mesh->Vertices();
    const auto&                             corners = mesh->FacesIndices();
    std::set<std::pair<unsigned, unsigned>> sides;
    double                                  volume = 0;
    for (size_t f = 0; f < mesh->FacesCount(); ++f) {
        Verify(mesh->FacesVerticesCount()[f] == degree, "Unexpected polygon degree");

        /*
         * A missing reverse edge is only legal on the rim of an open input.
         */
        glm::dvec3 normal(0);
        for (unsigned i = 0; i < degree; ++i) {
            const auto a = corners[f * degree + i], b = corners[f * degree + (i + 1) % degree];
            Verify(a != b && sides.emplace(a, b).second, "Repeated oriented edge");
            normal += glm::cross(glm::dvec3(points[a]), glm::dvec3(points[b]));
        }
        Verify(glm::length(normal) > 1e-12, "Collapsed polygon");
        volume += glm::dot(glm::dvec3(points[corners[f * degree]]), normal) / 6.;
    }
    size_t boundary = 0;
    for (const auto& [a, b] : sides) {
        boundary += !sides.contains({b, a});
    }
    Verify((boundary > 0) == open, "Incorrect boundary closure");
    Verify(std::isfinite(volume) && (open || volume > 0), "Invalid orientation or volume");
    return volume;
}

/**
 * @brief Runs every conversion option combination on a single triangle input.
 * @param source Polygon geometry converted to indexed triangles for both algorithms.
 * @param open Whether the source has an open boundary.
 * @param volume Expected volume of the reconstructed shell in cubic model units.
 */
void Exercise(Soup& source, bool open, double volume) {
    auto         input    = Tris::MakeFromSoup(&source);
    const auto   shell    = SoupRepairman::TryRemesh1(input->ToSoup());
    const double measured = Check(shell, 3, false);
    Verify(std::abs(measured - volume) < 1e-3, "Repaired volume drift");

    TrisQuad converter(input);
    for (unsigned mask = 0; mask < 16; ++mask) {
        Verify(
            converter.Convert(100, mask & 1, mask & 2, mask & 4, mask & 8),
            "Rejected remeshing mode");
        const auto   output = converter.GetSoup();
        const double actual = Check(output, 4, open);
        if (open && (mask & 2)) {
            Verify(output->FacesCount() == 100 && output->VerticesCount() == 121, "Plane lattice");
        }
        if (volume == 8 && !(mask & 4)) {
            Verify(output->FacesCount() == 96 && std::abs(actual - volume) < 1e-5, "Box lattice");
        }
    }
    Verify(!converter.Convert(0, true, true, false, false) && !converter.GetSoup(), "Stale result");

    TrisQuadAsync worker(input);
    Verify(worker.Convert(100, true, true, true, true), "Async submission");
    Check(worker.GetSoup(), 4, open);
    Verify(worker.IsFinish(), "Incomplete worker");
    Verify(!worker.Convert(-1, true, true, false, false) && !worker.GetSoup(), "Stale job output");
}
}

/**
 * @brief Runs planar, curved and sharp examples using the same dimensions as the reference.
 * @return Zero when all assertions hold.
 */
int main() {
    XOS::TS::Soup box, sphere, plane, cylinder, tetrahedron;
    XOS::TS::SoupShapes::Cube(&box, 2, 2, 2);
    XOS::TS::SoupShapes::Sphere(&sphere, 1, 16, 8);
    XOS::TS::SoupShapes::PlaneGrid(&plane, 2, 2, 10, 10);
    XOS::TS::SoupShapes::Cylinder(&cylinder, 16, 1, 2);
    XOS::TS::SoupShapes::Tetrahedron(&tetrahedron, 1);

    Exercise(box, false, 8);
    Exercise(sphere, false, 3.92628178);
    Exercise(plane, true, 0.00000718407172);
    Exercise(cylinder, false, 6.12280988);
    Exercise(tetrahedron, false, 0.51318804);
    return 0;
}
