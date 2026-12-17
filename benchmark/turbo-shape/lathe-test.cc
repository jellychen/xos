/**
 * @file lathe-test.cc
 * @brief Verifies indexed revolution, shared poles, closed fans and the angular seam.
 */

#include "lathe-profiles.h"
#include "surface-topology.h"

#include <convert/soup.h>
#include <lathe/path-subdivision.h>

#include <limits>
#include <string_view>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Converts the soup without permitting repair to change the element counts.
 * @param soup Revolution result.
 * @param periodic True for a genus-one profile with no caps.
 */
void CheckRevolution(const std::shared_ptr<Soup>& soup, bool periodic) {
    RequireSurface(bool(soup), "Empty revolution");
    const auto mesh = Convert::SoupConversion::ToMesh(soup.get());
    RequireSurface(
        mesh && mesh->VerticesCount() == soup->VerticesCount() &&
            mesh->FacesCount() == soup->FacesCount(),
        "Conversion changed the lathe topology");
    mesh->InspectorTroubleshoot();
    CheckTopology(*mesh, 0, periodic ? 0 : 2);
}

/**
 * @brief Exercises the minimal two-pole case and rejects nonrepresentable samples.
 */
void CheckLimits() {
    Lathe::Isolator preview;
    auto&           path = *preview.GetPath();
    RequireSurface(!preview.Build() && path.Empty(), "Empty lathe produced geometry");
    path = Profile(1, 1);
    preview.SetSegmentsCount(2);
    preview.SetSteps(7);
    const auto first = preview.Build();
    CheckRevolution(first, false);
    RequireSurface(first->VerticesCount() == 9 && first->FacesCount() == 14, "Incorrect pole fans");

    /*
     * Changing the preview resolution must leave the previous result intact.
     */
    preview.SetSteps(2);
    RequireSurface(!preview.Build() && first->FacesCount() == 14, "Invalid sector count");
    preview.SetSteps(std::numeric_limits<size_t>::max());
    RequireSurface(!preview.Build(), "Overflow accepted");
    preview.SetSteps(8);
    path.Clear();
    path.MoveTo(0, 1);
    path.BezierTo(0, 1, 0, 1, 0, 1);
    RequireSurface(path.Empty(), "Coincident controls created a span");
    path.BezierTo(0, 1, 0, 0, 0, -1);
    RequireSurface(!preview.Build(), "Collapsed profile accepted");
    path.Clear();
    path.MoveTo(1, 1);
    path.BezierTo(1, 0.5f, -1, -0.5f, -1, -1);
    RequireSurface(!preview.Build(), "Pinched profile accepted");

    Lathe::PathSubdivision samples;
    samples.Performer(Profile(3, 1));
    RequireSurface(samples.IsClosed() && samples.Points().size() == 17, "Lost shared profile knot");
    samples.Performer(path, 0);
    RequireSurface(samples.Empty(), "Stale samples");
}
}

/**
 * @brief Checks five profile families across a thousand independent resolutions and scales.
 * @param argc Number of process arguments.
 * @param argv Optional reference flag requests the ordered comparison table.
 * @return Nonzero when an output is missing or fails a topology check.
 */
int main(int argc, char** argv) {
    try {
        CheckLimits();
        const bool report = argc > 1 && std::string_view(argv[1]) == "reference";
        for (unsigned id = 0; id < 1000; ++id) {
            const auto soup = LatheSample(id);
            CheckRevolution(soup, id % 5 == 3);
            if (report) {
                ReportLathe(id, *soup);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Lathe failure: %s\n", error.what());
        return 1;
    }
}
