/**
 * @file quad-evaluate.cc
 * @brief Rechecks exported remeshes without trusting any producer's quality report.
 */

#include "quad-traces.h"

#include <base/math/nearest.h>
#include <bvh/triangle-projector.h>
#include <convert/soup.h>
#include <soup/io/io.h>
#include <soup/soup.h>
#include <soup/tess/triangulator.h>
#include <surface/doctor/doctor.h>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <span>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS;
using Projector = XOS::TS::Detail::TriangleProjector;
using Vec       = glm::dvec3;

/**
 * @brief Keeps vertex and triangle storage alive while its projector borrows both buffers.
 */
struct Geometry {
    /**
     * @brief Original polygon rings, their tessellation, and the spatial query structure.
     */
    std::shared_ptr<Soup>         soup_;
    SoupTrianglesIndicesContainer triangles_;
    std::unique_ptr<Projector>    tree_;

    /**
     * @brief Reads geometry without welding, projecting, repairing or dropping polygons.
     * @param path Source file with positions and indexed faces.
     * @throws std::runtime_error If the complete triangle stream cannot be recovered.
     */
    explicit Geometry(const char* path) {
        std::string error;
        soup_ = SoupIO::LoadFile(path, {}, &error);
        if (!soup_ || !soup_->Check() || !soup_->FacesCount() ||
            !SoupTriangulator::PerformReadOnly(soup_.get(), &triangles_, true)) {
            throw std::runtime_error("Cannot measure " + std::string(path) + " " + error);
        }
        const auto&                     buffer = triangles_.Indices();
        const std::span<const uint32_t> ids(buffer.Data(), buffer.Count());
        if (ids.size() / 3 + 2 * soup_->FacesCount() != soup_->FacesIndices().Count()) {
            throw std::runtime_error("Tessellation lost a polygon");
        }
        tree_ = std::make_unique<Projector>(soup_->Vertices().View(), ids);
    }

