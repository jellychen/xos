/**
 * @file mesh-array-perf.cc
 * @brief Times array evaluation with independent full geometric checks after each sample.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/modifier/mesh-array.h>
#include <surface/operator/deformation/solidify.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numbers>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Generates regular panels, closed plates or open sectors with analytic reference measures.
 * @param mode Requested workload.
 * @param source Empty control mesh.
 * @param volume Receives the expected closed volume, zero for the open sheet.
 * @param euler Receives the expected Euler characteristic.
 * @return Complete operation to be measured.
 */
MeshArray Prepare(std::string_view mode, Mesh& source, double& volume, int& euler) {
    if (mode == "ring") {
        constexpr unsigned kCount = 25000;
        constexpr double   kAngle = 2 * std::numbers::pi / kCount;
        Solids::Box(source, {0, 0, 0}, {1, 1, 1}, false, false);
        for (auto v : source.Vertices()) {
            const auto   p      = source.GetPosition(v);
            const double radius = 3 + p[0];
            source.SetPosition(
                v,
                Point(
                    p[2] ? radius * std::cos(kAngle) : radius,
                    p[2] ? radius * std::sin(kAngle) : 0,
                    -p[1]));
        }
        auto ring            = MeshArray::Radial(kCount, {0, 0, 0});
        ring.merge_          = true;
        ring.merge_ends_     = true;
        ring.merge_distance_ = 1e-5;
        volume               = .5 * kCount * std::sin(kAngle) * 7;
        euler                = 0;
        return ring;
    }

    source = *MakeSample(SampleKind::SHEET, 64, 32, false, 0);
    if (mode == "row") {
        volume = 0;
        euler  = 1;
        return {
            .count_ = 52, .relative_offset_ = {1, 0, 0},
                 .merge_ = true, .require_closed_ = false
        };
    }

    RequireSurface(mode == "plates", "Use plates, row or ring");
    const DeformationOps::Solidify shell{.front_ = .125f, .back_ = .125f, .even_thickness_ = true};
    RequireSurface(shell.Apply(source), "Plate construction failed");
    volume = 6.25;
    euler  = 50;
    return {
        .count_ = 25, .offset_ = {2, 0, 0}
    };
}

}

/**
 * @brief Measures an isolated preview and emits its validated logical state digest.
 * @param argc Argument count.
 * @param argv Workload name.
 * @return Nonzero for invalid topology, contacts, incorrect volume or incomplete output.
 */
int main(int argc, char** argv) {
    try {
        RequireSurface(argc == 2, "Expected one workload");
        Mesh       source;
        double     volume = 0;
        int        euler  = 0;
        const auto array  = Prepare(argv[1], source, volume, euler);
        LabelSurface(source, 19);
        const auto start  = std::chrono::steady_clock::now();
        const auto output = array.Preview(source);
        const auto end    = std::chrono::steady_clock::now();
        const auto ms     = std::chrono::duration<double, std::milli>(end - start).count();

        /*
         * Inspect the returned geometry independently. A failed preview or
         * inconsistent state cannot be recorded as a fast benchmark sample.
         */
        RequireSurface(
            output && output->FacesCount() == source.FacesCount() * array.count_,
            "Incomplete array");
        CheckTopology(*output, volume ? 0 : 1, euler);
        const auto audit = Doctor::Inspect(*output);
        RequireSurface(volume ? audit.IsClean() : audit.IsCleanSurface(), "Invalid array geometry");
        if (volume) {
            RequireSurface(
                std::abs(Solids::Volume(*output) - volume) < 1e-5 * volume, "Volume mismatch");
        } else {
            RequireSurface(
                output->VerticesCount() == (64 * array.count_ + 1) * 33 &&
                    audit.open_halfedges_.size() == 2 * (64 * array.count_ + 32),
                "Missed row welds");
        }
        const auto hash = SurfaceDigest(SurfaceState(*output));
        std::printf(
            "%s,%zu,%zu,%zu,%016llx,%.6f\n",
            argv[1],
            size_t(output->VerticesCount()),
            size_t(output->EdgesCount()),
            size_t(output->FacesCount()),
            static_cast<unsigned long long>(hash),
            ms);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
