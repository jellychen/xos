/**
 * @file operators.cc
 * @brief Compare native scalar and vector folding against a single Cycles reference frame.
 */

#include "operators.h"
#include "pattern-cases.h"
#include "reference/render.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Generate a finite test point with distinct operands and retain negative results.
 * @param type Scalar or vector math node identifier.
 * @param operation Operator identifier read from the catalog.
 * @return Linear emissive surface independent of scene lighting.
 */
MeshMaterial Operation(std::string_view type, const std::string& operation) {
    ShaderGraph graph;
    const auto  node     = graph.Add(type);
    const auto  emission = graph.Add(NodeKind::EMISSION);
    graph.SetProperty(node, "operation", operation);
    const bool vector = type == "vectorMath";
    if (vector) {
        graph.Set(node, "vector", glm::vec3{0.31f, 0.52f, 0.75f});
        graph.Set(node, "vectorB", glm::vec3{0.82f, 0.4f, 0.17f});
        graph.Set(node, "vectorC", glm::vec3{0.13f, 0.08f, 0.05f});
        graph.Set(node, "scale", 0.7f);
    } else {
        graph.Set(node, "value", 0.35f);
        graph.Set(node, "b", 0.83f);
        graph.Set(node, "c", 0.21f);
    }

    /*
     * Emit an affine remapping so negative outputs survive the host's physical
     * emission clamp. Scalar reductions of vector operations use the Value socket.
     */
    const bool xyz =
        vector && operation != "LENGTH" && operation != "DISTANCE" && operation != "DOT_PRODUCT";
    const auto transform = graph.Add(xyz ? "vectorMath" : "math");
    graph.SetProperty(transform, "operation", "MULTIPLY_ADD");
    if (xyz) {
        graph.Set(transform, "vectorB", glm::vec3{0.2f});
        graph.Set(transform, "vectorC", glm::vec3{1});
        graph.Connect(node, "vector", transform, "vector");
        graph.Connect(transform, "vector", emission, "color");
    } else {
        graph.Set(transform, "b", 0.2f);
        graph.Set(transform, "c", 1.f);
        graph.Connect(node, "value", transform, "value");
        graph.Connect(transform, "value", emission, "color");
    }
    graph.SetSurface(emission);
    return graph.Compile();
}

}

/**
 * @brief Sample the center of each independent emissive tile with an orthographic camera.
 * @param executable Absolute host executable or an empty path to skip external rendering.
 * @param report Optional JSON file receiving every linear RGB comparison.
 * @return False if a completed comparison has any channel outside the strict tolerance.
 * @throws std::exception For a missing operator, unsupported constant or rendering failure.
 */