    /**
     * @brief Counts components and compares their Euler characteristics for closed shells.
     * @return Sorted twice-Euler values computed from indexed triangles.
     */
    std::vector<int64_t> Topology() const {
        std::vector<uint32_t> root(soup_->VerticesCount());
        std::iota(root.begin(), root.end(), 0u);
        const auto find = [&](uint32_t v) {
            while (root[v] != v) {
                root[v] = root[root[v]];
                v       = root[v];
            }
            return v;
        };
        const auto&                     buffer = triangles_.Indices();
        const std::span<const uint32_t> ids(buffer.Data(), buffer.Count());
        for (size_t i = 0; i < ids.size(); i += 3) {
            for (size_t j = 1; j <= 2; ++j) {
                const auto a = find(ids[i]), b = find(ids[i + j]);
                root[std::max(a, b)] = std::min(a, b);
            }
        }
        std::vector<int64_t> values(root.size());
        for (auto i : root) {
            values[find(i)] += 2;
        }
        for (size_t i = 0; i < ids.size(); i += 3) {
            --values[find(ids[i])];
        }
        std::vector<int64_t> result;
        for (size_t i = 0; i < root.size(); ++i) {
            if (i == root[i]) {
                result.push_back(values[i]);
            }
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    /**
     * @brief Sums oriented tetrahedra around a local origin.
     * @return Six times the signed volume. Open or crossing meshes have no valid solid volume.
     */
    double Volume() const {
        const auto base = tree_->Extents().low_;
        double     sum  = 0;
        for (size_t i = 0; i < tree_->Count(); ++i) {
            const auto [a, b, c] = tree_->Face(i);
            sum += glm::dot(a - base, glm::cross(b - base, c - base));
        }
        return sum;
    }
};

/**
 * @brief Computes area-weighted distances on a fixed stencil or a dense barycentric grid.
 * @param from Domain of the samples.
 * @param to Target surface.
 * @param divisions Edge intervals, or zero for the original seven samples.
 * @return Maximum distance and area-weighted mean squared distance.
 */
std::pair<double, double> Distances(const Projector& from, const Projector& to, int divisions) {
    double peak = 0, sum = 0, weight = 0;
    for (size_t i = 0; i < from.Count(); ++i) {
        const auto [a, b, c] = from.Face(i);
        const double area    = glm::length(glm::cross(b - a, c - a));
        double       local   = 0;
        const auto   sample  = [&](const Vec& p) {
            const auto   d       = p - to.Project(p);
            const double squared = glm::dot(d, d);
            peak                 = std::max(peak, squared);
            local += squared;
        };
        if (divisions) {
            /*
             * Every sixth interval includes all seven original samples.
             * Keep integer barycentric indices to cover the final edge.
             */
            for (int u = 0; u <= divisions; ++u) {
                for (int v = 0; v <= divisions - u; ++v) {
                    sample(
                        (double(u) * a + double(v) * b + double(divisions - u - v) * c) /
                        double(divisions));
                }
            }
            weight += ((divisions + 1) * (divisions + 2) / 2) * area;
        } else {
            for (auto p : {a, b, c, (a + b) * .5, (a + c) * .5, (b + c) * .5, (a + b + c) / 3.}) {
                sample(p);
            }
            weight += 7 * area;
        }
        sum += local * area;
    }
    if (!(weight > 0 && std::isfinite(sum))) {
        throw std::runtime_error("Invalid sampling domain");
    }
    return {std::sqrt(peak), sum / weight};
}

/**
 * @brief Reports dimensions and shape quality even when a result fails the solid checks.
 * @param soup Unmodified output of one remesher.
 * @return True for a pure quad surface with positive corner orientation.
 */
bool Cells(const Soup& soup) {
    const auto            positions = soup.Vertices().View();
    const auto            ids       = soup.FacesIndices().View();
    std::vector<unsigned> valence(positions.size());
    size_t                quads = 0, offset = 0;
    double                sum = 0, squares = 0, angles = 0, worst = 1, areas = 0, areasSquared = 0;
    for (size_t n : soup.FacesVerticesCount().View()) {
        if (n < 3 || offset + n > ids.size()) {
            throw std::runtime_error("Invalid loop");
        }
        const auto point = [&](size_t j) { return Vec(positions[ids[offset + j % n]]); };
        Vec        normal(0);
        for (size_t j = 0; j < n; ++j) {
            ++valence[ids[offset + j]];
            const Vec a = point(j) - point(0), b = point(j + 1) - point(0);
            normal += glm::cross(a, b);
            const auto edge = glm::length(b - a);
            sum += edge;
            squares += edge * edge;
        }
        const auto area = glm::length(normal);
        areas += area;
        areasSquared += area * area;
        if (n == 4) {
            ++quads;
            for (size_t i = 0; i < 4; ++i) {
                const auto u = point(i + 1) - point(i), v = point(i + 3) - point(i);
                const auto d = glm::length(u) * glm::length(v);
                if (!(d > 0 && area > 0)) {
                    worst = -1;
                    continue;
                }
                const double skew = std::asin(std::clamp(glm::dot(u, v) / d, -1., 1.));
                angles += skew * skew;
                worst = std::min(worst, glm::dot(normal, glm::cross(u, v)) / (d * area));
            }
        }
        offset += n;
    }
    const size_t irregular =
        std::count_if(valence.begin(), valence.end(), [](unsigned n) { return n != 4; });
    const auto cv = [](double n, double sum, double squares) {
        return std::sqrt(std::max(0., n * squares / (sum * sum) - 1.));
    };
    std::printf(
        "faces=%zu quads=%zu vertices=%zu edge_cv=%.9g area_cv=%.9g angle_rms_deg=%.9g "
        "min_jacobian=%.9g irregular=%.9g ",
        soup.FacesCount(),
        quads,
        positions.size(),
        cv(ids.size(), sum, squares),
        cv(soup.FacesCount(), areas, areasSquared),
        quads ? std::sqrt(angles / (4 * quads)) * 180. / std::acos(-1.) : -1.,
        quads ? worst : -1.,
        double(irregular) / positions.size());
    return quads == soup.FacesCount() && worst > .04;
}

/**
 * @brief Measures lost alignment along input creases of at least sixty degrees.
 * @param source Triangles shared by every contestant.
 * @param output Actual polygon edges, excluding all artificial tessellation diagonals.
 * @param diagonal Input bounding-box diagonal used to set the sampling tolerance.
 */
void TraceFeatures(const Geometry& source, const Soup& output, double diagonal) {
    using namespace XOS::TS::Detail;
    std::unordered_map<uint64_t, size_t> first;
    std::vector<std::pair<Vec, Vec>>     creases;
    const auto&                          input  = source.triangles_.Indices();
    const auto                           normal = [&](size_t face) {
        const auto [a, b, c] = source.tree_->Face(face);
        return glm::normalize(glm::cross(b - a, c - a));
    };
    for (size_t i = 0; i < input.Count(); ++i) {
        const auto a = input.Data()[i], b = input.Data()[i - i % 3 + (i + 1) % 3];
        const auto key         = (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
        const auto [it, fresh] = first.try_emplace(key, i / 3);
        if (!fresh && glm::dot(normal(it->second), normal(i / 3)) <= .5) {
            const auto points = source.soup_->Vertices().View();
            creases.emplace_back(points[a], points[b]);
        }
    }
    if (creases.empty()) {
        std::printf("features=0 crease_loss=0 ");
        return;
    }

    const auto                                 ids      = output.FacesIndices().View();
    const auto                                 vertices = output.Vertices().View();
    std::vector<Bounds>                        bounds;
    std::vector<std::pair<uint32_t, uint32_t>> segments;
    first.clear();
    size_t offset = 0;
    for (size_t n : output.FacesVerticesCount().View()) {
        for (size_t j = 0; j < n; ++j) {
            const auto a = ids[offset + j], b = ids[offset + (j + 1) % n];
            const auto key = (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
            if (!first.try_emplace(key, 0).second) {
                continue;
            }
            segments.emplace_back(a, b);
            auto& box = bounds.emplace_back();
            box.Extend(vertices[a]);
            box.Extend(vertices[b]);
        }
        offset += n;
    }
    BoxTree tree;
    tree.Build(bounds);
    const double cosine = std::cos(std::acos(-1.) / 12.);
    double       total = 0, missed = 0;
    for (const auto& [a, b] : creases) {
        const auto distance  = glm::length(b - a);
        const auto direction = (b - a) / distance;
        for (double t : {.25, .5, .75}) {
            const auto sample = glm::mix(a, b, t);
            double     radius = diagonal * diagonal * 1.e-6;
            tree.Search(
                radius,
                [&](const Bounds& box) { return box.DistanceSquared(sample); },
                [&](unsigned i) {
                    const auto [s, e] = segments[i];
                    const Vec p = vertices[s], q = vertices[e];
                    if (std::abs(glm::dot(q - p, direction)) >= cosine * glm::length(q - p) &&
                        Math::Nearest::Squared(Math::Nearest::OnSegment(sample, p, q) - sample) <=
                            radius) {
                        radius = 0;
                    }
                });
            total += distance;
            if (radius > 0) {
                missed += distance;
            }
        }
    }
    std::printf("features=%zu crease_loss=%.10g ", creases.size(), missed / total);
}

/**
 * @brief Uses identical validation and sampling rules for each candidate.
 * @param source Original triangles supplied to every remesher.
 * @param output Unrepaired exported mesh.
 * @param divisions Number of edge intervals for both directions, zero for seven samples.
 */
void Evaluate(const Geometry& source, const Geometry& output, int divisions) {
    const auto& soup   = *output.soup_;
    const bool  cells  = Cells(soup);
    const bool  closed = soup.IsManifoldSurface(true);
    auto        mesh   = Convert::SoupConversion::ToMesh(&soup);
    const bool  intact = mesh && mesh->FacesCount() == soup.FacesCount() &&
                        mesh->VerticesCount() == soup.VerticesCount();
    const auto   report   = intact ? Surface::Doctor::Inspect(*mesh) : Surface::Doctor::Report{};
    const bool   topology = closed && source.Topology() == output.Topology();
    const bool   solid    = closed && intact && report.IsClean();
    const auto&  box      = source.tree_->Extents();
    const double diagonal = glm::length(box.high_ - box.low_);
    const auto   traces   = Test::TraceEdges(soup);
    std::printf(
        "runs=%zu cycles=%zu short_edges=%.10g run_mean=%.10g turn_rms_deg=%.10g ",
        traces.runs_,
        traces.cycles_,
        traces.short_edges_,
        traces.run_mean_,
        traces.turn_rms_deg_);
    TraceFeatures(source, soup, diagonal);
    const auto [a, m] = Distances(*source.tree_, *output.tree_, divisions);
    const auto [b, n] = Distances(*output.tree_, *source.tree_, divisions);
    const auto volume = source.Volume();
    if (!(diagonal > 0) || !std::isfinite(volume) || volume == 0) {
        throw std::runtime_error("Invalid reference volume or diagonal");
    }
    std::printf(
        "closed=%d intersections=%lld solid=%d topology=%d valid=%d forward=%.10g reverse=%.10g "
        "peak=%.10g rms=%.10g volume_delta=%.10g\n",
        int(closed),
        intact && report.complete_ ? static_cast<long long>(report.intersections_.size()) : -1LL,
        int(solid),
        int(topology),
        int(solid && cells && topology),
        a / diagonal,
        b / diagonal,
        std::max(a, b) / diagonal,
        std::sqrt(.5 * (m + n)) / diagonal,
        output.Volume() / volume - 1.);
}
}

/**
 * @brief Measures one source and one result with no producer-specific corrections.
 * @param argc Number of command-line arguments.
 * @param argv Input and candidate filenames, optionally followed by 1 to 64 edge intervals.
 * @return Zero when metrics were obtained. The valid field records geometric acceptance.
 */
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        return 2;
    }
    int divisions = 0;
    if (argc == 4) {
        const auto end    = argv[3] + std::char_traits<char>::length(argv[3]);
        const auto parsed = std::from_chars(argv[3], end, divisions);
        if (parsed.ec != std::errc{} || parsed.ptr != end || divisions < 1 || divisions > 64) {
            return 2;
        }
    }
    try {
        Evaluate(Geometry(argv[1]), Geometry(argv[2]), divisions);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
