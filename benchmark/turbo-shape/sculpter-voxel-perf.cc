/**
 * @file sculpter-voxel-perf.cc
 * @brief Measures validated voxel rebuilds from a fixed baseline and checks each undo.
 */

#include "doctor-fixtures.h"

#include <sculpter/sculpter.h>
#include <surface/doctor/doctor.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Test;
using namespace XOS::TS::Surface;

/**
 * @brief Times the complete path through validation, reindexing and publication.
 * @param cells Number of cells across the model.
 * @param painted Include mask, paint and face set projection.
 */
void Measure(unsigned cells, bool painted) {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, {-1, -1, -1}, {1, 1, 1});
    if (painted) {
        mesh->AddFaceProperty<int>("f:sculpt:set", 1);
        mesh->AddVertexProperty<float>("v:sculpt:mask", .25f);
        mesh->AddVertexProperty<glm::vec3>("v:topo:color", glm::vec3(.5f));
    }
    const auto          source = mesh->MakeSnapshot();
    Sculpter::Session   session(mesh);
    size_t              faces  = 0;
    double              volume = 0;
    std::vector<double> times;
    for (size_t run = 0; run < (cells >= 100 ? 6u : 10u); ++run) {
        const auto begin = std::chrono::steady_clock::now();
        const bool ok    = session.VoxelRemesh(2.f / cells);
        const auto end   = std::chrono::steady_clock::now();
        if (!ok || (faces && mesh->FacesCount() != faces)) {
            throw std::runtime_error("Incomplete voxel rebuild");
        }
        faces  = mesh->FacesCount();
        volume = Solids::Volume(*mesh);
        if (std::abs(volume - 8) > .12 || !session.Undo() || !mesh->SharesStateWith(*source)) {
            throw std::runtime_error("Volume or undo mismatch");
        }
        if (run) {
            times.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        }
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "%u,%d,%zu,%.8f,%zu,%.5f,%.5f\n",
        cells,
        int(painted),
        faces,
        volume,
        times.size(),
        times[times.size() / 2],
        times.back());
    std::fflush(stdout);
}

}

/**
 * @brief Evaluates three resolutions with and without paint data.
 * @return Zero on successful publication and exact undo for all runs.
 */
int main() {
    std::puts("cells,paint,faces,volume,runs,median_ms,max_ms");
    for (auto cells : {32, 64, 128}) {
        Measure(cells, false);
        Measure(cells, true);
    }
}
