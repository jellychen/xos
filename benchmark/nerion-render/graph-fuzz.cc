/**
 * @file graph-fuzz.cc
 * @brief Compare published shader graphs with independent double-precision expressions.
 */

#include "graph-fuzz.h"
#include "../../components/nerion-render/shader/shader-graph.h"
#include "../../components/nerion-render/svm/program-key.h"
#include "../../common/json/nlohmann/json.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief The recipe uses public operation names, independent of SVM opcode numbering.
 */
constexpr std::array kMath{
    "ADD",        "SUBTRACT",       "MULTIPLY",     "DIVIDE",    "MULTIPLY_ADD", "POWER",
    "LOGARITHM",  "SQRT",           "INVERSE_SQRT", "ABSOLUTE",  "EXPONENT",     "MINIMUM",
    "MAXIMUM",    "LESS_THAN",      "GREATER_THAN", "SIGN",      "COMPARE",      "SMOOTH_MIN",
    "SMOOTH_MAX", "ROUND",          "FLOOR",        "CEIL",      "TRUNC",        "FRACT",
    "MODULO",     "FLOORED_MODULO", "WRAP",         "SNAP",      "PINGPONG",     "SINE",
    "COSINE",     "TANGENT",        "ARCSINE",      "ARCCOSINE", "ARCTANGENT",   "ARCTAN2",
    "SINH",       "COSH",           "TANH",         "RADIANS",   "DEGREES"};

/**
 * @brief Vector operators include component functions, geometric transforms and reductions.
 */
constexpr std::array kVectors{"ADD",           "SUBTRACT", "MULTIPLY", "DIVIDE",   "MULTIPLY_ADD",
                              "CROSS_PRODUCT", "PROJECT",  "REFLECT",  "REFRACT",  "FACEFORWARD",
                              "DOT_PRODUCT",   "DISTANCE", "LENGTH",   "SCALE",    "NORMALIZE",
                              "ABSOLUTE",      "POWER",    "SIGN",     "MINIMUM",  "MAXIMUM",
                              "ROUND",         "FLOOR",    "CEIL",     "FRACTION", "MODULO",
                              "WRAP",          "SNAP",     "SINE",     "COSINE",   "TANGENT"};

/**
 * @brief Both immutable programs see these same points after the parameter edit.
 */
constexpr unsigned   kPoints = 64;
constexpr std::array kBias{0.515625f, 0.640625f};
constexpr double     kTolerance = 1.e-5;

/**
 * @brief One generated stage with an optional independent branch feeding the running sum.
 */
struct Step {
    /**
     * @brief Name in the fixed operator tables and index into the per-hit input bundle.
     */
    std::string_view operation_;
    unsigned         source_;

    /**
     * @brief Select vector wiring and whether to fork from a raw dyadic input.
     */
    bool vector_, fork_;
};

/**
 * @brief Evaluate public Math semantics without executing shader instructions.
 * @param op Scalar name or a component-wise vector operation.
 * @param x Primary input, bounded in magnitude by one.
 * @param y Strictly positive divisor or parameter, always below one.
 * @return Double-precision result using a fixed third operand of one eighth.
 * @throws std::logic_error When a newly scheduled operation lacks a reference.
 */
