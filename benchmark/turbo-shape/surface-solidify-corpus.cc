/**
 * @file surface-solidify-corpus.cc
 * @brief Emits exact geometry and directed connectivity for independent shell comparisons.
 */

#include "surface-topology.h"

#include <surface/operator/deformation/op.h>
#include <surface/operator/deformation/op-substantialize-context.h>

#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Builds a single large control polygon to expose repeated face-normal work.
 * @param sides Number of corners around the regular polygon.
 * @param seed Varies the aspect ratio between cases.
 * @return Open control surface with one planar face.
 */
std::shared_ptr<Mesh> Polygon(unsigned sides, unsigned seed) {
    RequireSurface(sides >= 3, "Insufficient polygon corners");
    auto                mesh = std::make_shared<Mesh>();
    std::vector<Vertex> ring;
    ring.reserve(sides);
    for (unsigned i = 0; i < sides; ++i) {
        const double angle = i * 2 * std::numbers::pi / sides;
        ring.push_back(
            mesh->AddVertex(std::cos(angle) * (1 + seed % 13 / 64.), std::sin(angle), 0));
    }
    RequireSurface(mesh->AddFace(ring).IsValid(), "Invalid control polygon");
    return mesh;
}

/**
 * @brief Streams slot counts, coordinate bits, representatives and all halfedge links.
 * @param mesh Dense control or result mesh.
 */
void Write(const Mesh& mesh) {
    std::vector<uint32_t> words;
    words.reserve(3 + 4 * mesh.VerticesCount() + 4 * mesh.HalfedgesCount() + mesh.FacesCount());
    words.push_back(mesh.VerticesCount());
    words.push_back(mesh.HalfedgesCount());
    words.push_back(mesh.FacesCount());
    for (auto v : mesh.Vertices()) {
        const auto p = mesh.GetPosition(v);
        for (int i = 0; i < 3; ++i) {
            words.push_back(std::bit_cast<uint32_t>(float(p[i])));
        }
        words.push_back(mesh.GetHalfedge(v).Index());
    }
    for (auto h : mesh.Halfedges()) {
        words.push_back(mesh.ToVertex(h).Index());
        words.push_back(mesh.GetFace(h).Index());
        words.push_back(mesh.NextHalfedge(h).Index());
        words.push_back(mesh.PrevHalfedge(h).Index());
    }
    for (auto f : mesh.Faces()) {
        words.push_back(mesh.GetHalfedge(f).Index());
    }
    RequireSurface(
        std::fwrite(words.data(), sizeof(uint32_t), words.size(), stdout) == words.size(),
        "Incomplete solidify stream");
}

}

/**
 * @brief Generates sheets and two-rim tubes with triangle, quad and mixed faces.
 * @param argc Argument count.
 * @param argv Optional case count and regular polygon size instead of the mixed corpus.
 * @return Zero after all four states per case have been verified and written.
 */
int main(int argc, char** argv) {
    const auto     count = argc > 1 ? std::stoul(argv[1]) : 1000;
    const unsigned sides = argc > 2 ? std::stoul(argv[2]) : 0;
    RequireSurface(count > 0, "Empty corpus");
    std::array<double, 3> times{};
    for (unsigned i = 0; i < count; ++i) {
        const bool  tube    = !sides && i % 2;
        auto        mesh    = sides ? Polygon(sides, i)
                                    : MakeSample(
                                tube ? SampleKind::TUBE : SampleKind::SHEET,
                                5 + i / 2 % 10,
                                3 + i / 20 % 6,
                                i % 3 == 1,
                                73 * i,
                                i % 3 == 2);
        auto        context = std::make_shared<DeformationOps::OPSubstantializeContext>(mesh);
        const float front = (1 + i % 13) / 256.f, back = (1 + i % 9) / 256.f;
        Write(*mesh);
        for (int stage = 0; stage < 3; ++stage) {
            const auto start = std::chrono::steady_clock::now();
            if (!stage) {
                RequireSurface(
                    DeformationOps::OP(mesh).Substantialize(context, front, back),
                    "Shell creation failed");
            } else if (stage == 1) {
                context->SetFrontVerticesOffset(front * 2);
            } else {
                context->SetBackVerticesOffset(back * 2);
            }
            times[stage] +=
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
                    .count();
            CheckTopology(*mesh, 0, tube ? 0 : 2);
            Write(*mesh);
        }
    }
    std::fprintf(
        stderr,
        "cases=%zu create_us=%.3f front_us=%.3f back_us=%.3f\n",
        size_t(count),
        times[0] / count,
        times[1] / count,
        times[2] / count);
}
