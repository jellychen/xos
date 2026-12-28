/**
 * @file solid-flat-test.cc
 * @brief Checks straight-chord refinement, chart joins and constrained budgets.
 */

#include <solid/solid.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <ranges>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Requires an invariant in both debug and release builds.
 * @param valid Invariant to enforce.
 * @param message Description of a failure.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verifies opposite directed uses and computes the signed volume.
 * @param mesh Closed display mesh in local coordinates.
 * @return Oriented material volume.
 */
double Volume(const RenderMesh& mesh) {
    double                                            sum = 0.;
    std::map<std::pair<unsigned, unsigned>, unsigned> uses;
    for (auto t : mesh.triangles_) {
        for (int i = 0; i < 3; ++i) {
            const auto a = mesh.weld_[t[i]], b = mesh.weld_[t[(i + 1) % 3]];
            Check(a != b && ++uses[{a, b}] == 1, "duplicate use");
        }
        const glm::dvec3 a(mesh.positions_[t.x]), b(mesh.positions_[t.y]), c(mesh.positions_[t.z]);
        sum += glm::dot(a, glm::cross(b, c));
    }
    for (auto [ab, count] : uses) {
        Check(count == 1 && uses.contains({ab.second, ab.first}), "open edge");
    }
    return sum / 6.;
}

/**
 * @brief Writes the exact packed input and expected ordered output for external replay.
 * @param mesh Body tessellation with source face labels.
 */
void Write(const RenderMesh& mesh) {
    std::cout << ' ' << mesh.positions_.size() << ' ' << mesh.triangles_.size();
    for (std::size_t i = 0; i < mesh.positions_.size(); ++i) {
        for (auto p : {mesh.positions_[i], mesh.normals_[i]}) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto t = mesh.triangles_[i];
        std::cout << ' ' << t.x << ' ' << t.y << ' ' << t.z << ' ' << mesh.triangle_faces_[i];
    }
}

/**
 * @brief Sweeps vertex limits and rejects invalid input without mutation.
 * @param emit Include constrained-budget runs in the replay stream.
 */
void Limits(bool emit) {
    const auto body   = Box({2., 3., 4.});
    auto       mesh   = body.Triangulate();
    const auto n      = mesh.positions_.size();
    const auto volume = Volume(mesh);
    Check(
        !SubdivideFlatEdges(mesh, body, 1., n) && !SubdivideFlatEdges(mesh, body, 0., 500) &&
            !SubdivideFlatEdges(mesh, body, 100., 500),
        "limits");
    for (unsigned extra = 1; extra <= 80; ++extra) {
        const auto out = SubdivideFlatEdges(mesh, body, 1., n + extra);
        Check(
            out && out->positions_.size() <= n + extra && std::abs(Volume(*out) - volume) < 1.e-10,
            "budget seam");
        if (emit) {
            auto labelled = mesh;
            labelled.triangle_faces_.assign(
                body.TriangleFaces().begin(), body.TriangleFaces().end());
            std::cout << "0 2 3 4 1 " << n + extra;
            Write(labelled);
            Write(*out);
            std::cout << '\n';
        }
    }
    Check(mesh.positions_.size() == n && Volume(mesh) == volume, "mutated input");
    const auto deep = SubdivideFlatEdges(mesh, body, .0001, 20000);
    Check(
        deep && deep->triangles_.size() == mesh.triangles_.size() * 1024 &&
            std::abs(Volume(*deep) - volume) < 1.e-9,
        "five passes");
    const auto normal  = mesh.normals_[0];
    mesh.normals_[0].x = std::numeric_limits<float>::quiet_NaN();
    Check(!SubdivideFlatEdges(mesh, body, 1., 500), "invalid normal");
    mesh.normals_[0]          = normal;
    mesh.triangles_.front().x = UINT32_MAX;
    Check(!SubdivideFlatEdges(mesh, body, 1., 500), "invalid index");
}

/**
 * @brief Tests a box, cylinder or frustum and its interpolated attributes.
 * @param i Deterministic fixture number.
 * @param emit Write replay data.
 */
void Fixture(unsigned i, bool emit) {
    const unsigned kind = i % 3;
    const double   a = 2. + double(i % 11) / 8., b = a + (i % 2 ? .5 : -.75),
                 h  = 4. + double(i % 17) / 8.;
    const auto body = kind == 0 ? Box({a, b, h}) : kind == 1 ? Cylinder(a, h) : Frustum(a, b, h);
    auto       mesh = body.Triangulate(.04);
    Check(body && mesh && body.Shell().IsClosedManifold(), "source");
    if (mesh.triangle_faces_.empty()) {
        const auto f = body.TriangleFaces();
        mesh.triangle_faces_.assign(f.begin(), f.end());
    }
    const double target = kind == 0 ? .625 + i % 5 * .125 : 1.75 + i % 4 * .25;
    const auto   out    = SubdivideFlatEdges(mesh, body, target, 65536);
    Check(out && out->positions_.size() > mesh.positions_.size(), "refinement");
    Check(std::abs(Volume(mesh) - Volume(*out)) < 1.e-5, "volume");
    Check(
        out->uvs_.size() == out->positions_.size() &&
            std::ranges::equal(mesh.uvs_, out->uvs_ | std::views::take(mesh.uvs_.size())),
        "uv prefix");
    for (std::size_t j = 0; j < out->positions_.size(); ++j) {
        Check(
            out->positions_[out->weld_[j]] == out->positions_[j] &&
                std::abs(glm::length(out->normals_[j]) - 1.) < 1.e-5,
            "seam and normal");
    }
    if (emit) {
        std::cout << kind << ' ' << a << ' ' << b << ' ' << h << ' ' << target << " 65536";
        Write(mesh);
        Write(*out);
        std::cout << '\n';
    }
}
}

/**
 * @brief Runs direct checks before emitting any reference comparison fixtures.
 * @param argc Argument count.
 * @param argv Optional replay flag.
 * @return Zero for a complete run.
 */
int main(int argc, char** argv) {
    const bool emit = argc == 2 && std::string_view(argv[1]) == "--emit";
    std::cout << std::setprecision(17);
    unsigned i = 0;
    try {
        Limits(emit);
        for (; i < 192; ++i) {
            Fixture(i, emit);
        }
    } catch (const std::exception& error) {
        std::cerr << "case " << i << " " << error.what() << '\n';
        return 1;
    }
    if (!emit) {
        std::cout << "192 straight edge fixtures and 80 budget cases passed\n";
    }
    return 0;
}
