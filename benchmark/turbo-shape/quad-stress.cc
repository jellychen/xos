/**
 * @file quad-stress.cc
 * @brief Exercises closed quad reconstruction and independently checks published topology.
 */

#include "quad-cases.h"
#include "quad-traces.h"
#include "surface-topology.h"

#include <base/parallel/parallel.h>
#include <convert/soup.h>
#include <surface/doctor/doctor.h>
#include <tris/quad.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numeric>
#include <string_view>
#include <type_traits>
#include <unordered_set>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;
using namespace XOS::TS::Test::QuadCases;

/**
 * @brief Per-input measurements retained in index order independently of scheduling.
 */
struct Sample {
    /**
     * @brief Converter metrics and independent validation result.
     */
    QuadReport report_;
    EdgeTraces traces_;
    bool       valid_ = false;

    /**
     * @brief Input complexity, user budget, and result fingerprint for reproducibility.
     */
    size_t   triangles_ = 0, budget_ = 0;
    uint64_t digest_ = 0;
};

/**
 * @brief Checks every polygon edge and the Euler characteristic without using the audit code.
 * @param input Original indexed surface.
 * @param mesh Published candidate.
 * @param sample Input budget and signature destination.
 * @return True for a complete orientable all-quad output.
 */
bool Validate(const Tris& input, const Soup& mesh, Sample& sample) {
    const auto& report = sample.report_;
    const auto  n      = mesh.FacesCount();
    if (!mesh.Check() || !mesh.IsManifoldSurface(true) || !n || n > sample.budget_ ||
        n != report.faces_ || !report.watertight_ || report.status_ != QuadStatus::SUCCESS ||
        int64_t(mesh.VerticesCount()) - int64_t(n) !=
            int64_t(input.Vertices().size()) - int64_t(sample.triangles_ / 2) ||
        !(std::max(report.source_error_, report.result_error_) <= report.max_error_) ||
        !(report.volume_error_ <= .1 && report.min_jacobian_ > .04 && report.scale_ > 0)) {
        return false;
    }
    uint64_t   hash = 14695981039346656037ULL;
    const auto mix  = [&](uint32_t value) { hash = (hash ^ value) * 1099511628211ULL; };
    for (const auto& p : mesh.Vertices().View()) {
        for (int axis = 0; axis < 3; ++axis) {
            mix(std::bit_cast<uint32_t>(p[axis]));
        }
    }
    std::unordered_set<uint64_t> edges;
    edges.reserve(n * 4);
    const auto ids = mesh.FacesIndices().View();
    for (size_t f = 0; f < n; ++f) {
        if (mesh.FacesVerticesCount()[f] != 4) {
            return false;
        }
        for (unsigned j = 0; j < 4; ++j) {
            const auto a = ids[4 * f + j], b = ids[4 * f + (j + 1) % 4];
            if (a == b || !edges.insert((uint64_t(a) << 32) | b).second) {
                return false;
            }
            mix(a);
        }
    }
    sample.digest_ = hash;
    return std::all_of(edges.begin(), edges.end(), [&](uint64_t edge) {
        return edges.contains(std::rotl(edge, 32));
    });
}

/**
 * @brief Rebuilds one generated mesh and cross-checks a subset with the halfedge doctor.
 * @param id Case number used in failure reports.
 * @param seed Fixed run seed.
 * @param automatic Use the size estimator instead of an explicit maximum.
 * @param sample Place to publish the measurements.
 */
void Exercise(unsigned id, unsigned seed, bool automatic, Sample& sample) {
    Geometry geometry(id, seed);
    auto     input    = geometry.Build();
    sample.triangles_ = geometry.triangles_.size();
    sample.budget_    = geometry.Budget();
    TrisQuad   converter(input);
    const bool accepted = automatic ? converter.Convert() : converter.Convert(sample.budget_);
    sample.report_      = converter.Report();
    if (automatic) {
        sample.budget_ = sample.report_.face_limit_;
    }
    if (sample.report_.automatic_ != automatic || !sample.report_.estimated_faces_ ||
        sample.report_.estimated_faces_ > sample.budget_ ||
        sample.report_.face_limit_ != sample.budget_ || !accepted || !converter.GetSoup() ||
        !Validate(*input, *converter.GetSoup(), sample)) {
        return;
    }
    if (id < 240 || id % 257 == 0) {
        const auto mesh = Convert::SoupConversion::ToMesh(converter.GetSoup().get());
        if (!mesh || mesh->VerticesCount() != converter.GetSoup()->VerticesCount() ||
            mesh->FacesCount() != sample.report_.faces_) {
            return;
        }
        CheckTopology(*mesh, 0);
        if (!Surface::Doctor::Inspect(*mesh).IsClean()) {
            return;
        }
    }
    sample.traces_     = TraceEdges(*converter.GetSoup());
    const auto& traces = sample.traces_;
    sample.valid_ = traces.runs_ > 0 && traces.cycles_ <= traces.runs_ && traces.run_mean_ >= 1. &&
                    traces.short_edges_ >= 0. && traces.short_edges_ <= 1. &&
                    std::isfinite(traces.turn_rms_deg_);
}

