/**
 * @file curve-stress.cc
 * @brief Compare edited curve chains with independent double-precision samples.
 */

#include "adjustment-tests.h"
#include "../../components/nerion-render/shader/shader-graph.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/nodes/curve-table.h"
#include "../../components/nerion-render/svm/view-response.h"
#include "../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief All channels in this workload share endpoints at zero and one.
 */
using Row   = std::array<double, 257>;
using Knots = std::vector<glm::vec2>;

/**
 * @brief Create an ordered set of knots with independently displaced bends.
 * @param random Reproducible engine owned by this seed.
 * @return A curve in the interior of the unit square with three to nine knots.
 */
Knots MakeKnots(std::mt19937& random) {
    const auto unit  = [&] { return float(random() >> 8) * 0x1p-24f; };
    const auto count = 3u + (random() % 7u);
    Knots      points(count);
    for (unsigned i = 0; i < count; ++i) {
        const float offset = (i == 0 || i + 1 == count) ? 0.f : 0.3f * (unit() - 0.5f);
        points[i]          = {(float(i) + offset) / float(count - 1), 0.125f + 0.75f * unit()};
    }
    return points;
}

/**
 * @brief Evaluate straight segments at the mathematical sampling positions.
 * @param knots Input control polygon.
 * @return Linear samples calculated without the renderer's curve implementation.
 */
Row ReferenceGrid(const Knots& knots) {
    Row samples{};
    for (unsigned i = 0; i < samples.size(); ++i) {
        const auto x   = double(i) / 256.;
        auto       end = knots.begin() + 1;
        while (end->x < x) {
            ++end;
        }
        const auto a = glm::dvec2{end[-1]}, b = glm::dvec2{*end};
        samples[i] = std::lerp(a.y, b.y, (x - a.x) / (b.x - a.x));
    }
    return samples;
}

/**
 * @brief Interpolate a reference grid and extend its outer cells without clipping.
 * @param samples Full-precision knot or composite grid.
 * @param x Input coordinate.
 * @return Filtered value.
 */
double Lookup(const Row& samples, double x) {
    const double position = x * 256.;
    const auto   i        = unsigned(std::clamp(position, 0., 255.));
    return std::lerp(samples[i], samples[i + 1], position - double(i));
}

/**
 * @brief Check one snapshot of the live scalar and RGB chain at 64 sample points.
 * @param material Compiled material with geometry and UV inputs.
 * @param scalar Reference grid for the upstream Float Curve.
 * @param rgb Per-channel curves composed with the combined RGB curve.
 * @param weight User-controlled strength of the last node.
 * @param order Cyclic permutation of the scalar output and UV components.
 * @return Largest absolute difference across all color channels.
 * @throws std::runtime_error If a required hit program or texture was lost.
 */
double CompareCurve(
    const MeshMaterial&       material,
    const Row&                scalar,
    const std::array<Row, 3>& rgb,
    double                    weight,
    unsigned                  order) {
    const auto* surface = material.Standard();
    if (!surface || !surface->closures_ || surface->closures_->leaves_.size() != 1 ||
        surface->closures_->masks_.size() != 2) {
        throw std::runtime_error("Curve stress expected two composed tables on one emitter");
    }
    const auto& set  = *surface->closures_;
    const auto* leaf = set.leaves_[0].material_.Standard();
    if (!leaf || !leaf->view_response_) {
        throw std::runtime_error("Curve stress lost its dynamic signal");
    }
    double               error = 0.;
    Detail::ShadingPoint hit;
    hit.path_sampling_ = true;
    for (unsigned i = 0; i < 64; ++i) {
        const auto u      = double(i) / 64.;
        const auto v      = double((i * 17 + 11) % 64) / 64.;
        hit.uv_           = {float(u), float(v)};
        const auto result = leaf->view_response_->Evaluate(
            Detail::ViewResponse::EMISSION,
            {0, 0, 1},
            {0, 0, 1},
            true,
            1.f,
            {},
            {},
            hit,
            {},
            set.masks_);
        const std::array source{Lookup(scalar, 0.125 + u * 0.75), v, u};
        for (unsigned lane = 0; lane < 3; ++lane) {
            const double value    = source[(lane + order) % 3];
            const double expected = std::lerp(value, Lookup(rgb[lane], value), weight);
            if (!std::isfinite(result[lane])) {
                throw std::runtime_error("Nonfinite curve stress output");
            }
            error = std::max(error, std::abs(result[lane] - expected));
        }
    }
    return error;
}

}  // namespace

/**
 * @brief Publish and re-edit randomized, independently permuted Float and RGB curve graphs.
 * @throws std::runtime_error For a stale snapshot, lost operand or excessive interpolation error.
 */