[[nodiscard]] double Scalar(std::string_view op, double x, double y) {
    constexpr double kThird = 0.125;
    if (op == "ADD") {
        return x + y;
    }
    if (op == "SUBTRACT") {
        return x - y;
    }
    if (op == "MULTIPLY") {
        return x * y;
    }
    if (op == "DIVIDE") {
        return x / y;
    }
    if (op == "MULTIPLY_ADD") {
        return std::fma(x, y, kThird);
    }
    if (op == "POWER") {
        return x <= 0 ? 0 : std::pow(x, y);
    }
    if (op == "LOGARITHM") {
        return x <= 0 ? 0 : std::log2(x) / std::log2(y);
    }
    if (op == "SQRT") {
        return x > 0 ? std::sqrt(x) : 0;
    }
    if (op == "INVERSE_SQRT") {
        return x > 0 ? 1 / std::sqrt(x) : 0;
    }
    if (op == "ABSOLUTE") {
        return std::abs(x);
    }
    if (op == "EXPONENT") {
        return std::exp(x);
    }
    if (op == "MINIMUM") {
        return std::min(x, y);
    }
    if (op == "MAXIMUM") {
        return std::max(x, y);
    }
    if (op == "LESS_THAN") {
        return x < y;
    }
    if (op == "GREATER_THAN") {
        return x > y;
    }
    if (op == "SIGN") {
        return x == 0 ? 0 : std::copysign(1., x);
    }
    if (op == "COMPARE") {
        return std::abs(x - y) <= kThird;
    }
    if (op == "SMOOTH_MIN" || op == "SMOOTH_MAX") {
        const double t          = std::max(1. - std::abs(x - y) / kThird, 0.);
        const double correction = std::pow(t, 3.) * kThird / 6.;
        return op == "SMOOTH_MIN" ? std::min(x, y) - correction : std::max(x, y) + correction;
    }
    if (op == "ROUND") {
        return std::floor(x + 0.5);
    }
    if (op == "FLOOR") {
        return std::floor(x);
    }
    if (op == "CEIL") {
        return std::ceil(x);
    }
    if (op == "TRUNC") {
        return std::trunc(x);
    }
    if (op == "FRACT" || op == "FRACTION") {
        return x - std::floor(x);
    }
    if (op == "MODULO") {
        return std::fmod(x, y);
    }
    if (op == "FLOORED_MODULO") {
        return x - y * std::floor(x / y);
    }
    if (op == "WRAP") {
        return x - (y - kThird) * std::floor((x - kThird) / (y - kThird));
    }
    if (op == "SNAP") {
        return y * std::floor(x / y);
    }
    if (op == "PINGPONG") {
        return std::abs(std::remainder(x, 2 * y));
    }
    if (op == "SINE") {
        return std::sin(x);
    }
    if (op == "COSINE") {
        return std::cos(x);
    }
    if (op == "TANGENT") {
        return std::tan(x);
    }
    if (op == "ARCSINE") {
        return std::asin(x);
    }
    if (op == "ARCCOSINE") {
        return std::acos(x);
    }
    if (op == "ARCTANGENT") {
        return std::atan(x);
    }
    if (op == "ARCTAN2") {
        return std::atan2(x, y);
    }
    if (op == "SINH") {
        return std::sinh(x);
    }
    if (op == "COSH") {
        return std::cosh(x);
    }
    if (op == "TANH") {
        return std::tanh(x);
    }
    if (op == "RADIANS") {
        return x * std::numbers::pi / 180.;
    }
    if (op == "DEGREES") {
        return x * 180. / std::numbers::pi;
    }
    throw std::logic_error("Missing oracle for " + std::string{op});
}

/**
 * @brief Evaluate geometry in doubles and project all three signed components to a scalar.
 * @param op Vector Math operation.
 * @param a Dynamic vector assembled from chain, fork and shared values.
 * @param shared Strictly positive parameter used for scale, index or second vector.
 * @return Scalar result or a weighted sum of the transformed vector.
 * @throws std::logic_error If a component operation lacks an independent formula.
 */
[[nodiscard]] double Vector(std::string_view op, glm::dvec3 a, double shared) {
    const glm::dvec3 b{shared, 0.625, 0.75};
    if (op == "DOT_PRODUCT") {
        return glm::dot(a, b);
    }
    if (op == "LENGTH") {
        return glm::length(a);
    }
    if (op == "DISTANCE") {
        return glm::distance(a, b);
    }

    /*
     * The positive Z components exclude degenerate normals. FACEFORWARD
     * compares the positive second vector with a positive reference.
     */
    glm::dvec3 result{};
    if (op == "CROSS_PRODUCT") {
        result = glm::cross(a, b);
    } else if (op == "PROJECT") {
        result = glm::normalize(b) * glm::dot(a, glm::normalize(b));
    } else if (op == "REFLECT") {
        result = glm::reflect(a, glm::normalize(b));
    } else if (op == "REFRACT") {
        result = glm::refract(a, glm::normalize(b), shared);
    } else if (op == "FACEFORWARD") {
        result = -a;
    } else if (op == "SCALE") {
        result = a * shared;
    } else if (op == "NORMALIZE") {
        result = glm::normalize(a);
    } else {
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = Scalar(op, a[i], b[i]);
        }
    }
    return glm::dot(result, glm::dvec3{0.5, 0.25, 0.125});
}

