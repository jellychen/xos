/**
 * @file knife-perf.cc
 * @brief Times complete checked cuts on identical independent versions of a labeled grid.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/face/knife.h>
#include <surface/operator/face/knife-preview.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using FaceOps::Knife;
using Clock = std::chrono::steady_clock;

/**
 * @brief Measures only the edit and its internal validation, excluding setup and independent
 * checks.
 * @param width Number of input quads on each side.
 * @param mode Surface, projected, through or plane command.
 * @param repeat Count of measured edits after the warm-up.
 * @param preview Reuse a verified input across independent mouse positions.
 */
void Measure(unsigned width, std::string_view mode, unsigned repeat, bool preview) {
    auto input = MakeSample(SampleKind::SHEET, width, width, false, 0);
    LabelSurface(*input, 7);
    const auto original = SurfaceState(*input);

    /*
     * Pass through cell interiors at the same relative row on every grid.
     * A valid result always has one new quad per crossed cell.
     */
    const float           y = (width / 2 + .375f) / width;
    const std::array      wire{glm::vec3(-.25f, y, 0), glm::vec3(1.25f, y, 0)};
    const glm::vec3       ray(0, 0, -1);
    const Math3D::Plane   plane(glm::vec3(0, 1, 0), y);
    std::vector<double>   samples;
    std::shared_ptr<Mesh> result;
    const auto            begin = Clock::now();
    const auto prepared = preview ? std::make_unique<FaceOps::KnifePreview>(*input) : nullptr;
    const auto prepare  = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    for (unsigned i = 0; i <= repeat; ++i) {
        auto       working = input->MakeSnapshot();
        const auto start   = Clock::now();
        bool       ok      = false;
        if (prepared) {
            working = mode == "free" ? prepared->Cut(wire)
                      : mode == "plane"
                          ? prepared->Bisect({0, y, 0}, {0, 1, 0})
                          : prepared->Project(wire, ray, {.through_ = mode == "through"});
            ok      = working != nullptr;
        } else {
            ok = mode == "free" ? Knife::Cut(*working, wire)
                 : mode == "plane"
                     ? EdgeOps::OP(working).Cut(plane)
                     : Knife::Project(*working, wire, ray, {.through_ = mode == "through"});
        }
        const auto elapsed =
            std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        RequireSurface(
            ok && working->FacesCount() == input->FacesCount() + width &&
                working->VerticesCount() == input->VerticesCount() + width + 1,
            "Incorrect section counts");
        if (i != 0) {
            samples.push_back(elapsed);
        }
        result = std::move(working);
    }

    /*
     * Reconstruct the section independently without assuming slot numbering.
     * The original property and topology words must still match the input.
     */
    RequireSurface(SurfaceState(*input) == original, "Input changed during benchmark");
    CheckTopology(*result, 1, 1);
    RequireSurface(Doctor::Inspect(*result).IsCleanSurface(), "Rejected grid topology");
    std::vector<bool> hits(width + 1);
    for (auto vertex : result->Vertices()) {
        const auto& p = result->GetPosition(vertex);
        if (std::abs(p[1] - y) < 1.e-7) {
            const auto column = std::lround(p[0] * width);
            RequireSurface(
                column >= 0 && column <= width && !hits[column] &&
                    std::abs(double(column) / width - p[0]) < 1.e-6 && p[2] == 0,
                "Incorrect section vertex");
            hits[column] = true;
        }
    }
    RequireSurface(std::ranges::all_of(hits, [](bool hit) { return hit; }), "Incomplete section");
    std::sort(samples.begin(), samples.end());
    std::printf(
        "%.*s,%u,%u,%.7f,%.7f,%zu,%zu,%zu,%.7f\n",
        int(mode.size()),
        mode.data(),
        width * width,
        repeat,
        samples[repeat / 2],
        samples.back(),
        result->VerticesCount(),
        result->EdgesCount(),
        result->FacesCount(),
        preview ? prepare : 0.);
    std::fflush(stdout);
}

}

/**
 * @brief Emits per-operation medians and maxima in milliseconds for each grid size.
 * @param argc Number of arguments including the executable.
 * @param argv Pass --preview to separate one-time input inspection.
 * @return Zero on successful completion of every geometry and version check.
 */
int main(int argc, char** argv) {
    try {
        const bool preview = argc == 2 && std::string_view(argv[1]) == "--preview";
        RequireSurface(preview || argc == 1, "Usage: ts-knife-perf [--preview]");
        std::puts(
            "operation,faces,repeats,median_ms,max_ms,vertices_out,edges_out,faces_out,prepare_ms");
        for (unsigned width : {8u, 32u, 128u, 320u}) {
            for (auto mode : {"free", "visible", "through", "plane"}) {
                Measure(
                    width,
                    mode,
                    width == 320   ? 5
                    : width == 128 ? 9
                    : width == 32  ? 25
                                   : 101,
                    preview);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Knife benchmark failed: %s\n", error.what());
        return 1;
    }
}