void CheckCurveStress() {
    constexpr unsigned kCount     = 4096;
    constexpr double   kTolerance = 1.e-4;
    double             peak       = 0.;
    unsigned           worst      = 0;
    for (unsigned seed = 0; seed < kCount; ++seed) {
        std::mt19937 random(seed);
        ShaderGraph  graph;
        const auto   uv = graph.SplitXyz(graph.Uv());
        const auto   x =
            graph.Sum(graph.Multiply(graph.LightPath(), 0.125f), graph.Multiply(uv[0], 0.75f));
        const auto       first  = MakeKnots(random);
        const auto       scalar = ReferenceGrid(first);
        const std::array source{graph.FloatCurve(x, first), uv[1], uv[0]};
        const auto       order = unsigned(random() % 3);
        const auto       input =
            graph.Rgb(source[order], source[(order + 1) % 3], source[(order + 2) % 3]);
        const auto         common   = MakeKnots(random);
        const auto         combined = ReferenceGrid(common);
        const auto         node     = graph.ColorCurve(input, common, 0.375f);
        std::array<Row, 3> rgb{};
        const auto         edit = [&](unsigned lane) {
            const auto knots = MakeKnots(random);
            graph.SetCurve(node, lane, knots);
            const auto channel = ReferenceGrid(knots);
            std::ranges::transform(
                combined, rgb[lane].begin(), [&](double v) { return Lookup(channel, v); });
        };
        for (unsigned lane = 0; lane < 3; ++lane) {
            edit(lane);
        }
        const auto original = graph.Emission(node);
        const auto before   = rgb;

        /*
         * Evaluate the new result first so any mutation of the older
         * binding is visible when the original graph is revisited.
         */
        edit(unsigned(random() % 3));
        graph.Set(node, "factor", 0.875f);
        const auto changed     = graph.Compile();
        const auto afterError  = CompareCurve(changed, scalar, rgb, 0.875, order);
        const auto beforeError = CompareCurve(original, scalar, before, 0.375, order);
        if (const auto error = std::max(afterError, beforeError); error > peak) {
            peak  = error;
            worst = seed;
        }
        if (peak > kTolerance) {
            throw std::runtime_error(
                "Curve stress mismatch at seed " + std::to_string(seed) + " error " +
                std::to_string(peak));
        }
    }
    const nlohmann::json result{
        {        "firstSeed",                   0},
        {           "graphs",              kCount},
        {"snapshotsPerGraph",                   2},
        {"pointsPerSnapshot",                  64},
        {         "channels", kCount * 2 * 64 * 3},
        {"absoluteTolerance",          kTolerance},
        {      "maxAbsError",                peak},
        {        "worstSeed",               worst},
        {           "passed",                true}
    };
    std::cout << result.dump() << '\n';
}

/**
 * @brief Export the original controls and both published lookup paths for Blender verification.
 * @throws std::runtime_error If publication unexpectedly bypasses a smooth lookup table.
 */
void ExportCurveTables() {
    constexpr unsigned   kCount = 384;
    constexpr std::array modes{CurveHandle::AUTO, CurveHandle::AUTO_CLAMPED, CurveHandle::VECTOR};
    constexpr std::array names{"AUTO", "AUTO_CLAMPED", "VECTOR"};
    for (unsigned seed = 0; seed < kCount; ++seed) {
        std::mt19937 random(seed);
        auto         points = MakeKnots(random);

        /*
         * Every profile sees both extension modes. Include plateaus and force
         * at least one smooth point so a small curve still takes the table path.
         */
        if ((seed / 6) % 3 == 1) {
            points[1].y = points[2].y;
        }
        std::vector<CurveHandle> handles;
        nlohmann::json           record;
        record["seed"]           = seed;
        record["type"]           = "floatCurve";
        const bool horizontal    = (seed / 3) % 2;
        record["curveExtension"] = horizontal ? "HORIZONTAL" : "EXTRAPOLATED";
        for (const auto& point : points) {
            const auto mode = seed % 3 != 2     ? seed % 3
                              : handles.empty() ? random() % 2
                                                : random() % 3;
            handles.push_back(modes[mode]);
            record["curves"]["0"].push_back({point.x, point.y});
            record["curveHandles"]["0"].push_back(names[mode]);
        }
        ShaderGraph graph;
        const auto  curve = graph.FloatCurve(graph.SplitXyz(graph.Uv())[0], points);
        graph.SetCurve(curve, 0, points, handles);
        if (horizontal) {
            graph.SetCurveExtension(curve, CurveExtension::HORIZONTAL);
        }
        const auto  material = graph.Emission(curve);
        const auto& table    = graph.Get(curve.first).curves_->table_;
        if (!material.ForwardGraph() || !table || !table->trace_image_) {
            throw std::runtime_error("Smooth curve missing from a material program");
        }

        /*
         * Read each grid position through the respective runtime decoder,
         * including the last hit sample which uses the final interpolation cell.
         */
        constexpr unsigned kSteps = Detail::CurveTable::kIntervals;
        for (unsigned i = 0; i <= kSteps; ++i) {
            const auto x = float(i) / kSteps;
            record["trace"].push_back(table->SampleTrace(0, x));
            record["forward"].push_back(table->Sample(0, x));
        }
        std::cout << record.dump() << '\n';
    }
}

}  // namespace XOS::Nerion::Test