/**
 * @brief Evaluate the authored topology without reading SVM rows, registers or constants.
 * @param steps Ordered stages of this seed.
 * @param point Original untransformed shading data.
 * @param camera True for primary rays, false for diffuse rays.
 * @param bias Snapshot-specific user parameter.
 * @return Tail, midpoint and path-tagged shared expression as independent color channels.
 */
[[nodiscard]] glm::dvec3
Reference(std::span<const Step> steps, const Detail::ShadingPoint& point, bool camera, float bias) {
    const std::array sources{point.uv_.y, point.position_.x, point.position_.y, float(camera)};
    const double     shared = point.uv_.x * 0.25 + bias;
    double           value = shared, middle = shared;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto&  stage   = steps[i];
        const double tap     = sources[stage.source_];
        const double operand = stage.fork_ ? tap : value;
        const double raw = stage.vector_ ? Vector(stage.operation_, {operand, tap, shared}, shared)
                                         : Scalar(stage.operation_, operand, shared);
        value            = 0.5 + 0.25 * std::tanh(raw + (stage.fork_ ? 0.5 * value : 0.));
        if (i == steps.size() / 2) {
            middle = value;
        }
    }
    return {value, middle, shared + (camera ? 0.0625 : 0.)};
}

/**
 * @brief Wire a shared per-hit expression and publish it before and after an edit.
 * @param steps Ordered stages using the four declared input taps.
 * @return Two immutable material responses that outlive their authoring graph.
 * @throws std::runtime_error If a live RGB program is lost or the layout changes.
 */
[[nodiscard]] std::array<Detail::ProgramKey, 2> Publish(std::span<const Step> steps) {
    ShaderGraph      graph;
    const auto       uv       = graph.SplitXyz(graph.Uv());
    const auto       position = graph.SplitXyz(graph.Geometry().position_);
    const std::array taps{uv[1], position[0], position[1], graph.LightPath()};
    const auto       shared = graph.Math("MULTIPLY_ADD", uv[0], 0.25f, kBias[0]);
    const auto       second = graph.Xyz(shared, 0.625f, 0.75f);
    ShaderLink       value = shared, middle = shared;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        const auto& tap  = taps[step.source_];
        const auto& left = step.fork_ ? tap : value;
        const auto  op   = step.operation_;
        ShaderLink  raw;
        if (step.vector_) {
            /*
             * Vector reductions have a scalar socket. For every other
             * operator the dot product keeps all three lanes live.
             */
            const auto input = graph.Xyz(left, tap, shared);
            raw              = graph.VectorMath(
                op,
                input,
                op == "SCALE" ? shared : second,
                op == "REFRACT" ? ShaderInput{shared} : ShaderInput{glm::vec3{0.125f}});
            if (raw.second != "value") {
                raw = graph.VectorMath("DOT_PRODUCT", raw, glm::vec3{0.5f, 0.25f, 0.125f});
            }
        } else {
            raw = graph.Math(op, left, shared, 0.125f);
        }
        if (step.fork_) {
            raw = graph.Math("MULTIPLY_ADD", value, 0.5f, raw);
        }

        /*
         * Bound future inputs independently of depth. Preserve a middle
         * value across the second half to exercise long register lifetimes.
         */
        value = graph.Math("MULTIPLY_ADD", graph.Math("TANH", raw), 0.25f, 0.5f);
        if (i == steps.size() / 2) {
            middle = value;
        }
    }
    /*
     * Some seeds connect only UV taps. Keep the camera flag live even
     * then, otherwise publication may legally bake the entire graph into
     * a texture and there will be no per-hit program to compare.
     */
    const auto tagged = graph.Math("MULTIPLY_ADD", taps[3], 0.0625f, shared);
    const auto first  = graph.Emission(graph.Rgb(value, middle, tagged));
    graph.Set(shared, "c", kBias[1]);
    const auto edited = graph.Compile();
    const auto key    = [](const MeshMaterial& material) -> Detail::ProgramKey {
        const auto* surface = material.Standard();
        if (!surface || !surface->view_response_ ||
            !surface->view_response_->programs_[Detail::ViewResponse::EMISSION]) {
            throw std::runtime_error("Emission program was not published");
        }
        return {.response_ = surface->view_response_};
    };
    const std::array snapshots{key(first), key(edited)};
    if (snapshots[0] != snapshots[1]) {
        throw std::runtime_error("Scalar parameter edit changed the shader specialization");
    }
    return snapshots;
}

