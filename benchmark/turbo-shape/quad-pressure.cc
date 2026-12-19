/**
 * @file quad-pressure.cc
 * @brief Generates large closed assemblies and audits every converted mesh independently.
 */

#include "quad-large.h"
#include "quad-traces.h"
#include "surface-topology.h"

#include <convert/soup.h>
#include <surface/doctor/doctor.h>
#include <tris/quad.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;
using namespace XOS::TS::Test::QuadCases;

/**
 * @brief Runs a large reconstruction, checks its halfedges and asks Doctor about all contacts.
 * @param id Case to replay.
 * @param seed Fixed pseudorandom seed.
 * @return True when all topology and geometry tests pass on a published result.
 */
bool Run(unsigned id, unsigned seed) {
    Geometry   fixture(id, seed);
    int        chi   = 0;
    const auto input = Generate(fixture, chi);
    const auto count = fixture.triangles_.size();
    RequireSurface(count > 100000 && input->IsManifold(true), "Invalid large input");
    RequireSurface(
        int64_t(input->Vertices().size()) - int64_t(count / 2) == chi,
        "Input Euler characteristic");
    const size_t limit     = id % kFamilies.size() == 3 ? 1800 : count * 3 / 4;
    const bool   automatic = (id / kFamilies.size()) % 2 == 0;
    TrisQuad     converter(input);
    const auto   start    = std::chrono::steady_clock::now();
    const bool   accepted = automatic ? converter.Convert() : converter.Convert(limit);
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto& r     = converter.Report();
    bool        clean = false;
    EdgeTraces  traces;
    if (accepted && converter.GetSoup()) {
        const auto& soup = *converter.GetSoup();
        RequireSurface(soup.IsManifoldSurface(true) && soup.Check(), "Non-manifold soup");
        RequireSurface(
            int64_t(soup.VerticesCount()) - int64_t(soup.FacesCount()) == chi,
            "Changed Euler characteristic");
        RequireSurface(
            r.automatic_ == automatic && (automatic || r.face_limit_ == limit) &&
                r.faces_ <= r.face_limit_,
            "Budget mismatch");
        for (const auto degree : soup.FacesVerticesCount().View()) {
            RequireSurface(degree == 4, "Non-quad output");
        }
        traces = TraceEdges(soup);
        RequireSurface(
            traces.runs_ && traces.cycles_ <= traces.runs_ && std::isfinite(traces.turn_rms_deg_),
            "Invalid edge chains");
        auto mesh = Convert::SoupConversion::ToMesh(converter.GetSoup().get());
        RequireSurface(
            mesh && mesh->FacesCount() == soup.FacesCount() &&
                mesh->VerticesCount() == soup.VerticesCount(),
            "Halfedge conversion mismatch");
        CheckTopology(*mesh, 0);
        clean = Surface::Doctor::Inspect(*mesh).IsClean();
    }
    std::printf(
        "%u,%s,%s,%zu,%d,%zu,%zu,%zu,%d,%d,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.3f,%zu,%zu,%.7g,%.7g,%."
        "7g\n",
        id,
        kFamilies[id % kFamilies.size()],
        automatic ? "auto" : "manual",
        count,
        chi,
        r.estimated_faces_,
        r.face_limit_,
        accepted ? r.faces_ : 0,
        int(r.status_),
        int(clean),
        r.edge_cv_,
        r.area_cv_,
        r.min_jacobian_,
        r.max_aspect_,
        r.volume_error_,
        r.scale_ ? std::max(r.source_error_, r.result_error_) / r.scale_ : 0,
        ms,
        traces.runs_,
        traces.cycles_,
        traces.short_edges_,
        traces.run_mean_,
        traces.turn_rms_deg_);
    return accepted && clean;
}

/**
 * @brief Parses a decimal CLI argument without accepting partial values.
 * @param text Raw argument.
 * @param value Parsed unsigned integer.
 * @return True on complete conversion.
 */
bool Number(std::string_view text, unsigned& value) {
    const auto end    = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}
}

/**
 * @brief Streams one CSV row per case and keeps memory bounded by processing one model at a time.
 * @param argc Argument count.
 * @param argv Optional count, first case id and random seed.
 * @return Nonzero on any unexpected rejection or invalid output.
 */
int main(int argc, char** argv) {
    unsigned count = 12, first = 0, seed = 724933;
    if (argc > 4 || (argc > 1 && !Number(argv[1], count)) ||
        (argc > 2 && !Number(argv[2], first)) || (argc > 3 && !Number(argv[3], seed)) || !count ||
        count > UINT32_MAX - first) {
        return 2;
    }
    std::puts(
        "id,family,mode,triangles,euler,estimate,limit,quads,status,doctor,edge_cv,area_cv,min_"
        "jacobian,max_aspect,volume_error,sampled_error_over_diagonal,convert_ms,runs,cycles,short_"
        "edges,run_mean,turn_rms_deg");
    unsigned failures = 0;
    for (unsigned i = first; i < first + count; ++i) {
        try {
            failures += !Run(i, seed);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "case=%u exception=%s\n", i, e.what());
            ++failures;
        }
        std::fflush(stdout);
    }
    std::fprintf(stderr, "seed=%u cases=%u failed=%u\n", seed, count, failures);
    return failures ? 1 : 0;
}