/**
 * @brief Reports a distribution instead of hiding extreme cells in an average.
 * @param samples Input-ordered measurements.
 * @param name Column name and units.
 * @param value Accessor for the metric of a single accepted surface.
 */
template <class Function>
void Distribution(const std::vector<Sample>& samples, const char* name, Function value) {
    std::vector<double> data;
    data.reserve(samples.size());
    for (const auto& s : samples) {
        if (s.valid_) {
            if constexpr (std::is_invocable_v<Function, const EdgeTraces&>) {
                data.push_back(value(s.traces_));
            } else {
                data.push_back(value(s.report_));
            }
        }
    }
    if (!data.empty()) {
        std::sort(data.begin(), data.end());
        std::printf(
            "%s mean=%.7g min=%.7g p50=%.7g p95=%.7g p99=%.7g max=%.7g\n",
            name,
            std::accumulate(data.begin(), data.end(), 0.) / data.size(),
            data.front(),
            data[data.size() / 2],
            data[data.size() * 95 / 100],
            data[data.size() * 99 / 100],
            data.back());
    }
}

/**
 * @brief Parses a nonnegative decimal argument without accepting trailing junk.
 * @param text Command line string.
 * @param result Parsed integer.
 * @return True for a complete unsigned integer.
 */
bool Parse(std::string_view text, unsigned& result) {
    const auto* end    = text.data() + text.size();
    const auto  parsed = std::from_chars(text.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

}

/**
 * @brief Replays a deterministic corpus in serial or parallel configurations.
 * @param argc Argument count.
 * @param argv Optional count and seed, then auto to enable automatic sizing.
 * @return Nonzero on any rejection, invalid result or malformed argument.
 */
int main(int argc, char** argv) {
    unsigned   count = 240, seed = 20261218;
    const bool automatic = argc == 4 && std::string_view(argv[3]) == "auto";
    if ((argc > 3 && !automatic) || (argc > 1 && !Parse(argv[1], count)) ||
        (argc > 2 && !Parse(argv[2], seed)) || count == 0 || count > 1000000) {
        return 2;
    }
    std::vector<Sample> samples(count);
    const auto          start = std::chrono::steady_clock::now();
    Base::ParallelFor(count, 8, [&](size_t i) {
        try {
            Exercise(unsigned(i), seed, automatic, samples[i]);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "case=%zu exception=%s\n", i, e.what());
        }
    });
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    size_t   failures = 0, triangles = 0, quads = 0, features = 0, irregular = 0, checked = 0;
    uint64_t digest = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        triangles += s.triangles_;
        if (!s.valid_) {
            if (++failures <= 50) {
                std::printf(
                    "case=%zu family=%s triangles=%zu limit=%zu status=%d volume=%.7g\n",
                    i,
                    kNames[i % kNames.size()],
                    s.triangles_,
                    s.budget_,
                    int(s.report_.status_),
                    s.report_.volume_error_);
            }
            continue;
        }
        quads += s.report_.faces_;
        features += s.report_.feature_chains_;
        irregular += s.report_.irregular_vertices_;
        digest = digest * 1099511628211ULL + s.digest_;
        checked += i < 240 || i % 257 == 0;
    }
    std::printf(
        "mode=%s seed=%u count=%u failures=%zu doctor=%zu triangles=%zu quads=%zu features=%zu "
        "irregular=%zu digest=%016llx seconds=%.3f\n",
        automatic ? "auto" : "manual",
        seed,
        count,
        failures,
        checked,
        triangles,
        quads,
        features,
        irregular,
        (unsigned long long)digest,
        seconds);
    Distribution(
        samples, "estimate", [](const QuadReport& r) { return double(r.estimated_faces_); });
    Distribution(samples, "actual_faces", [](const QuadReport& r) { return double(r.faces_); });
    Distribution(samples, "edge_cv", [](const QuadReport& r) { return r.edge_cv_; });
    Distribution(samples, "area_cv", [](const QuadReport& r) { return r.area_cv_; });
    Distribution(samples, "min_jacobian", [](const QuadReport& r) { return r.min_jacobian_; });
    Distribution(samples, "max_aspect", [](const QuadReport& r) { return r.max_aspect_; });
    Distribution(
        samples, "relative_volume_error", [](const QuadReport& r) { return r.volume_error_; });
    Distribution(samples, "sampled_error_over_diagonal", [](const QuadReport& r) {
        return std::max(r.source_error_, r.result_error_) / r.scale_;
    });
    Distribution(samples, "short_edges", [](const EdgeTraces& r) { return r.short_edges_; });
    Distribution(samples, "run_mean", [](const EdgeTraces& r) { return r.run_mean_; });
    Distribution(samples, "turn_rms_deg", [](const EdgeTraces& r) { return r.turn_rms_deg_; });
    return failures ? 1 : 0;
}