/**
 * @brief Write an audit result and surface errors from both writing and closing.
 * @param file Destination in the user-selected report directory.
 * @param report Values and diagnostics for this invocation.
 * @throws std::ios_base::failure When the file cannot be written.
 */
void WriteReport(const std::filesystem::path& file, const nlohmann::json& report) {
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(file);
    output << report.dump(2) << '\n';
    output.close();
}

}

/**
 * @brief Replay a deterministic seed interval with both revisions of every graph.
 * @param directory Output directory for statistics and first failing recipe.
 * @param first First topology seed, inclusive.
 * @param count Number of successive seeds to compile.
 * @param depth Number of randomly scheduled stages per graph.
 * @throws std::invalid_argument For empty, overflowing or unrepresentable intervals.
 * @throws std::runtime_error If publication or numerical validation fails.
 */
void StressGraphPrograms(
    const std::filesystem::path& directory,
    unsigned                     first,
    unsigned                     count,
    unsigned                     depth) {
    if (!count || count - 1 > std::numeric_limits<unsigned>::max() - first || !depth ||
        depth > Detail::ShaderProgram::kLimit) {
        throw std::invalid_argument("Invalid graph fuzz seed range or depth");
    }
    std::filesystem::create_directories(directory);
    const auto start = std::chrono::steady_clock::now();

    /*
     * Keep JSON construction outside the inner loop. Counts describe
     * selected stages, excluding the fixed projection and range controls.
     */
    std::array<std::uint64_t, kMath.size()>    math{};
    std::array<std::uint64_t, kVectors.size()> vectors{};
    std::uint64_t                              evaluations = 0, rows = 0, forks = 0;
    std::size_t                                longest = 0;
    double                                     maximum = 0;
    std::vector<Step>                          steps(depth);
    nlohmann::json                             report{
                                    {            "first",      first},
                                    {            "count",      count},
                                    {            "depth",      depth},
                                    {   "pointsPerGraph",    kPoints},
                                    {        "snapshots",          2},
                                    {"absoluteTolerance", kTolerance},
                                    {           "passed",      false}
    };
    const auto summary = [&] {
        for (unsigned i = 0; i < math.size(); ++i) {
            report["math"][kMath[i]] = math[i];
        }
        for (unsigned i = 0; i < vectors.size(); ++i) {
            report["vectorMath"][kVectors[i]] = vectors[i];
        }
        report["evaluations"]    = evaluations;
        report["channels"]       = 3 * evaluations;
        report["programRows"]    = rows;
        report["maxProgramRows"] = longest;
        report["forks"]          = forks;
        report["maxAbsError"]    = maximum;
        report["seconds"] =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        WriteReport(directory / "graph-fuzz.json", report);
    };

    for (unsigned index = 0; index < count; ++index) {
        /*
         * Anchor both catalogs in alternating order. Separate topology
         * and point streams so changing depth preserves the sample set.
         */
        const unsigned   seed = first + index;
        std::minstd_rand wiring{seed ^ 0x323195adU}, inputs{seed ^ 0x899e8171U};
        for (unsigned i = 0; i < depth; ++i) {
            const bool vector = i < 2 ? ((seed / 2 + i) & 1U) != 0 : wiring() % 3 == 0;
            const auto choice = i < 2 ? seed : wiring();
            const auto op     = std::string_view{
                vector ? kVectors[choice % vectors.size()] : kMath[choice % math.size()]};
            ++(vector ? vectors[choice % vectors.size()] : math[choice % math.size()]);

            /*
             * Comparisons and jumps consume exact dyadic taps. A tiny
             * rounding difference in an earlier transcendental must not
             * put the oracle on the opposite side of a discontinuity.
             */
            const bool fork = wiring() % 4 == 0 || op == "SIGN" || op == "LESS_THAN" ||
                              op == "GREATER_THAN" || op == "COMPARE" || op == "ROUND" ||
                              op == "FLOOR" || op == "CEIL" || op == "TRUNC" || op == "FRACT" ||
                              op == "FRACTION" || op == "MODULO" || op == "FLOORED_MODULO" ||
                              op == "WRAP" || op == "SNAP";
            steps[i] = {op, unsigned(wiring() % 4), vector, fork};
            forks += fork;
        }

        /*
         * The failure record retains the seed even if graph publication
         * fails before a sample can run. Re-evaluate the old response only
         * after the graph has been edited and destroyed.
         */
        nlohmann::json failure;
        try {
            const auto snapshots = Publish(steps);
            for (const auto& key : snapshots) {
                const auto size =
                    key.response_->programs_[Detail::ViewResponse::EMISSION]->Rows().size();
                rows += size;
                longest = std::max(longest, size);
            }
            const auto draw = [&] { return (int(inputs() % 129) - 64) / 64.f; };
            for (unsigned sample = 0; sample < kPoints; ++sample) {
                Detail::ShadingPoint point;
                point.uv_                     = {draw(), draw()};
                point.position_               = {draw(), draw(), draw()};
                const bool             camera = sample % 2 == 0;
                Detail::LightPathState path;
                path.flags_ =
                    camera ? Detail::LightPathState::kCamera : Detail::LightPathState::kDiffuse;
                for (unsigned version = 0; version < snapshots.size(); ++version) {
                    const auto expected = Reference(steps, point, camera, kBias[version]);
                    const auto actual   = snapshots[version].response_->Evaluate(
                        Detail::ViewResponse::EMISSION,
                        {0, 0, 1},
                        {0, 0, 1},
                        true,
                        1.f,
                        path,
                        {},
                        point);
                    ++evaluations;
                    for (unsigned axis = 0; axis < 3; ++axis) {
                        const double error = std::abs(expected[axis] - actual[axis]);
                        if (!std::isfinite(error) || error > kTolerance) {
                            failure = {
                                {  "sample",sample                                            },
                                { "version",                                       version},
                                { "channel",                                          axis},
                                {      "uv",                    {point.uv_.x, point.uv_.y}},
                                {"position",
                                 {point.position_.x, point.position_.y, point.position_.z}},
                                {  "camera",                                        camera},
                                {    "bias",                                kBias[version]},
                                {"expected",          {expected.x, expected.y, expected.z}},
                                {  "actual",                {actual.x, actual.y, actual.z}}
                            };
                            throw std::runtime_error(
                                "RGB mismatch at sample " + std::to_string(sample) + ", axis " +
                                std::to_string(axis) + ", expected " +
                                std::to_string(expected[axis]) + ", actual " +
                                std::to_string(actual[axis]));
                        }
                        maximum = std::max(maximum, error);
                    }
                }
            }
        } catch (const std::exception& error) {
            failure["seed"]   = seed;
            failure["depth"]  = depth;
            failure["reason"] = error.what();
            for (const auto& step : steps) {
                failure["steps"].push_back({
                    {"operation", std::string{step.operation_}},
                    {   "vector",                 step.vector_},
                    {      "tap",                 step.source_},
                    {     "fork",                   step.fork_}
                });
            }
            report["failedSeed"] = seed;
            report["completed"]  = index;
            WriteReport(directory / "graph-fuzz-failure.json", failure);
            summary();
            throw std::runtime_error(
                "Graph fuzz seed " + std::to_string(seed) + ", depth " + std::to_string(depth) +
                ": " + error.what());
        }
    }
    report["completed"] = count;
    report["passed"]    = true;
    summary();
}

}  // namespace XOS::Nerion::Test