[[nodiscard]] bool CheckOperators(
    const std::filesystem::path& executable,
    const std::filesystem::path& report) {
    constexpr int kCases = 951, kColumns = 32, kRows = (kCases + kColumns - 1) / kColumns,
                  kStride = 8;
    Scene      scene;
    const auto catalog = nlohmann::json::parse(ShaderGraph::Catalog());
    const auto tile    = std::make_shared<PlaneGeometry>(0.95f, 0.95f);
    std::vector<std::pair<std::string, Color>> expected;
    for (const auto* type : {"math", "vectorMath"}) {
        for (const auto& entry : catalog.at(type).at("properties").at("operation")) {
            const auto& name     = entry.get_ref<const std::string&>();
            const auto  material = Operation(type, name);
            if (!material.Standard() || !material.shader_program_) {
                throw std::runtime_error("Native math failed for " + name);
            }
            const auto mesh  = scene.CreateChild<Mesh>(tile, material);
            const auto index = expected.size();
            mesh->position_.Set(
                float(index % kColumns) + 0.5f, float(kRows) - 0.5f - float(index / kColumns), 0);
            expected.emplace_back(std::string{type} + "." + name, material.Standard()->emissive_);
        }
    }
    /*
     * Evaluate asymmetric channel values. A single gray pair cannot detect hue errors.
     */
    for (const auto& entry : catalog.at("mixColor").at("properties").at("mode")) {
        ShaderGraph graph;
        const auto& mode = entry.get_ref<const std::string&>();
        const auto  op   = graph.Add(
            NodeKind::MIX_COLOR,
            {
                {  "mode",                       mode},
                {"colorA", Color{0.31f, 0.54f, 0.72f}},
                {"colorB", Color{0.33f, 0.19f, 0.44f}},
                {"factor",                      0.37f}
        });
        const auto surface = graph.Add(
            NodeKind::EMISSION,
            {
                {"color", ShaderLink{op, "color"}}
        });
        const auto material = graph.Compile(surface);
        const auto mesh     = scene.CreateChild<Mesh>(tile, material);
        const auto index    = expected.size();
        mesh->position_.Set(
            float(index % kColumns) + 0.5f, float(kRows) - 0.5f - float(index / kColumns), 0);
        expected.emplace_back("mixColor." + mode, material.Standard()->emissive_);
    }
    /*
     * Route a named output through emission. Uniform coordinates remove camera jitter
     * from comparisons of the underlying texture equations and their auxiliary outputs.
     */
    const auto sample = [&](std::string_view                     name,
                            NodeKind                             kind,
                            std::initializer_list<ShaderBinding> args,
                            std::string_view                     socket) {
        ShaderGraph graph;
        const auto  node       = graph.Add(kind, args);
        const auto& inputs     = graph.Get(node).inputs_;
        const auto  coordinate = kind == NodeKind::NORMAL ? "normal" : "vector";
        if (inputs.contains(coordinate)) {
            /*
             * Texture coordinate sockets receive generated coordinates in the host
             * when left unlinked. Author an explicit constant vector in both graphs.
             */
            const auto v      = std::get<glm::vec3>(inputs.at(coordinate));
            const auto source = graph.Add(
                NodeKind::COMBINE,
                {
                    {"x", v.x},
                    {"y", v.y},
                    {"z", v.z}
            });
            graph.Connect(source, "vector", node, coordinate);
        }
        if (kind == NodeKind::COLOR_RAMP) {
            graph.SetRamp(
                node,
                std::array{
                    RampStop{   0, {1, 0, 0, 0.25f}},
                    RampStop{0.4f,  {0, 1, 0, 0.5f}},
                    RampStop{   1,  {0, 0, 1, 0.6f}}
            });
        }
        const auto out = graph.Add(
            NodeKind::EMISSION,
            {
                {"color", ShaderLink{node, std::string{socket}}}
        });
        const auto material = graph.Compile(out);
        const auto mesh     = scene.CreateChild<Mesh>(tile, material);
        const auto index    = expected.size();
        mesh->position_.Set(
            float(index % kColumns) + 0.5f, float(kRows) - 0.5f - float(index / kColumns), 0);
        expected.emplace_back(name, material.Standard()->emissive_);
    };
    constexpr glm::vec3 kPoint{0.137f, 0.357f, 0.29f};
    for (const auto& shape : catalog.at("gradient").at("properties").at("shape")) {
        const auto& key = shape.get_ref<const std::string&>();
        sample(
            "gradient." + key,
            NodeKind::GRADIENT,
            {
                {"vector", kPoint},
                { "shape",    key}
        },
            "value");
    }
    for (const auto& mode : catalog.at("wave").at("properties").at("profile")) {
        const auto& key = mode.get_ref<const std::string&>();
        sample(
            "wave." + key,
            NodeKind::WAVE,
            {
                { "vector",  kPoint},
                {  "shape", "RINGS"},
                {"profile",     key},
                {   "axis",     "Y"},
                {  "scale",     3.f}
        },
            "value");
    }
    sample(
        "magic",
        NodeKind::MAGIC,
        {
            {    "vector", kPoint},
            {     "depth",     10},
            {"distortion",   1.2f}
    },
        "color");
    sample(
        "magic.mask",
        NodeKind::MAGIC,
        {
            {"vector", kPoint},
            { "depth",      3}
    },
        "value");
    sample(
        "brick",
        NodeKind::BRICK,
        {
            {"vector",         kPoint},
            { "scale",            1.f},
            {"colorA", Color{1, 0, 0}},
            {"colorB", Color{0, 0, 1}}
    },
        "color");
    sample(
        "brick.mask",
        NodeKind::BRICK,
        {
            {    "vector", kPoint},
            {     "scale",    1.f},
            {     "joint",  0.15f},
            {"smoothness",   0.7f}
    },
        "value");
    sample(
        "normal",
        NodeKind::NORMAL,
        {
            {"direction", glm::vec3{1, 0, 0}},
            {   "normal",            -kPoint}
    },
        "dot");
    sample(
        "mix",
        NodeKind::MIX,
        {
            {     "a",  0.2f},
            {     "b",  0.7f},
            {"factor", 0.35f}
    },
        "value");
    sample(
        "mix.vector",
        NodeKind::MIX,
        {
            { "vectorA",          kPoint},
            { "vectorB", glm::vec3{0.8f}},
            {  "factor",            0.2f},
            {"dataType",        "VECTOR"}
    },
        "vector");
    sample(
        "mix.color",
        NodeKind::MIX,
        {
            {  "colorA", Color{1, 0, 1}},
            {  "colorB", Color{0, 1, 0}},
            {  "factor",           0.4f},
            {"dataType",         "RGBA"}
    },
        "color");
    /*
     * Legacy Squeeze evaluates a sigmoid in realtime. Its receiving socket
     * retains the authored unlinked default in the path material.
     */
    for (const float argument : {-1.f, 0.f, 0.35f}) {
        ShaderGraph graph;
        const auto  node = graph.Add(
            NodeKind::SQUEEZE,
            {
                { "value", argument},
                { "width",      2.f},
                {"center",      0.f}
        });
        const auto out = graph.Add(
            NodeKind::EMISSION,
            {
                {"color", ShaderLink{node, "value"}}
        });
        graph.Set(out, "color", Color{0.27f, 0.41f, 0.65f});
        const auto material = graph.Compile(out);
        if (!material.ForwardGraph() || material.Standard()->emissive_.r_ != 0.27f) {
            throw std::runtime_error("Legacy path export lost the receiving socket default");
        }
        const float value = material.ForwardGraph()->Standard()->emissive_.r_;
        if (std::abs(value - 0.5f * (std::tanh(argument) + 1)) > 0.00001f) {
            throw std::runtime_error("Incorrect sigmoid");
        }
    }
    sample(
        "ramp",
        NodeKind::COLOR_RAMP,
        {
            {"factor", 0.6f}
    },
        "color");
    sample(
        "ramp.alpha",
        NodeKind::COLOR_RAMP,
        {
            {"factor", 0.6f}
    },
        "alpha");
    sample(
        "range",
        NodeKind::MAP_RANGE,
        {
            {        "value",       0.3f},
            {"interpolation", "SMOOTHER"}
    },
        "value");
    /*
     * Exercise both sides of the thermal approximation bands and the
     * observer interval, including non-grid samples and out-of-range values.
     */
    for (float t :
         {750.f,
          800.f,
          964.99f,
          965.f,
          1167.f,
          1449.f,
          1902.f,
          3315.f,
          6365.f,
          11999.f,
          12000.f,
          15000.f}) {
        sample(
            "blackbody." + std::to_string(t),
            NodeKind::BLACKBODY,
            {
                {"temperature", t}
        },
            "color");
    }
    for (float w :
         {374.f, 379.f, 380.f, 401.3f, 459.1f, 520.f, 587.6f, 661.8f, 727.f, 779.f, 780.f, 800.f}) {
        sample(
            "wavelength." + std::to_string(w),
            NodeKind::WAVELENGTH,
            {
                {"wavelength", w}
        },
            "color");
    }
    for (const auto* socket : {"value", "phase", "intensity"}) {
        sample(
            std::string{
                "gabor.planar."
        } +
                socket,
            NodeKind::GABOR,
            {{"vector", glm::vec3{-0.37f, 0.88f, 0.21f}}, {"frequency", 0.f}, {"anisotropy", 0.f}},
            socket);
        sample(
            std::string{
                "gabor.volume."
        } +
                socket,
            NodeKind::GABOR,
            {{"vector", kPoint},
             {"dimensions", "3D"},
             {"direction", glm::vec3{-1.f, 2.f, 0.4f}},
             {"frequency", 3.3f}},
            socket);
    }
    /*
     * Offset the validation temperatures from the fit samples. The wavelength
     * sweep visits all 81 observer knots including the upper cutoff.
     */
    constexpr std::array kBands{800.f, 965.f, 1167.f, 1449.f, 1902.f, 3315.f, 6365.f, 12000.f};
    for (std::size_t band = 1; band < kBands.size(); ++band) {
        for (int j = 0; j < 32; ++j) {
            const float temperature = std::lerp(kBands[band - 1], kBands[band], (j + 0.5f) / 32.f);
            sample(
                "thermal." + std::to_string(temperature),
                NodeKind::BLACKBODY,
                {
                    {"temperature", temperature}
            },
                "color");
        }
    }
    for (int wavelength = 380; wavelength <= 780; wavelength += 5) {
        sample(
            "observer." + std::to_string(wavelength),
            NodeKind::WAVELENGTH,
            {
                {"wavelength", float(wavelength)}
        },
            "color");
    }
    AddPatternCases([&](const std::string& name, const MeshMaterial& material) {
        /*
         * Every numeric probe must be uniform. An accidental UV bake would
         * hide a constant folding error behind the filtering of an image.
         */
        const auto* surface = material.Standard();
        if (!surface || surface->emissive_map_) {
            throw std::runtime_error("Expected a uniform pattern for " + name);
        }
        const auto index = expected.size();
        const auto mesh  = scene.CreateChild<Mesh>(tile, material);
        mesh->position_.Set(
            float(index % kColumns) + 0.5f, float(kRows) - 0.5f - float(index / kColumns), 0);
        expected.emplace_back(name, surface->emissive_);
    });
    if (expected.size() != kCases || expected.size() > kColumns * kRows) {
        throw std::runtime_error(
            "Unexpected operator inventory " + std::to_string(expected.size()));
    }
    if (executable.empty()) {
        return true;
    }

    /*
     * One sample is exact for a constant emitter inside a tile. The center pixel
     * stays several pixels away from all boundaries for any box-filter jitter.
     */
    Renderer renderer;
    renderer.SetSize(kColumns * kStride, kRows * kStride);
    renderer.SetSampling(1, 0);
    OrthographicCamera camera{0, kColumns, kRows, 0};
    camera.position_.Set(0, 0, 4);
    const auto frame = Detail::RenderCycles(scene, camera, renderer.options_, executable);
    if (!frame) {
        throw std::runtime_error(frame.error_);
    }
    /*
     * Keep exact values in the report. Quantization can hide both small
     * differences and negative values in a visual comparison.
     */
    constexpr float kTolerance  = 0.0001f;
    auto            records     = nlohmann::json::array();
    unsigned        failures    = 0;
    float           maxThermal  = 0.f;
    float           maxObserver = 0.f;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto x              = (i % kColumns) * kStride + kStride / 2;
        const auto y              = (i / kColumns) * kStride + kStride / 2;
        const auto reference      = frame.linear_pixels_[y * kColumns * kStride + x];
        const auto& [name, value] = expected[i];
        const auto error          = std::max(
            {std::abs(reference.r_ - value.r_),
                      std::abs(reference.g_ - value.g_),
                      std::abs(reference.b_ - value.b_)});
        if (name.starts_with("thermal.")) {
            maxThermal = std::max(maxThermal, error);
        } else if (name.starts_with("observer.")) {
            maxObserver = std::max(maxObserver, error);
        }
        if (!report.empty()) {
            records.push_back({
                {     "name",                                       name},
                {  "maximum",                                      error},
                {   "passed",                         error < kTolerance},
                {   "native",             {value.r_, value.g_, value.b_}},
                {"reference", {reference.r_, reference.g_, reference.b_}}
            });
        }
        if (!(error < kTolerance)) {
            ++failures;
            std::cerr << name << " differs from Cycles by " << error << " native RGB " << value.r_
                      << " " << value.g_ << " " << value.b_ << " reference RGB " << reference.r_
                      << " " << reference.g_ << " " << reference.b_ << '\n';
        }
    }
    if (!report.empty()) {
        std::ofstream file(report);
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file << nlohmann::json{
            {"tolerance",                 kTolerance},
            {   "passed", expected.size() - failures},
            {    "cases",         std::move(records)}
        };
        file.close();
    }
    std::cout << "Held-out thermal max " << maxThermal << " observer max " << maxObserver << '\n';
    std::cout << "Shader comparisons passed " << expected.size() - failures << "/"
              << expected.size() << " against Cycles\n";
    return failures == 0;
}
}
