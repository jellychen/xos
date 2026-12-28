/**
 * @file node-audit.cc
 * @brief Evaluate every output using deterministic camera, geometry and material inputs.
 */

#include "node-audit.h"
#include "pattern-cases.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/scene/image-sampler.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/view-response.h"
#include "../../common/json/nlohmann/json.hpp"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <functional>
#include <random>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Number of independently authored points and pixels per test tile edge.
 */
constexpr unsigned kColumns = 16, kTile = 8;

/**
 * @brief Shared incidence cosines for arithmetic and spatial color comparisons.
 */
constexpr std::array kProgramCosines{0.39f, 0.58f, 0.75f, 0.92f};

/**
 * @brief Numeric probes used by the single-node fixtures.
 */
constexpr std::array kPoints{
    glm::vec3{0.125f, 0.375f, 0.625f},
    glm::vec3{ 0.43f,  0.28f,  0.19f},
    glm::vec3{  0.8f,  0.65f,  0.12f}
};

/**
 * @brief Override automatic coordinates and normals with a linked numeric vector.
 * @param graph Owner of all nodes in this fixture.
 * @param node Consumer to test.
 * @param input Input socket.
 * @param p Sample point.
 */
void SetPoint(ShaderGraph& graph, ShaderNodeId node, std::string_view input, glm::vec3 p) {
    const auto vector = graph.Add(
        NodeKind::COMBINE,
        {
            {"x", p.x},
            {"y", p.y},
            {"z", p.z}
    });
    graph.Connect(vector, "vector", node, input);
}

/**
 * @brief Build a nontrivial expression using the socket's declared input types.
 * @param graph Owner of the test nodes.
 * @param node Node under test.
 * @param schema Input types from the compiled node catalog.
 * @param output Output to expose to the camera.
 * @param p Sample coordinate, color and scalar argument.
 * @throws std::logic_error If the catalog no longer describes this fixture.
 */
void SetArguments(
    ShaderGraph&          graph,
    ShaderNodeId          node,
    const nlohmann::json& schema,
    std::string_view      output,
    glm::vec3             p) {
    const auto& name = graph.Get(node).type_;
    const Color tint{p.x, p.y, p.z};
    if (name == "lightFalloff") {
        /*
         * Keep all outputs inside the linear raster target at four scene units.
         * Sample both the exact unsmoothed branch and positive smoothing radii.
         */
        graph.Set(node, "strength", 0.025f + 0.035f * p.x);
        graph.Set(node, "smooth", p.x < 0.2f ? 0.f : 12.f * p.y);
    } else if (name == "iesTexture") {
        static const auto profile = IesProfile::Parse(
            "IESNA:LM-63-2002\nTILT=NONE\n1 -1 1 4 1 1 2 0 0 0\n1 1 45\n0 70 155 180\n0\n9 7 4 "
            "1\n");
        graph.SetIesProfile(node, profile);
        graph.Set(node, "strength", 0.2f + p.x);
        SetPoint(graph, node, "vector", p);
    } else if (name == "environmentTexture") {
        SetPoint(graph, node, "vector", p);
        Image source{
            {2, 2},
            {200, 45, 0, 255, 140, 60, 70, 255, 50, 20, 100, 255, 78, 125, 0, 255}
        };
        graph.SetImage(
            node, std::make_shared<Texture>(std::move(source), TextureColorSpace::LINEAR));
    } else if (name == "radialTiling") {
        /*
         * Include the wrap seam and the short final sector of a nonintegral polygon.
         */
        SetPoint(graph, node, "vector", {p.x - 0.5f, 0.55f - p.y, 0});
        graph.Set(node, "sides", p.x < 0.25f ? 5.f : 6.75f);
        graph.Set(node, "roundness", p.x < 0.25f ? 0.f : p.x);
        graph.SetProperty(node, "normalize", true);
    } else if (name == "voronoi") {
        /*
         * Every output uses an active configuration, including the W-only field
         * and the radius socket that replaces the ordinary distance.
         */
        const bool scalar  = output == "w" && p.x < 0.25f;
        const bool spatial = output == "w" || p.x > 0.6f;
        graph.SetProperty(
            node,
            "dimensions",
            scalar        ? "1D"
            : spatial     ? "4D"
            : p.x < 0.25f ? "2D"
                          : "3D");
        if (!scalar) {
            SetPoint(graph, node, "vector", p);
        }
        if (spatial) {
            graph.Set(node, "w", p.y);
        }
        graph.Set(node, "randomness", 0.83f);
        if (output == "radius") {
            graph.SetProperty(node, "feature", "N_SPHERE_RADIUS");
        } else {
            const bool edge = output == "value" && p.x > 0.6f;
            graph.SetProperty(
                node,
                "feature",
                edge          ? "DISTANCE_TO_EDGE"
                : p.x < 0.25f ? "F1"
                : p.x < 0.6f  ? "F2"
                              : "SMOOTH_F1");
            graph.SetProperty(node, "normalize", true);
            graph.Set(node, "detail", 1.35f);
            if (!edge && !scalar) {
                graph.SetProperty(
                    node,
                    "metric",
                    p.x < 0.25f  ? "MANHATTAN"
                    : p.x < 0.6f ? "CHEBYCHEV"
                                 : "MINKOWSKI");
                if (p.x > 0.6f) {
                    graph.Set(node, "exponent", 1.7f);
                    graph.Set(node, "smoothness", 0.48f);
                }
            }
        }
    } else if (name == "blackbody") {
        graph.Set(node, "temperature", 1000.f + 12500.f * p.x);
    } else if (name == "wavelength") {
        graph.Set(node, "wavelength", 400.f + 300.f * p.x);
    } else if (name == "gabor") {
        SetPoint(graph, node, "vector", p);
        graph.Set(node, "anisotropy", p.z);
        graph.Set(node, "frequency", 1.6f + p.x);
        if (p.x < 0.25f) {
            graph.Set(node, "angle", 0.53f);
        } else {
            graph.SetProperty(node, "dimensions", "3D");
            SetPoint(graph, node, "direction", {p.z, p.x, p.y});
        }
    } else if (name == "layerWeight" || name == "fresnel") {
        /*
         * Use oblique normals even on the front-facing orthographic audit grid.
         * Include a sub-unity index for the total-internal-reflection branch.
         */
        SetPoint(graph, node, "normal", glm::normalize(p));
        if (name == "fresnel") {
            graph.Set(node, "ior", 0.5f + 2.f * p.x);
        } else {
            graph.Set(node, "blend", p.x);
        }
    } else if (name == "image") {
        const auto channel = static_cast<std::uint8_t>(p.x * 255);
        Image      image{
                 {1, 1},
                 {channel, 77, 211, static_cast<std::uint8_t>(255 - channel)}
        };
        graph.SetImage(
            node, std::make_shared<Texture>(std::move(image), TextureColorSpace::LINEAR));
    } else if (name == "normalMap") {
        const auto image = graph.Add(NodeKind::IMAGE);
        Image      sample{
                 {1, 1},
                 {static_cast<std::uint8_t>(p.x * 255), 176, 215, 255}
        };
        graph.SetImage(
            image, std::make_shared<Texture>(std::move(sample), TextureColorSpace::LINEAR));
        graph.Connect(image, "color", node, "color");
        graph.Set(node, "strength", 1.f);
    } else if (name == "tangent") {
        /*
         * Preserve the default radial node once. Compare the active layer
         * and an exact named read without precomputing either direction.
         */
        if (p.x > 0.25f) {
            graph.SetProperty(node, "directionType", std::string{"UV_MAP"});
            if (p.x > 0.6f) {
                graph.SetProperty(node, "uvMap", std::string{"UV0"});
            }
        }
    } else if (name == "vectorDisplacement") {
        /*
         * Test the hidden color socket at its default and with explicitly
         * positive and negative offsets in both fixed frames.
         */
        if (p.x > 0.25f) {
            graph.Set(node, "vector", Color{p.x, p.y, p.z});
            graph.Set(node, "midlevel", 0.375f);
            graph.Set(node, "scale", 1.25f);
            graph.SetProperty(node, "space", std::string{p.x > 0.6f ? "WORLD" : "OBJECT"});
        }
    } else if (name == "displacement") {
        /*
         * Probe the untouched defaults once, then sample both signs and
         * the non-unit world normal through a real Combine XYZ link.
         */
        if (p.x > 0.25f) {
            graph.Set(node, "height", p.x);
            graph.Set(node, "scale", 1.25f);
            SetPoint(graph, node, "normal", p);
            if (p.x > 0.6f) {
                graph.SetProperty(node, "space", std::string{"WORLD"});
            }
        }
    } else if (name == "bump") {
        const auto uv     = graph.Add(NodeKind::UV_MAP);
        const auto height = graph.Add(
            NodeKind::GRADIENT,
            {
                {"vector", ShaderLink{uv, "uv"}}
        });
        graph.Connect(height, "value", node, "height");
        graph.Set(node, "distance", p.x * 0.15f);
    } else if (name == "mixSurface" || name == "addSurface") {
        const auto first = graph.Add(
            NodeKind::DIFFUSE,
            {
                {"color", tint}
        });
        const auto second = graph.Add(
            name == "mixSurface" ? NodeKind::DIFFUSE : NodeKind::EMISSION,
            {
                {"color", Color{0.24f, 0.54f, 0.05f}}
        });
        graph.Connect(first, "surface", node, "first");
        graph.Connect(second, "surface", node, "second");
        if (name == "mixSurface") {
            graph.Set(node, "factor", p.y);
        }
    } else if (name == "number" || name == "color") {
        graph.SetOutput(node, output, name == "number" ? ShaderValue{p.x} : ShaderValue{tint});
    } else if (name == "mix") {
        const bool scalar = output == "value", color = output == "color";
        graph.SetProperty(node, "dataType", scalar ? "FLOAT" : color ? "RGBA" : "VECTOR");
        graph.Set(node, "factor", p.y);
        if (scalar) {
            graph.Set(node, "a", p.x);
            graph.Set(node, "b", p.z);
        } else if (color) {
            graph.Set(node, "colorA", tint);
            graph.Set(node, "colorB", Color{p.z, p.x, p.y});
        } else {
            graph.Set(node, "vectorA", p);
            graph.Set(node, "vectorB", glm::vec3{p.z, p.x, p.y});
        }
    } else if (name == "floatCurve" || name == "colorCurve" || name == "vectorCurve") {
        graph.Set(node, "factor", p.y);
        if (name == "floatCurve") {
            graph.Set(node, "value", p.x);
        } else if (name == "colorCurve") {
            graph.Set(node, "color", tint);
            graph.SetCurve(
                node,
                3,
                std::array{
                    glm::vec2{0, 0.04f},
                    glm::vec2{1, 0.84f}
            });
        } else {
            SetPoint(graph, node, "vector", p);
        }
        const bool vector = name == "vectorCurve";
        for (unsigned i = 0; i < (name == "floatCurve" ? 1u : 3u); ++i) {
            graph.SetCurve(
                node,
                i,
                std::array{
                    glm::vec2{vector ? -1.f : 0.f, vector ? -0.9f : 0.05f},
                    glm::vec2{               0.5f,      0.25f + 0.22f * i},
                    glm::vec2{                  1,                  0.95f}
            });
        }
    } else if (name == "principled") {
        graph.Set(node, "baseColor", tint);
        graph.Set(node, "roughness", p.x);
        graph.Set(node, "metalness", p.y);
    } else if (name == "normal") {
        graph.SetProperty(node, "direction", glm::vec3{p.y, p.z, p.x});
        SetPoint(graph, node, "normal", p);
    } else {
        /*
         * Give all other types finite arguments. Preserve inactive sockets on the
         * host so a future catalog expansion cannot change the selected operation.
         */
        for (const auto& [key, type] : schema.at("inputs").items()) {
            if (key == "normal") {
                continue;
            }
            if (key == "vector") {
                SetPoint(graph, node, key, p);
            } else if (type == "vec3") {
                graph.Set(node, key, key == "axis" ? glm::vec3{0, 1, 0} : glm::vec3{p.z, p.x, p.y});
            } else if (type == "color") {
                graph.Set(node, key, key == "colorB" ? Color{p.z, p.x, p.y} : tint);
            } else if (type == "float") {
                float value = p.x;
                if (key == "b" || key == "green" || key == "y") {
                    value = p.y;
                } else if (key == "c" || key == "blue" || key == "z") {
                    value = p.z;
                } else if (key == "ior" || key == "scale" || key == "gamma") {
                    value = 1.5f;
                } else if (
                    key == "max" || key == "fromMax" || key == "toMax" || key == "strength" ||
                    key == "lacunarity" || key == "width") {
                    value = 1.f;
                } else if (
                    key == "min" || key == "fromMin" || key == "toMin" || key == "distortion" ||
                    key == "rotation" || key == "stretch" || key == "bias") {
                    value = 0;
                } else if (key == "joint") {
                    value = 0.08f;
                } else if (key == "height") {
                    value = 0.5f;
                }
                graph.Set(node, key, value);
            }
        }
        if (name == "vectorMath" && output == "value") {
            graph.SetProperty(node, "operation", "DOT_PRODUCT");
        }
        if (name == "colorRamp") {
            graph.SetRamp(
                node,
                std::array{
                    RampStop{   0,  {0.8f, 0, 0, 0.2f}},
                    RampStop{0.7f,                tint},
                    RampStop{   1, {0, 0, 0.45f, 0.9f}}
            });
        }
    }
}

/**
 * @brief Route numeric outputs into emission and closures directly into the root.
 * @param type Operator identifier.
 * @param schema Socket and property declarations for this operator.
 * @param socket Selected output.
 * @param point Test point in the unit cube.
 * @return Published test material.
 */
MeshMaterial Sample(
    const std::string&    type,
    const nlohmann::json& schema,
    const std::string&    socket,
    glm::vec3             point) {
    ShaderGraph graph;
    graph.SetBakeSize({64, 64});
    if (type == "group") {
        /*
         * Expand two independent instances of the same parameterized graph.
         * The second consumes a named output from the first through a live link.
         */
        auto       layer  = std::make_shared<ShaderGraph>();
        const auto source = layer->Parameter("tint", Color{point.x, point.y, point.z});
        const auto factor = layer->Parameter("amount", point.y);
        const auto blend  = layer->Mix(source, Color{0.15f, 0.9f, 0.3f}, factor);
        layer->Expose("paint", blend);
        layer->SetSurface(layer->EmissionNode(blend));
        const auto first = graph.Group(
            layer,
            {
                {"amount", point.x}
        });
        const auto second = graph.Group(
            layer,
            {
                {"tint", graph.Output(first, "paint")}
        });
        return graph.Compile(second);
    }
    if (type == "output") {
        const auto emit = graph.Add(
            NodeKind::EMISSION,
            {
                {"color", Color{point.x, point.y, point.z}}
        });
        return graph.Compile(emit);
    }
    const auto node = graph.Add(type);
    SetArguments(graph, node, schema, socket, point);
    if (type == "lightFalloff") {
        return graph.Emission({1, 0.625f, 0.25f}, ShaderLink{node, socket});
    }
    if (type == "objectInfo") {
        const ShaderLink value{node, socket};
        if (socket == "color") {
            return graph.Emission(value);
        }
        if (socket == "location") {
            const auto axes = graph.SplitXyz(value);
            return graph.Emission(graph.Rgb(
                graph.Multiply(axes[0], 0.0625f), graph.Multiply(axes[1], -0.015625f), 0.25f));
        }
        const bool index = socket == "objectIndex" || socket == "materialIndex";
        return graph.Emission({1, 0.625f, 0.25f}, index ? graph.Multiply(value, 0.0625f) : value);
    }
    if (type == "wireframe") {
        graph.Set(node, "size", 0.32f * point.x);
        return graph.Emission({1.f, 0.5f, 0.25f}, ShaderLink{node, socket});
    }
    if (type == "coordinates" && socket == "generated") {
        /*
         * The atlas planes carry constant UVs. Test their generated position
         * independently with boundaries on pixel edges so camera jitter cannot
         * bias a ramp comparison. Z is the midpoint of the collapsed dimension.
         */
        const auto  axes = graph.SplitXyz(ShaderLink{node, socket});
        const float edge = point.x < 0.25f ? 0.25f : point.x < 0.75f ? 0.5f : 0.75f;
        return graph.Emission(graph.Rgb(
            graph.Math("LESS_THAN", axes[0], edge),
            graph.Math("GREATER_THAN", axes[1], 1.f - edge),
            axes[2]));
    }
    if (type == "attribute") {
        graph.SetProperty(node, "attributeName", std::string{"Color"});
        const ShaderLink value{node, socket};
        return socket == "alpha" || socket == "factor" ? graph.Emission({1, 0.625f, 0.25f}, value)
                                                       : graph.Emission(value);
    }
    if (type == "vertexColor") {
        const ShaderLink value{node, socket};
        return socket == "alpha" ? graph.Emission({1, 0.625f, 0.25f}, value)
                                 : graph.Emission(value);
    }
    if (type == "geometry") {
        const ShaderLink value{node, socket};
        if (socket == "backfacing" || socket == "pointiness" || socket == "randomPerIsland") {
            return graph.Emission({1, 0.625f, 0.25f}, value);
        }
        const auto axes   = graph.SplitXyz(value);
        const auto gain   = socket == "position" ? 0.01f : 0.4f;
        const auto encode = [&](auto component) {
            return graph.Math("MULTIPLY_ADD", component, gain, 0.5f);
        };
        return graph.Emission(graph.Rgb(encode(axes[0]), encode(axes[1]), encode(axes[2])));
    }
    if (type == "cameraData") {
        const ShaderLink value{node, socket};
        if (socket == "vector") {
            const auto axes = graph.SplitXyz(value);
            return graph.Emission(graph.Rgb(axes[0], graph.Multiply(axes[1], -1.f), axes[2]));
        }
        return graph.Emission({1, 0.625f, 0.25f}, graph.Multiply(value, 0.025f));
    }
    if (type == "lightPath") {
        const float gain = socket == "rayLength" ? 0.0125f : point.x;
        return graph.Emission({1, 0.625f, 0.25f}, graph.Multiply(ShaderLink{node, socket}, gain));
    }
    if (socket == "surface") {
        return graph.Compile(node);
    }
    /*
     * An invertible bias keeps signed and HDR vectors within the framebuffer range.
     * The comparator undoes this transform on both sides before testing any channel.
     */
    if (type == "mapping" || type == "vectorRotate" || type == "vectorTransform" ||
        type == "displacement" || type == "vectorDisplacement" || type == "tangent") {
        const auto transform = graph.Add(NodeKind::VECTOR_MATH);
        graph.SetProperty(transform, "operation", "MULTIPLY_ADD");
        graph.Set(transform, "vectorB", glm::vec3{0.25f});
        graph.Set(transform, "vectorC", glm::vec3{0.5f});
        graph.Connect(node, socket, transform, "vector");
        const auto emit = graph.Add(
            NodeKind::EMISSION,
            {
                {"color", ShaderLink{transform, "vector"}}
        });
        return graph.Compile(emit);
    }
    const bool normal = type == "normalMap" || type == "bump";
    const auto out    = graph.Add(
        normal ? NodeKind::DIFFUSE : NodeKind::EMISSION,
        {
            {normal ? "normal" : "color", ShaderLink{node, socket}}
    });
    if (type == "radialTiling" && (socket == "id" || socket == "rotation")) {
        graph.Set(out, "strength", 0.125f);
    }
    if (type == "blackbody") {
        graph.Set(out, "strength", 0.25f);
    }
    return graph.Compile(out);
}

/**
 * @brief Render a separate scene for each world-only output and insert its actual camera pixels.
 * @param tiles Test records including the atlas location and the authored world parameters.
 * @param backend Explicit raster backend, or AUTOMATIC for path tracing.
 * @param angle Optional runtime library directory for GLES.
 * @param renderer Path renderer configured for this comparison.
 * @param pixels Open seekable array of RGBA values in the target encoding.
 * @param webGpu Use the same Dawn rendering mode as the foreground atlas.
 * @throws std::exception For a failed render, device fallback or incomplete write.
 */
void CaptureBackgrounds(
    const nlohmann::json&        tiles,
    Backend                      backend,
    const std::filesystem::path& angle,
    Renderer&                    renderer,
    std::ofstream&               pixels,
    bool                         webGpu) {
    /*
     * One scene has a single world. A mesh emitter cannot exercise the
     * environment lookup, background visibility or sky binding of a renderer.
     */
#if defined(NXR_RENDER_HAS_DAWN)
    std::unique_ptr<WebGpuRenderer> dawn;
    if (webGpu) {
        dawn = std::make_unique<WebGpuRenderer>(kTile, kTile, 1);
    }
#else
    if (webGpu) {
        throw std::runtime_error("WebGPU background audit requires native Dawn");
    }
#endif
    std::unique_ptr<RealtimeRenderer> raster;
    if (backend != Backend::AUTOMATIC) {
        raster = std::make_unique<RealtimeRenderer>(
            kTile, kTile, IsolatedOptions{.backend_ = backend, .angle_library_directory_ = angle});
    }
    PerspectiveCamera camera = MakePerspectiveCamera(55, 1);
    renderer.SetSize(kTile, kTile);
    Scene world;
    world.SetHighQualityRendering(true);
    world.SetSsaa({.samples_ = 1});
    ShaderGraph graph;
    const auto  root = graph.Add(NodeKind::BACKGROUND);

    /*
     * Reuse the first sky in both inputs of the addition. Rewiring the
     * terminal exercises the same editor across all nine world samples.
     */
    const auto other  = graph.BackgroundNode();
    const auto mix    = graph.MixShader(root, other);
    const auto sum    = graph.AddShader(root, mix);
    const auto split  = graph.MixShader(other, sum, graph.LightPath());
    const auto output = graph.WorldOutput(mix);
    for (const auto& tile : tiles) {
        if (tile.at("node") != "background" && tile.at("node") != "outputWorld") {
            continue;
        }
        const auto p = tile.at("point").get<std::array<float, 3>>();
        graph.Set(root, "color", Color{p[0], p[1], p[2]});
        graph.Set(root, "strength", tile.at("strength").get<float>());
        if (tile.at("node") == "background") {
            world.background_environment_ = graph.CompileEnvironment(root);
        } else {
            graph.Set(other, "color", Color{p[2], p[0], p[1]});
            graph.Set(other, "strength", 0.625f);
            graph.Set(mix, "factor", p[1]);
            const auto variant = tile.value("variant", "");
            const auto shader  = variant == "camera" ? split : variant == "sharedAdd" ? sum : mix;
            graph.Connect(shader, "surface", output, "surface");
            world.SetWorld(graph.CompileWorld(output));
        }
        std::vector<Color> frame;
        if (raster || webGpu) {
            Image image;
#if defined(NXR_RENDER_HAS_DAWN)
            if (dawn) {
                image = dawn->RenderToImage(world, camera);
            } else
#endif
            {
                image = raster->RenderToImage(world, camera);
            }
            if (image.pixels_.size() != kTile * kTile * 4 ||
                (raster && raster->GetBackend() != backend)) {
                throw std::runtime_error("Missing world background or incorrect raster backend");
            }
            frame.reserve(kTile * kTile);
            for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
                const auto* rgba = image.pixels_.data() + i;
                frame.emplace_back(
                    rgba[0] / 255.f, rgba[1] / 255.f, rgba[2] / 255.f, rgba[3] / 255.f);
            }
        } else {
            auto result = renderer.Render(world, camera);
            if (!result || result.backend_ != renderer.options_.backend_ ||
                result.gpu_integration_ != (renderer.options_.backend_ != TraceBackend::CPU) ||
                result.linear_pixels_.size() != kTile * kTile) {
                throw std::runtime_error("World trace failed: " + result.error_);
            }
            frame = std::move(result.linear_pixels_);
        }
        const auto x = tile.at("x").get<unsigned>();
        const auto y = tile.at("y").get<unsigned>();
        for (unsigned j = 0; j < kTile; ++j) {
            const auto offset = (y + j) * kColumns * kTile + x;
            pixels.seekp(offset * sizeof(Color));
            pixels.write(
                reinterpret_cast<const char*>(frame.data() + j * kTile), kTile * sizeof(Color));
        }
    }
}

}

/**
 * @brief Check that only the edited tile changes and the packed fallback restores every pixel.
 * @param renderer Path renderer with the same seed and sampling layout as the original.
 * @param scene Grid including the last editable material.
 * @param camera Fixed grid projection.
 * @param original Initial linear framebuffer and texture route.
 * @param edit Four phases replacing the profile, pool and original snapshot.
 * @param edge Probe width and height.
 * @return Initial number of bindless images and the verified replay count.
 * @throws std::runtime_error For stale views, unrelated edits or a changed device.
 */
static nlohmann::json CheckPhotometryReplay(
    Renderer&                            renderer,
    Scene&                               scene,
    const Camera&                        camera,
    const TraceResult&                   original,
    const std::function<void(unsigned)>& edit,
    unsigned                             edge) {
    const auto& baseline = original.linear_pixels_;
    const auto  width    = kColumns * edge;
    const auto  start    = baseline.size() - edge * width;
    const auto  same     = [](const Color& a, const Color& b) {
        return a.r_ == b.r_ && a.g_ == b.g_ && a.b_ == b.b_ && a.a_ == b.a_;
    };
    const auto capture = [&] {
        auto frame = renderer.Render(scene, camera);
        if (!frame || frame.backend_ != original.backend_ ||
            frame.gpu_integration_ != original.gpu_integration_ ||
            frame.linear_pixels_.size() != baseline.size() ||
            (!renderer.options_.allow_bindless_ && frame.bindless_texture_count_ != 0)) {
            throw std::runtime_error(
                "Invalid photometric replay device or texture mode: " + frame.error_);
        }
        return std::move(frame.linear_pixels_);
    };
    std::vector<Color> prior;
    for (unsigned phase = 0; phase < 4; ++phase) {
        edit(phase);
        auto current = capture();
        bool changed = false;
        for (std::size_t i = 0; i < baseline.size(); ++i) {
            if (same(baseline[i], current[i])) {
                continue;
            }
            if (phase == 3 || i < start || i % width < width - edge) {
                throw std::runtime_error("IES edit changed a retained snapshot");
            }
            changed = true;
        }
        if ((phase < 3 && !changed) || (phase == 1 && std::ranges::equal(prior, current, same)) ||
            (phase == 2 && !std::ranges::equal(prior, current, same))) {
            throw std::runtime_error("IES profile or node pool replay failed");
        }
        prior = std::move(current);
    }
    const auto mode                   = renderer.options_.allow_bindless_;
    renderer.options_.allow_bindless_ = false;
    const auto packed                 = capture();
    renderer.options_.allow_bindless_ = mode;
    if (!std::ranges::equal(baseline, packed, same)) {
        throw std::runtime_error("Packed IES texture changed the path result");
    }
    return {
        {"bindlessImages", original.bindless_texture_count_},
        {         "edits",                                4},
        {   "packedMatch",                             true}
    };
}

/**
 * @brief Capture the original graph and native pixels on the same camera grid.
 * @param scene Complete grid of probe meshes.
 * @param tiles Row and column metadata for each sample.
 * @param directory Output directory.
 * @param backend Device for forward draws or automatic for trace jobs.
 * @param angle Optional ANGLE directory.
 * @param bounces Indirect depth in a path audit.
 * @param tracer Required trace backend.
 * @param worlds Replace the background-only probes with separate renders.
 * @param webGpu Use a native WebGPU forward target for the program atlas.
 * @param lens Optional perspective camera borrowed for this capture.
 * @param edit Optional four-frame edit cycle ending with the original graph.
 * @param tileSize Width and height of one square probe in framebuffer pixels.
 * @param pathSamples Override the trace sample count, or zero for the original grid settings.
 * @param suns Optional visible lights borrowed from this scene for per-light trace controls.
 */
static void WriteAuditFrames(
    Scene&                               scene,
    const nlohmann::json&                tiles,
    const std::filesystem::path&         directory,
    Backend                              backend,
    const std::filesystem::path&         angle,
    int                                  bounces,
    TraceBackend                         tracer,
    bool                                 worlds,
    bool                                 webGpu      = false,
    const Camera*                        lens        = nullptr,
    const std::function<void(unsigned)>& edit        = {},
    unsigned                             tileSize    = kTile,
    unsigned                             pathSamples = 0,
    std::span<DirectionalLight* const>   suns        = {}) {
    const auto         rows = (tiles.size() + kColumns - 1) / kColumns;
    OrthographicCamera grid{0, float(kColumns), 0, -float(rows)};
    if (!tiles.empty() &&
        (tiles[0]["node"] == "vectorTransform" || tiles[0]["node"] == "displacement" ||
         tiles[0]["node"] == "vectorDisplacement" || tiles[0]["node"] == "tangent")) {
        /*
         * A camera on the world X axis makes axis swaps and the sign of
         * camera depth observable independently of object translation.
         */
        grid.position_.Set(4, 0, 0);
        grid.LookAt(0, 0, 0);
    } else {
        grid.position_.Set(0, 0, 4);
    }
    const Camera& camera = lens ? *lens : static_cast<const Camera&>(grid);
    Renderer      renderer;
    renderer.SetSize(tileSize * kColumns, static_cast<int>(rows * tileSize));
    const bool     realtime = webGpu || backend != Backend::AUTOMATIC;
    nlohmann::json timings;
    nlohmann::json traceReplay;
    renderer.options_.backend_ = tracer;

    /*
     * Light Path exposes within-pixel travel variation on the inclined
     * planes. Integrate the same box filter in both path renderers with
     * the tabulated camera sequence and the original fixed sample budgets.
     * Camera direction changes most quickly on the row closest to the eye,
     * where one sample can span a measurable portion of a unit vector.
     */
    const bool cameraGrid = !tiles.empty() && tiles[0]["node"] == "cameraData";
    const bool geometryGrid =
        !tiles.empty() && (tiles[0]["node"] == "geometry" || tiles[0]["node"] == "meshAttributes" ||
                           tiles[0]["node"] == "colorLayers" || tiles[0]["node"] == "tangent" ||
                           tiles[0]["node"] == "attribute" || tiles[0]["node"] == "wireframe");
    renderer.SetSampling(
        realtime                       ? 1
        : pathSamples                  ? pathSamples
        : worlds                       ? 8
        : (cameraGrid || geometryGrid) ? 1024
                                       : 128,
        bounces);
    const bool compareSampling =
        !realtime && !tiles.empty() && tiles[0]["node"] == "meshAttributes";
    auto snapshot = Detail::CaptureTraceScene(scene, camera, renderer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(directory, snapshot, renderer.options_, nullptr, 1.f, &scene);
    std::ofstream pixels;
    pixels.exceptions(std::ios::failbit | std::ios::badbit);
    pixels.open(directory / "native.bin", std::ios::binary);
    if (realtime) {
        scene.SetHighQualityRendering(true);
        scene.SetSsaa({.samples_ = 1});
        /*
         * Separate first draw compilation from steady frames. Every iteration
         * includes submission and synchronous readback of the complete atlas.
         */
        const auto capture = [&](auto& target) {
            using Clock         = std::chrono::steady_clock;
            const auto prebuilt = target.ForwardPipelineBuildCount();
            const auto first    = Clock::now();
            auto       image    = target.RenderToImage(scene, camera);
            const auto end      = Clock::now();
            if (image.pixels_.size() != rows * tileSize * kColumns * tileSize * 4) {
                throw std::runtime_error("Unexpected audit framebuffer size");
            }
            if (!worlds) {
                const auto                  builds  = target.ForwardPipelineBuildCount();
                constexpr unsigned          kFrames = 60;
                std::array<Image, 3>        controls;
                std::array<double, kFrames> samples{};
                const auto                  begin = Clock::now();
                for (unsigned frame = 0; frame < kFrames; ++frame) {
                    const auto     start = Clock::now();
                    const unsigned phase = frame % 4;
                    if (edit) {
                        edit(phase);
                    }
                    auto sample = target.RenderToImage(scene, camera);
                    if (edit && phase < controls.size()) {
                        /*
                         * The first two phases edit a coefficient. The third
                         * replaces the pool with an equivalent graph. The last
                         * phase restores the original graph.
                         */
                        if (frame < controls.size()) {
                            if (sample.pixels_ == image.pixels_ ||
                                (phase == 1 && sample.pixels_ == controls[0].pixels_) ||
                                (phase == 2 && sample.pixels_ != controls[1].pixels_)) {
                                throw std::runtime_error(
                                    "Material edit lost or altered its coefficient");
                            }
                            controls[phase] = std::move(sample);
                        } else if (sample.pixels_ != controls[phase].pixels_) {
                            throw std::runtime_error(
                                "Unstable material edit after graph replacement");
                        }
                    } else if (sample.pixels_ != image.pixels_) {
                        throw std::runtime_error("Unstable program atlas after warmup");
                    }
                    samples[frame] =
                        std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                }
                const auto elapsed = std::chrono::duration<double>(Clock::now() - begin).count();
                timings            = {
                    {"firstMs", std::chrono::duration<double, std::milli>(end - first).count()},
                    {"frames", kFrames},
                    {"fps", kFrames / elapsed},
                    {"prebuilt", prebuilt},
                    {"builds", builds - prebuilt},
                    {"rebuilds", target.ForwardPipelineBuildCount() - builds}
                };
                /*
                 * The group atlas exercises three Metal layouts: fixed material,
                 * interpreted camera/facing expressions and the closure table.
                 * Other backends use a single shared draw pipeline.
                 */
                if (edit) {
                    std::ranges::sort(samples);
                    timings["p95Ms"]      = samples[56];
                    timings["editFrames"] = kFrames;
                    timings["poolSwaps"]  = kFrames / 4;
                }
                unsigned expected = 1;
                if (tiles[0]["node"] == "refraction" || tiles[0]["node"] == "glass" ||
                    tiles[0]["node"] == "glassMix" || tiles[0]["node"] == "transmissionWidth") {
                    /*
                     * Transmissive geometry requires a background pass plus
                     * a shaded pass. Metal specializes the independent maps,
                     * view expressions, fixed and layered surface records.
                     * GLES uses one transmissive program for the entire grid,
                     * including groups with zero transmission on the parent.
                     */
                    if (backend == Backend::METAL) {
                        /*
                         * Both passes share the interpreter across single
                         * lobes and use a separate layout for closure tables.
                         */
                        expected = tiles[0]["node"] == "glassMix" ? 2 : 4;
                    } else if (backend == Backend::VULKAN) {
                        expected = 2;
                    }
                } else if (
                    backend == Backend::VULKAN &&
                    (tiles[0]["node"] == "colorLayers" || tiles[0]["node"] == "attribute")) {
                    /*
                     * Vulkan binds two vertex input descriptions here,
                     * with and without a physical color stream.
                     */
                    expected = 2;
                } else if (backend == Backend::METAL) {
                    if (tiles[0]["node"] == "roughness") {
                        /*
                         * The two widths share a register program, so a
                         * separate packed-map plus signal state is unnecessary.
                         */
                        expected = 4;
                    } else if (tiles[0]["node"] == "group") {
                        expected = 3;
                    } else if (
                        tiles[0]["node"] == "translucent" || tiles[0]["node"] == "toon" ||
                        tiles[0]["node"] == "sheen" || tiles[0]["node"] == "metallic" ||
                        tiles[0]["node"] == "holdout" || cameraGrid ||
                        tiles[0]["node"] == "geometry") {
                        expected = 2;
                    }
                }
                if constexpr (requires { target.ShadowPassCount(); }) {
                    /*
                     * Both rigid tilted grids should need exactly one depth
                     * pass across the initial frame and all subsequent reads.
                     */
                    if (tiles[0]["node"] == "toon") {
                        const auto depth       = target.ShadowPassCount();
                        timings["depthPasses"] = depth;
                        if (depth != static_cast<unsigned>(tiles[0]["tilted"].get<bool>())) {
                            throw std::runtime_error("Unexpected Toon shadow atlas writes");
                        }
                    }
                }
                /*
                 * Closed volumes use the fixed unlit multiply state. Only
                 * WebGPU counts that state among forward shader pipelines.
                 */
                if (tiles[0]["node"] == "volumeAbsorption") {
                    expected = 0;
                }
                const bool extraPass =
                    tiles[0]["node"] == "holdout" || tiles[0]["node"] == "volumeAbsorption";
                const bool shared = webGpu ? prebuilt == 1 && builds == (extraPass ? 2u : 1u)
                                           : builds == prebuilt + expected;
                if (!shared || target.ForwardPipelineBuildCount() != builds) {
                    throw std::runtime_error(
                        "Unexpected number of graph pipelines, got " +
                        std::to_string(builds - prebuilt) + " new and " +
                        std::to_string(target.ForwardPipelineBuildCount() - builds) + " rebuilds");
                }
            }
            return image;
        };

        const auto writePixels = [](std::ofstream& output, const Image& image) {
            std::vector<float> values;
            values.reserve(image.pixels_.size());
            for (auto byte : image.pixels_) {
                values.push_back(byte / 255.f);
            }
            output.write(
                reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
        };
        Image image;
        if (webGpu) {
#if defined(NXR_RENDER_HAS_DAWN)
            WebGpuRenderer target{int(tileSize * kColumns), int(rows * tileSize), 1};
            image = capture(target);
            if (!worlds) {
                /*
                 * Preserve the public sRGB output and capture a second frame
                 * with the transfer used by the other raster devices. Only
                 * the transfer may change. The original timed pass excludes
                 * these readbacks and the presentation restore.
                 */
                const auto builds = target.ForwardPipelineBuildCount();
                target.UseLinearOutput();
                const auto linear = target.RenderToImage(scene, camera);
                target.UseDisplayOutput();
                if (linear.pixels_.size() != image.pixels_.size() ||
                    target.RenderToImage(scene, camera).pixels_ != image.pixels_ ||
                    target.ForwardPipelineBuildCount() != builds) {
                    throw std::runtime_error("Output transfer invalidated the WebGPU atlas");
                }
                std::ofstream control;
                control.exceptions(std::ios::failbit | std::ios::badbit);
                control.open(directory / "linear.bin", std::ios::binary);
                writePixels(control, linear);
                control.close();
            }
#else
            throw std::runtime_error("WebGPU program audit requires native Dawn");
#endif
        } else {
            RealtimeRenderer raster{
                int(tileSize * kColumns),
                int(rows * tileSize),
                {.backend_ = backend, .angle_library_directory_ = angle}
            };
            if (raster.GetBackend() != backend) {
                throw std::runtime_error("Unexpected audit device");
            }
            image = capture(raster);
        }
        writePixels(pixels, image);
    } else {
        const auto capture = [&](std::ofstream& output) {
            const auto frame = renderer.Render(scene, camera);
            if (!frame) {
                throw std::runtime_error(frame.error_);
            }
            if (frame.backend_ != tracer ||
                frame.gpu_integration_ != (tracer != TraceBackend::CPU) ||
                frame.linear_pixels_.size() != rows * tileSize * kColumns * tileSize) {
                throw std::runtime_error("Unexpected trace audit framebuffer or device");
            }
            if (edit && !tiles.empty() && tiles[0]["node"] == "iesDirection") {
                traceReplay = CheckPhotometryReplay(renderer, scene, camera, frame, edit, tileSize);
            }
            output.write(
                reinterpret_cast<const char*>(frame.linear_pixels_.data()),
                frame.linear_pixels_.size() * sizeof(Color));
        };
        capture(pixels);
        /*
         * Isolate the same light in both integrators. Keep the original
         * frame and the camera sequence, restoring the scene on every exit.
         */
        for (std::size_t i = 0; i < suns.size(); ++i) {
            std::ofstream control;
            control.exceptions(std::ios::failbit | std::ios::badbit);
            control.open(
                directory / ("native-sun-" + std::to_string(i) + ".bin"), std::ios::binary);
            for (auto* sun : suns) {
                sun->visible_ = sun == suns[i];
            }
            try {
                capture(control);
            } catch (...) {
                for (auto* sun : suns) {
                    sun->visible_ = true;
                }
                throw;
            }
            for (auto* sun : suns) {
                sun->visible_ = true;
            }
            control.close();
        }
        if (compareSampling) {
            /*
             * Reuse the geometry, graph, seed, sample budget and backend.
             * Keep the alternative sequence out of the primary pass count.
             */
            renderer.options_.camera_sampling_ = CameraSampling::PROCEDURAL_SOBOL;
            std::ofstream control;
            control.exceptions(std::ios::failbit | std::ios::badbit);
            control.open(directory / "procedural.bin", std::ios::binary);
            capture(control);
            control.close();
        }
    }
    if (worlds) {
        CaptureBackgrounds(tiles, backend, angle, renderer, pixels, webGpu);
    }
    pixels.close();
    std::ofstream inventory;
    inventory.exceptions(std::ios::failbit | std::ios::badbit);
    inventory.open(directory / (worlds ? "audit.json" : "programs.json"));
    nlohmann::json record{
        {"tileSize", tileSize},
        {   "tiles",    tiles}
    };
    if (compareSampling) {
        record["proceduralControl"] = true;
    }
    if (!traceReplay.is_null()) {
        record["traceReplay"] = std::move(traceReplay);
    }
    if (!realtime && !suns.empty()) {
        record["isolatedSuns"] = suns.size();
    }
    if (!timings.is_null()) {
        record["forward"] = timings;
    }
    if (realtime) {
        record["encoding"] = webGpu ? "sRGB" : "linear";
        if (webGpu && !worlds) {
            record["linearReadback"] = true;
        }
    }
    inventory << record;
}

/**
 * @brief Generate connected programs with a shared branch and reproducible random wiring.
 * @param graph Owner of every generated socket.
 * @param seed Identifier of a specific node arrangement.
 * @param cosine Incident view cosine recorded with the probe.
 * @return A terminal color mix driven by the generated expression.
 */
static MeshMaterial ProgramProbe(ShaderGraph& graph, unsigned seed, float cosine) {
    constexpr std::array kOps{
        "ADD",
        "SUBTRACT",
        "MULTIPLY",
        "DIVIDE",
        "MINIMUM",
        "MAXIMUM",
        "ABSOLUTE",
        "SQRT",
        "LESS_THAN",
        "GREATER_THAN"};
    std::minstd_rand random{seed + 121};
    const auto       facing   = graph.Facing(0.22f + 0.49f * cosine);
    const auto       boundary = graph.Fresnel(1.07f + float(seed) / 16.f);
    const auto       shared   = graph.Sum(facing, boundary);
    auto             value    = graph.Multiply(shared, shared);
    for (unsigned index = 0; index < 5; ++index) {
        const unsigned    op     = index == 0 ? seed % kOps.size() : random() % kOps.size();
        const float       factor = 0.13f + float(random() % 600) * 0.001f;
        const ShaderInput other  = random() % 2 ? ShaderInput{shared} : ShaderInput{factor};
        if (op == 6 || op == 7) {
            value = graph.Math(kOps[op], value);
        } else if (random() % 2) {
            value = graph.Math(kOps[op], value, other);
        } else {
            value = graph.Math(kOps[op], other, value);
        }
        if (random() % 4 == 0) {
            graph.SetProperty(value.first, "saturate", true);
        }
    }
    const auto weight = graph.Sum(graph.Multiply(value, 0.36f), graph.Multiply(facing, 0.24f));
    return graph.Emission(graph.Mix({0.08f, 0.14f, 0.62f}, {0.95f, 0.57f, 0.18f}, weight));
}

/**
 * @brief Compose scalar and vector operations with a reproducible, shared shading subgraph.
 * @param graph Empty pool that owns the generated material.
 * @param seed Topology identifier independent of the test camera.
 * @param matte Optional holdout weight for the animated composition test.
 * @param pair Optional tile metadata. Null preserves the original random program sequence.
 * @return Emissive surface with separate scalar, vector and joint output channels.
 * @throws std::runtime_error On an unsupported connection or exhausted program capacity.
 */
static MeshMaterial
ComposeRandomProgram(ShaderGraph& graph, unsigned seed, float matte, nlohmann::json* pair) {
    static const auto kCatalog = nlohmann::json::parse(ShaderGraph::Catalog());
    static const auto kMath =
        kCatalog.at("math").at("properties").at("operation").get<std::vector<std::string>>();
    static const auto kVectors =
        kCatalog.at("vectorMath").at("properties").at("operation").get<std::vector<std::string>>();
    if (pair && (kMath.size() != 41 || kVectors.size() != 30)) {
        throw std::logic_error("Update the pair schedule when the operation catalog changes");
    }

    std::minstd_rand rng{seed + 1709};
    const auto       draw   = [&] { return float(1 + rng() % 30) / 32.f; };
    const auto       facing = graph.Facing(0.1f + 0.8f * draw());
    const auto       rim    = graph.Fresnel(1.1f + draw());
    const auto       ray    = graph.Multiply(graph.LightPath(), draw());

    /*
     * Pair probes share an interpolated UV and the X or Z component of the
     * tilted normal. Keep legacy random draws and their consumption order intact.
     */
    const auto source    = (pair || seed % 2) ? graph.SplitXyz(graph.Uv())[rng() % 2] : rim;
    const auto direction = pair ? graph.SplitXyz(graph.Geometry().normal_)[2 * (seed % 2)] : facing;
    const auto shared = graph.Math("MULTIPLY_ADD", source, 0.41f, graph.Multiply(direction, 0.37f));
    const std::array signals{shared, facing, rim, ray};
    const auto       pick    = [&] { return signals[rng() % signals.size()]; };
    const auto       bounded = [&](const ShaderLink& signal) {
        return graph.Math("MULTIPLY_ADD", graph.Math("TANH", signal), 0.39f, 0.47f);
    };

    /*
     * Anchor one operation from each catalog before drawing the remaining
     * links. This guarantees coverage even when a random draw repeats.
     * Switching direction every two seeds lets the first 128 programs
     * exercise all 41 and 30 operations in both connection orders.
     */
    const auto& first   = kMath[seed % kMath.size()];
    const auto& op      = kVectors[(pair ? seed : seed * 17 + 5) % kVectors.size()];
    const bool  reverse = pair && (seed / 2) % 2;
    if (pair) {
        (*pair)["seed"]       = seed;
        (*pair)["math"]       = first;
        (*pair)["vectorMath"] = op;
        (*pair)["order"]      = reverse ? "vectorMath-math" : "math-vectorMath";
    }

    /*
     * The forward order feeds the scalar into vector X. Cross product X
     * ignores that lane, so observe Y instead. In reverse order, take the
     * bounded vector result as the first input of the selected scalar operation.
     * Both anchors also reach independent color channels before the random tail.
     */
    const auto right  = graph.Math("MULTIPLY_ADD", pick(), 0.29f, 0.43f);
    auto       scalar = reverse ? shared : bounded(graph.Math(first, shared, right, 0.23f));
    const auto second = pick();
    const auto v      = graph.Xyz(scalar, second, reverse ? source : shared);
    const auto w      = graph.Xyz(right, graph.Sum(0.25f, ray), graph.Sum(0.12f, rim));
    const auto result = graph.VectorMath(
        op,
        v,
        op == "SCALE" ? right : w,
        op == "REFRACT" ? scalar : graph.Xyz(ray, 0.125f, facing));
    const auto component =
        result.second == "value"
            ? result
            : graph.SplitXyz(
                  result)[pair && !reverse ? unsigned(op == "CROSS_PRODUCT") : rng() % 3];
    const auto channel = bounded(component);
    if (reverse) {
        scalar = bounded(graph.Math(first, channel, right, 0.23f));
    }

    /*
     * Branches deliberately share registers across scalar conversions.
     * Draw operands in separate statements so the seed is portable across
     * compilers with different argument evaluation orders.
     */
    auto value = graph.Sum(channel, scalar);
    for (unsigned i = 0; i < 3; ++i) {
        const auto& next  = kMath[rng() % kMath.size()];
        const auto  b     = pick();
        const auto  third = draw();
        const auto  left  = graph.Math("MULTIPLY_ADD", value, 0.42f, 0.16f);
        value             = bounded(graph.Math(next, left, b, third));
    }
    const auto rgb    = graph.Rgb(scalar, channel, value);
    const auto other  = graph.Rgb(shared, ray, right);
    const auto factor = graph.Math("MULTIPLY_ADD", pick(), 0.27f, 0.08f);
    try {
        const auto color = graph.Mix(rgb, other, factor);
        if (matte > 0) {
            const auto glow = graph.EmissionNode(color);
            const auto mask = graph.Multiply(graph.LightPath(), matte);
            return graph.Compile(graph.MixShader(glow, graph.HoldoutNode(), mask));
        }
        return graph.Emission(color);
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "Random graph " + std::to_string(seed) + " (" + first + ", " + op +
            "): " + error.what());
    }
}

/**
 * @brief Reproduce the original random atlas and live replay sequence.
 * @param graph Empty pool to own the graph.
 * @param seed Stable topology identifier shared by the two callers.
 * @param matte Optional holdout weight for the animated composition test.
 * @return Emissive surface or its holdout mixture.
 * @throws std::runtime_error On an unsupported generated program.
 */
MeshMaterial RandomProgram(ShaderGraph& graph, unsigned seed, float matte) {
    return ComposeRandomProgram(graph, seed, matte, nullptr);
}

/**
 * @brief Choose one handle per control point for a reproducible curve comparison.
 * @param seed Stable graph selector cycling through domains and handle profiles.
 * @param channel Scalar, XYZ, RGB or combined channel index.
 * @return Five handles in the same order as the control points.
 */
[[nodiscard]] static std::array<CurveHandle, 5> MakeCurveHandles(
    unsigned seed,
    unsigned channel) noexcept {
    /*
     * Nine consecutive seeds cover all three curve types and all three domains.
     * Rotate mixed handles so each position also exercises the linear case.
     */
    constexpr std::array kTypes{CurveHandle::VECTOR, CurveHandle::AUTO, CurveHandle::AUTO_CLAMPED};
    const unsigned       profile = seed / 9 % 3;
    std::array<CurveHandle, 5> handles{};
    if (profile < 2) {
        handles.fill(profile == 0 ? CurveHandle::AUTO : CurveHandle::AUTO_CLAMPED);
    } else if (channel == 1 && seed / 27 % 2) {
        /*
         * A fully linear lane beside mixed lanes must survive omission of
         * its default handles from the exported graph.
         */
        handles.fill(CurveHandle::VECTOR);
    } else {
        for (std::size_t i = 0; i < handles.size(); ++i) {
            handles[i] = kTypes[(i + channel + seed / 3) % kTypes.size()];
        }
    }
    return handles;
}

/**
 * @brief Exercise bends between samples in both per-channel and shared curve tables.
 * @param graph Pool owning the curve node.
 * @param node Editable curve in the pool.
 * @param seed Stable selector for domain width, channel positions and bend direction.
 * @param kind Scalar, vector or RGB curve determining the active channels.
 * @param fixture Select linear or per-knot handles for the same shifted controls.
 * @throws std::invalid_argument If a channel or knot is rejected by the graph.
 */
static void SetOffGridCurves(
    ShaderGraph& graph,
    ShaderNodeId node,
    unsigned     seed,
    NodeKind     kind,
    CurveFixture fixture) {
    /*
     * For each node type, alternate an interior interval with one-sided and
     * two-sided extensions of its default domain. A narrow interval exercises
     * both tails even when the incoming gradient stays within [0, 1].
     */
    constexpr std::array kUpper{0.674f, 0.811f, 1.153f};
    const unsigned       profile = seed / 3 % kUpper.size();
    const float          minimum = kind == NodeKind::VECTOR_CURVE ? -1.f : 0.f;
    const float          lower = profile == 0 ? 0.091f : minimum - (profile == 1 ? 0.173f : 0.239f);
    const float          upper = kUpper[profile];
    const unsigned       channels = kind == NodeKind::FLOAT_CURVE    ? 1u
                                    : kind == NodeKind::VECTOR_CURVE ? 3u
                                                                     : 4u;

    /*
     * Shift neighboring channels independently so a shared table must resample
     * each one. All three interior knots miss the 256-step grids in both domains.
     */
    for (unsigned channel = 0; channel < channels; ++channel) {
        const unsigned variant = (channel + seed / 9) % 4;
        const float    shift   = 0.011f * float(variant);
        /*
         * The second pass through the handle profiles introduces a local
         * peak and trough, preserving the straight-line control workload.
         */
        const bool  extrema = fixture == CurveFixture::HANDLES && seed >= 27;
        const float bend =
            extrema ? (variant % 2 ? 0.174f : 0.154f) : 0.386f + (variant % 2 ? 0.089f : -0.089f);
        std::array points{
            glm::vec2{  lower, 0.9f * lower + 0.05f},
            glm::vec2{ 0.204f,               0.254f},
            glm::vec2{0.3744f,                 bend},
            glm::vec2{0.5426f,               0.547f},
            glm::vec2{  upper, 0.9f * upper + 0.05f}
        };

        /*
         * The combined RGB transfer can drive a bright channel past its last
         * knot before the individual correction runs.
         */
        for (auto& point : points) {
            point += glm::vec2{shift};
            if (channel == 3) {
                point.y = 1.19f * point.y + 0.013f;
            }
        }
        if (fixture == CurveFixture::HANDLES) {
            const auto handles = MakeCurveHandles(seed, channel);
            graph.SetCurve(node, channel, points, handles);
        } else {
            graph.SetCurve(node, channel, points);
        }
    }

    /*
     * Consecutive triples contain one graph per node type. Flipping the tails
     * every triple crosses both extension modes with each nine-triple cycle.
     */
    if (fixture == CurveFixture::HANDLES && seed / 3 % 2) {
        graph.SetCurveExtension(node, CurveExtension::HORIZONTAL);
    }
}

/**
 * @brief Attach a correction with either aligned or off-grid control points.
 * @param graph Pool retaining the new mappings.
 * @param seed Select a vector, scalar or RGB domain and a partial correction strength.
 * @param kind Curve node matching the input domain.
 * @param source Connected field to remap.
 * @param fixture Select the knots, handles and tail behavior for this graph.
 * @return Corrected output in the same domain.
 * @throws std::invalid_argument For an unsupported curve socket or control point.
 */
static ShaderLink ToneCurve(
    ShaderGraph&      graph,
    unsigned          seed,
    NodeKind          kind,
    const ShaderLink& source,
    CurveFixture      fixture) {
    /*
     * The same signed vector, scalar or color channel passes through
     * both branches of the curve as the surface moves under the camera.
     */
    const bool scalar = kind == NodeKind::FLOAT_CURVE;
    const bool vector = kind == NodeKind::VECTOR_CURVE;
    const auto socket = scalar ? "value" : vector ? "vector" : "color";
    const auto amount = 0.375f + 0.1875f * float(seed % 4);
    const auto node   = graph.Add(
        kind,
        {
            {  socket, source},
            {"factor", amount}
    });

    /*
     * Keep the original aligned control points unchanged for the live replay.
     */
    if (fixture != CurveFixture::ALIGNED) {
        SetOffGridCurves(graph, node, seed, kind, fixture);
        return graph.Output(node, socket);
    }
    for (unsigned channel = 0; channel < (scalar ? 1u : 3u); ++channel) {
        const float bend = 0.3125f + 0.15625f * float((channel + seed / 3) % 3);
        graph.SetCurve(
            node,
            channel,
            std::array{
                glm::vec2{vector ? -1.f : 0.f, vector ? -0.9375f : 0.03125f},
                glm::vec2{               0.5f,                         bend},
                glm::vec2{                1.f,                     0.96875f}
        });
    }

    /*
     * A shared RGB transfer precedes the individual channel corrections.
     * Its affine range keeps the individual knees on the original grid.
     */
    if (kind == NodeKind::COLOR_CURVE) {
        graph.SetCurve(
            node,
            3,
            std::array{
                glm::vec2{0, 0.0625f},
                glm::vec2{1, 0.9375f}
        });
    }
    return graph.Output(node, socket);
}

/**
 * @brief Project a shared UV field through a view-dependent coordinate chain.
 * @param graph Owner of all coordinate and gradient nodes.
 * @param seed Selector for mapping, rotation, profile and curve placement.
 * @param uv Separated channels of the active UV map.
 * @param fixture Select the curve configuration for the vector and scalar paths.
 * @return Gradient factor, including any scalar-domain adjustment.
 * @throws std::invalid_argument For an incompatible generated socket.
 */
static ShaderLink ColorField(
    ShaderGraph&                     graph,
    unsigned                         seed,
    const std::array<ShaderLink, 3>& uv,
    CurveFixture                     fixture) {
    /*
     * Use coprime cycles for the transform, rotation and gradient catalogs.
     * Both rotation directions occur even in the 60 measured replay frames.
     */
    constexpr std::array kTransforms{"POINT", "TEXTURE", "VECTOR", "NORMAL"};
    constexpr std::array kTurns{"AXIS_ANGLE", "X_AXIS", "Y_AXIS", "Z_AXIS", "EULER_XYZ"};
    constexpr std::array kShapes{
        "LINEAR", "QUADRATIC", "EASING", "DIAGONAL", "RADIAL", "SPHERICAL", "QUADRATIC_SPHERE"};
    const auto mode = seed % kTurns.size();

    /*
     * The surface normal moves both the origin and rotation. Keep UVs in
     * the positive quadrant to avoid crossing the radial gradient seam.
     */
    const auto normal = graph.Add(
        NodeKind::NORMAL,
        {
            {   "normal",       graph.Geometry().normal_},
            {"direction", glm::vec3{0.125f, -0.25f, 1.f}}
    });
    const auto dot    = graph.Output(normal, "dot");
    const auto offset = graph.Math("MULTIPLY_ADD", dot, 0.125f, 0.09375f);
    const auto x      = graph.Math("MULTIPLY_ADD", uv[0], 0.4375f, offset);
    const auto y      = graph.Math("MULTIPLY_ADD", uv[1], 0.4375f, 0.1875f);
    const auto mapped = graph.Add(
        NodeKind::MAPPING,
        {
            {"vector", graph.Xyz(x, y, 0.1875f)},
            {"transform", std::string{kTransforms[seed % kTransforms.size()]}},
            {"offset", glm::vec3{0.03125f, -0.015625f, 0.0625f}},
            {"rotation", glm::vec3{0.125f, -0.0625f, 0.09375f}},
            {"scale", glm::vec3{0.9375f, 1.0625f, 0.8125f}}
    });

    /*
     * Only author sockets enabled in the chosen rotation mode. Euler
     * angles and the custom axis are asymmetric to expose inverse ordering.
     */
    const auto turn    = graph.Math("MULTIPLY_ADD", dot, 0.3125f, 0.09375f);
    const auto rotated = graph.Add(
        NodeKind::VECTOR_ROTATE,
        {
            {"vector", graph.Output(mapped, "vector")},
            {"center", glm::vec3{0.375f, 0.3125f, 0.15625f}},
            {"rotationType", std::string{kTurns[mode]}},
            {"invert", bool((seed / kTurns.size()) % 2)}
    });
    if (mode == 4) {
        graph.Connect(graph.Xyz(0.15625f, -0.21875f, turn), rotated, "rotation");
    } else {
        graph.Connect(turn, rotated, "angle");
        if (mode == 0) {
            graph.Set(rotated, "axis", glm::vec3{0.375f, -0.5f, 0.8125f});
        }
    }

    /*
     * Scale before spherical projection so normalized vectors still
     * produce a visible radius. Alternate the gradient's two output types.
     */
    auto field = graph.VectorMath("SCALE", graph.Output(rotated, "vector"), 0.8125f);
    if (seed % 3 == 0) {
        field = ToneCurve(graph, seed, NodeKind::VECTOR_CURVE, field, fixture);
    }
    const auto gradient = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector",                                       field},
            { "shape", std::string{kShapes[seed % kShapes.size()]}}
    });
    const auto value = graph.Output(gradient, seed % 2 ? "color" : "value");
    return seed % 3 == 1 ? ToneCurve(graph, seed, NodeKind::FLOAT_CURVE, value, fixture) : value;
}

/**
 * @brief Build the same live color graph for an animated draw and each atlas pose.
 * @param seed Stable selector for the coordinate transform, curve, palette and blend.
 * @param fixture Select the curve configuration while retaining the material topology.
 * @return Emissive snapshot independent of the transient graph.
 * @throws std::runtime_error If a generated program cannot be published.
 */
static MeshMaterial BuildColorProgram(unsigned seed, CurveFixture fixture) {
    ShaderGraph graph;
    const auto  uv    = graph.SplitXyz(graph.Uv());
    const auto  field = ColorField(graph, seed, uv, fixture);

    /*
     * Warm and cool ramps cross the two ends of the hue circle in
     * opposite directions. Colors and gamma operate in scene-linear RGB.
     */
    const bool  warm = (seed / 2) % 2 == 0;
    const Color dark =
        warm ? Color{0.125f, 0.046875f, 0.015625f} : Color{0.03125f, 0.015625f, 0.125f};
    const Color light = warm ? Color{0.96875f, 0.625f, 0.125f} : Color{0.5625f, 0.21875f, 0.96875f};
    const auto  ramp  = graph.Ramp(
        field,
        {
            {0.f,  dark},
            {1.f, light}
    });
    graph.Set(ramp, "interpolation", std::string{seed / 8 % 2 ? "SMOOTH" : "LINEAR"});
    const auto gain   = graph.Multiply(graph.LightPath(), 0.8125f);
    const auto adjust = [&](const ShaderLink& input) {
        const auto node = graph.Add(
            NodeKind::HUE_SATURATION,
            {
                {     "color",                         input},
                {       "hue",    warm ? 0.09375f : 0.90625f},
                {"saturation", seed / 4 % 2 ? 1.125f : 0.75f},
                {     "value",                       0.9375f},
                {    "factor",                          gain}
        });
        return graph.Output(node, "color");
    };
    const auto gamma = [&](const ShaderLink& input) {
        const auto node = graph.Add(
            NodeKind::GAMMA,
            {
                {"color",                            input},
                {"gamma", seed / 4 % 2 ? 0.6875f : 1.4375f}
        });
        return graph.Output(node, "color");
    };

    /*
     * Nonlinear stages do not commute. Keep a shared UV branch alive for
     * the final blend while changing both the order and the curve domain.
     */
    auto color = seed % 2 ? adjust(gamma(ramp)) : gamma(adjust(ramp));
    if (seed % 3 == 2) {
        color = ToneCurve(graph, seed, NodeKind::COLOR_CURVE, color, fixture);
    }
    const auto  weight = graph.Math("MULTIPLY_ADD", uv[seed / 16 % 2], 0.125f, 0.09375f);
    const Color paint  = warm ? Color{0.3125f, 0.75f, 0.625f} : Color{0.8125f, 0.5625f, 0.375f};
    const auto  blend =
        graph.Mix(color, paint, weight, kBlendModes[seed % kBlendModes.size()], true);
    try {
        return graph.Emission(blend);
    } catch (const std::exception& error) {
        throw std::runtime_error("Color graph " + std::to_string(seed) + ": " + error.what());
    }
}

/**
 * @brief Keep the aligned curve fixture shared by playback and the adjustment audit.
 * @param seed Stable color graph selector.
 * @return Emissive material retaining the compiled graph.
 * @throws std::runtime_error If the material cannot be published.
 */
MeshMaterial ColorProgram(unsigned seed) {
    return BuildColorProgram(seed, CurveFixture::ALIGNED);
}

/**
 * @brief Build the corresponding off-grid material for an independent capture.
 * @param seed Stable color graph selector.
 * @return Emissive material retaining the compiled graph.
 * @throws std::runtime_error If the material cannot be published.
 */
static MeshMaterial CurveProgram(unsigned seed) {
    return BuildColorProgram(seed, CurveFixture::OFF_GRID);
}

/**
 * @brief Reuse the off-grid material with individually authored curve handles.
 * @param seed Stable selector shared with the original curve audit.
 * @return Emissive material retaining the compiled graph.
 * @throws std::runtime_error If the material cannot be published.
 */
static MeshMaterial CurveHandleProgram(unsigned seed) {
    return BuildColorProgram(seed, CurveFixture::HANDLES);
}

/**
 * @brief Exercise a catalog operation or a register allocation boundary on a moving view.
 * @param graph Material graph owning the test nodes.
 * @param name Catalog operation or named stress case.
 * @return A two-color emission with a scalar program as its interpolation factor.
 */
static MeshMaterial ArithmeticProbe(ShaderGraph& graph, std::string_view name) {
    /*
     * Three independent live sources put the smooth extrema inside and outside
     * their transition interval as the plane rotates.
     */
    const auto a = graph.Sum(graph.Facing(), 0.25f);
    const auto b = graph.Sum(graph.Fresnel(), 0.4f);
    const auto c = graph.Math("MULTIPLY_ADD", a, 0.5f, 0.11f);
    ShaderLink value;
    if (name == "deep") {
        value = a;
        for (unsigned i = 0; i < 128; ++i) {
            value = graph.Sum(value, 0.002f);
        }
    } else if (name == "wide") {
        /*
         * Keep each left branch live until the corresponding sum on unwind.
         */
        value = c;
        for (unsigned i = 1; i <= 10; ++i) {
            value = graph.Sum(graph.Multiply(a, float(i) * 0.01f), value);
        }
    } else if (name == "alias") {
        value = graph.Math("MULTIPLY_ADD", a, a, a);
    } else if (name == "negativePower") {
        value = graph.Math("POWER", graph.Multiply(-1.f, a), 3.f);
    } else if (name == "zeroDivisors") {
        const auto zero = graph.Math("SUBTRACT", a, a);
        value = graph.Sum(graph.Math("MODULO", a, zero), graph.Math("LOGARITHM", b, zero));
        value = graph.Sum(value, graph.Math("DIVIDE", c, zero));
    } else if (name == "zeroWidth") {
        value = graph.Math("WRAP", a, b, b);
    } else if (name == "clamped") {
        value = graph.Math("MULTIPLY_ADD", a, 2.0f, c);
        graph.SetProperty(value.first, "saturate", true);
    } else {
        /*
         * Separate signed remainder from floor modulo. Keep conversions in a
         * visible range and test rounding on both sides of a half-integer.
         */
        auto operand = a;
        if (name == "FLOOR" || name == "ROUND" || name == "CEIL" || name == "TRUNC" ||
            name == "FRACT" || name == "MODULO" || name == "FLOORED_MODULO" || name == "ABSOLUTE" ||
            name == "SIGN") {
            operand = graph.Math("MULTIPLY_ADD", a, 3.0f, -1.64f);
        } else if (name == "RADIANS") {
            operand = graph.Multiply(a, 90.f);
        }
        value = graph.Math(name, operand, b, c);
        if (name == "DEGREES") {
            value = graph.Multiply(value, 0.02f);
        }
    }
    const auto factor = graph.Math("MULTIPLY_ADD", value, 0.18f, 0.41f);
    return graph.Emission(graph.Mix({0.15f, 0.24f, 0.84f}, {0.9f, 0.67f, 0.08f}, factor));
}

/**
 * @brief Link independent arithmetic branches to a three-channel emission.
 * @param graph Owner of this probe.
 * @param name A cross-node case or a Vector Math operation.
 * @param vectorMath Select the vector operation suite.
 * @return A shader with nonuniform components and explicit socket conversions.
 * @throws std::logic_error If the case list and graph constructors diverge.
 */
static MeshMaterial CompositionProbe(ShaderGraph& graph, std::string_view name, bool vectorMath) {
    const auto facing = graph.Facing();
    const auto rim    = graph.Fresnel(1.41f);
    const auto t      = graph.Math("MULTIPLY_ADD", facing, 0.78f, 0.11f);
    const auto u      = graph.Sum(rim, 0.23f);
    const auto tint   = graph.Mix({0.21f, 0.62f, 0.33f}, {0.83f, 0.08f, 0.59f}, t);
    if (vectorMath || name == "splitVector") {
        const auto v = graph.Xyz(t, u, 0.47f);
        if (!vectorMath) {
            const auto [x, y, z] = graph.SplitXyz(v);
            return graph.Emission(graph.Rgb(z, x, y));
        }
        const ShaderInput other =
            name == "SCALE" ? ShaderInput{0.71f} : ShaderInput{0.44f, 0.53f, 0.65f};
        const ShaderInput third =
            name == "REFRACT" ? ShaderInput{0.71f} : ShaderInput{0.073f, 0.078f, 0.092f};
        const auto result = graph.VectorMath(name, v, other, third);
        return graph.Emission(graph.VectorMath("MULTIPLY_ADD", result, glm::vec3{0.22f}, 0.41f));
    }
    if (name.starts_with("ramp")) {
        const auto ramp = graph.Ramp(
            t,
            {
                { 0.1f,  {0.08f, 0.4f, 0.72f, 0.17f}},
                {0.35f, {0.72f, 0.16f, 0.48f, 0.66f}},
                {0.82f, {0.38f, 0.79f, 0.15f, 0.96f}}
        });
        if (name == "rampSmooth" || name == "rampStep") {
            graph.SetProperty(
                ramp.first, "interpolation", name == "rampSmooth" ? "SMOOTH" : "CONSTANT");
        }
        if (name == "rampAlpha") {
            return graph.Emission(ramp, graph.Output(ramp, "alpha"));
        }
        return graph.Emission(ramp);
    }
    if (name == "mixThenMath") {
        return graph.Emission(graph.Math("SQRT", tint));
    }
    if (name == "mapRange" || name == "smoother") {
        const auto range = graph.Remap(t, u, 0.76f);
        if (name == "smoother") {
            graph.SetProperty(range.first, "interpolation", "SMOOTHER");
        }
        return graph.Emission(range);
    }
    if (name == "clampBounds") {
        const auto id = graph.Add(
            NodeKind::CLAMP,
            {
                { "value",       t},
                {   "min",   0.47f},
                {   "max",       u},
                {"limits", "RANGE"}
        });
        return graph.Emission(ShaderLink{id, "value"});
    }
    if (name == "mixFactors") {
        const auto id = graph.Add(
            NodeKind::MIX,
            {
                {"factor", rim},
                {     "a",   t},
                {     "b",   u}
        });
        return graph.Emission(ShaderLink{id, "value"});
    }
    if (name == "colorCycle") {
        const auto [red, green, blue] = graph.SplitRgb(tint);
        return graph.Emission(graph.Rgb(blue, red, green));
    }
    if (name == "varyingTint" || name == "colorProduct") {
        const auto mixed = graph.Mix(tint, graph.Rgb(u, t, rim), u);
        if (name == "colorProduct") {
            graph.SetProperty(mixed.first, "mode", "MULTIPLY");
        }
        return graph.Emission(mixed);
    }
    if (name == "jointRadiance") {
        return graph.Emission(tint, graph.Sum(u, t));
    }
    if (name == "inverted") {
        const auto id = graph.Add(
            NodeKind::INVERT,
            {
                {"factor",    u},
                { "color", tint}
        });
        return graph.Emission(ShaderLink{id, "color"});
    }
    if (name == "levels") {
        const auto id = graph.Add(
            NodeKind::BRIGHTNESS_CONTRAST,
            {
                {"brightness",  rim},
                {  "contrast",    t},
                {     "color", tint}
        });
        return graph.Emission(ShaderLink{id, "color"});
    }
    if (name == "squeeze") {
        const auto id = graph.Add(
            NodeKind::SQUEEZE,
            {
                { "value",     t},
                {"center",     u},
                { "width", 1.37f}
        });
        return graph.Emission(ShaderLink{id, "value"});
    }
    if (name == "luminance") {
        return graph.Emission(ShaderLink{
            graph.Add(NodeKind::LUMINANCE, {{"color", tint}}
             ), "value"
        });
    }
    throw std::logic_error("Missing composition probe");
}

/**
 * @brief Exercise each path socket alone and in an incidence-dependent RGB expression.
 * @param graph Owner of the ray-dependent signals.
 * @param name Catalog socket or shared branch label.
 * @return Emissive material with a nonzero reference channel even for a false flag.
 */
static MeshMaterial LightPathProbe(ShaderGraph& graph, const std::string& name) {
    const auto path = graph.LightPath();
    if (name == "pathFacing") {
        const auto weight = graph.Multiply(path, graph.Facing(0.4f));
        const auto tint =
            graph.EmissionNode(graph.Rgb(weight, graph.Output(path, "rayDepth"), path), weight);
        const auto fill     = graph.EmissionNode({0.05f, 0.2f, 0.25f}, graph.Fresnel(1.45f));
        const auto combined = graph.AddShader(tint, fill);
        return graph.Compile(graph.MixShader(fill, combined, graph.Multiply(path, 0.75f)));
    }

    /*
     * Encode all flags above black. The camera sits above the corner of
     * the grid, so orthographic eye distances vary across the forward frame.
     */
    const auto signal = graph.Output(path, name);
    const auto gain =
        graph.Math("MULTIPLY_ADD", signal, name == "rayLength" ? 0.02f : 0.5f, 0.125f);
    return graph.Emission(graph.Rgb(gain, graph.Multiply(gain, 0.5f), path));
}

/**
 * @brief Compare nested group instances and immutable snapshots at four input settings.
 * @param directory Directory for the source hierarchy, frame and reference inputs.
 * @param backend Forward device or automatic for tracing.
 * @param tracer Required path integrator.
 * @param webGpu Use native Dawn for the forward grid.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error For an invalid frame, fallback or pipeline churn.
 */
void WriteGroupAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene      scene;
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0.5f, 0.35f, 1.f);
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "default",
        "override",
        "connected",
        "nested",
        "shared",
        "twoOutputs",
        "vector",
        "converted",
        "surface",
        "uv",
        "facing",
        "camera",
        "edited",
        "rewired",
        "replaced",
        "restored"};
    static_assert(labels.size() == kColumns);
    const auto plane = std::make_shared<PlaneGeometry>(1, 1);
    for (unsigned row = 0; row < 4; ++row) {
        const float strength = 0.2f * (row + 1);
        const auto  cell     = [&](unsigned col, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",          "group"},
                {"socket",      labels[col]},
                { "point", {strength, 0, 1}},
                {     "x",      col * kTile},
                {     "y",      row * kTile}
            });
        };

        /*
         * These instances use different arguments of a single live definition.
         * Keep the earliest snapshot until after replacing the inner graph.
         */
        auto        pool = std::make_shared<ShaderNodePool>();
        ShaderGraph graph{pool};
        auto        layer = std::make_shared<ShaderGraph>(pool);
        const Color red{0.8f, 0.1f, 0.2f};
        const Color blue{0.05f, 0.25f, 0.9f};
        const auto  tint   = layer->Parameter("tint", red);
        const auto  weight = layer->Parameter("weight", strength);
        const auto  paint  = layer->Mix(tint, blue, weight);
        layer->Expose("paint", paint);
        layer->Expose("gain", layer->Multiply(weight, 0.75f));
        layer->SetSurface(layer->EmissionNode(paint));
        const auto first   = graph.Group(layer);
        const auto initial = graph.Compile(first);
        cell(0, initial);
        const auto second = graph.Group(
            layer,
            {
                {  "tint", Color{0.16f, 0.83f, 0.18f}},
                {"weight",             1.f - strength}
        });
        cell(1, graph.Compile(second));
        const auto input  = graph.Output(first, "paint");
        const auto linked = graph.Group(
            layer,
            {
                {  "tint", input},
                {"weight", 0.35f}
        });
        cell(2, graph.Compile(linked));

        auto       wrapper = std::make_shared<ShaderGraph>(pool);
        const auto nested  = wrapper->Group(
            layer,
            {
                {"weight", wrapper->Parameter("gain", strength)}
        });
        wrapper->SetSurface(nested);
        const auto outer = graph.Group(wrapper);
        cell(3, graph.Compile(outer));
        cell(4, graph.Compile(graph.MixShader(first, second, strength)));
        cell(5, graph.Emission(input, graph.Output(first, "gain")));

        /*
         * The float socket in the conversion case must convert the upstream
         * color before it is replicated into the RGB output.
         */
        auto       channels = std::make_shared<ShaderGraph>(pool);
        const auto v        = channels->Parameter("direction", glm::vec3{0.1f, strength, 0.7f});
        const auto xyz      = channels->SplitXyz(v);
        const auto gray     = channels->Parameter("gray", 0.f);
        channels->Expose("swizzle", channels->Rgb(xyz[2], xyz[0], xyz[1]));
        channels->Expose("mono", channels->Rgb(gray, gray, gray));
        const auto selector = graph.Group(
            channels,
            {
                {"gray", input}
        });
        cell(6, graph.Emission(graph.Output(selector, "swizzle")));
        cell(7, graph.Emission(graph.Output(selector, "mono")));
        auto       finish = std::make_shared<ShaderGraph>(pool);
        const auto under  = finish->SurfaceInput("under");
        finish->SetSurface(finish->MixShader(under, finish->GlossyNode(blue, 0.55f), strength));
        const auto matte = graph.DiffuseNode(red);
        cell(
            8,
            graph.Compile(graph.Group(
                finish,
                {
                    {"under", graph.Output(matte, "surface")}
        })));

        /*
         * Cross a group boundary with a sampled image, then with live
         * view-dependent programs. No group layout is supplied to a device.
         */
        const auto pattern = graph.Checker(red, blue, 2.f);
        const auto uv      = graph.Uv();
        graph.Connect(uv, pattern, "vector");
        auto       passthrough = std::make_shared<ShaderGraph>(pool);
        const auto source      = passthrough->Parameter("image", red);
        passthrough->SetSurface(passthrough->EmissionNode(source, strength));
        cell(
            9,
            graph.Compile(graph.Group(
                passthrough,
                {
                    {"image", pattern}
        })));
        const auto viewed = graph.Group(
            layer,
            {
                {"weight", graph.Facing(strength)}
        });
        cell(10, graph.Compile(viewed));
        const auto [direction, depth, distance] = graph.CameraData();
        graph.Connect(graph.Multiply(depth, 0.125f), viewed, "weight");
        graph.Set(viewed, "tint", Color{strength, 0.16f, 0.27f});
        cell(11, graph.Compile(viewed));

        layer->Set(paint, "colorB", Color{0.2f, 0.9f, 0.05f});
        cell(12, graph.Compile(outer));
        layer->SetSurface(layer->EmissionNode(tint, weight));
        cell(13, graph.Compile(outer));
        auto       replacement = std::make_shared<ShaderGraph>(pool);
        const auto power       = replacement->Parameter("weight", 1.f);
        replacement->SetSurface(replacement->EmissionNode(blue, power));
        wrapper->SetGroup(nested, replacement);
        cell(14, graph.Compile(outer));
        cell(15, initial);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Exercise one height expression in both measurement frames.
 * @param graph Owner of all scalar and vector producers.
 * @param column Probe number with adjacent object and world cases.
 * @param label Receives the operation and space for the independent verifier.
 * @return Vector to encode in the emission channels or a branch weight.
 * @throws std::invalid_argument If a producer is incompatible with a socket.
 */
static ShaderLink DisplacementProbe(ShaderGraph& graph, unsigned column, std::string& label) {
    /*
     * Object color is deliberately non-unit. Supplying it as the normal
     * exposes the difference between the path and raster conventions.
     */
    constexpr std::array names{
        "implicit", "inward", "custom", "linked", "uvHeight", "nested", "scalar", "mixWeight"};
    const auto mode  = column / 2;
    const auto space = column % 2 ? "WORLD" : "OBJECT";
    label            = std::string{names[mode]} + "." + space;
    if (mode == 0) {
        return graph.Displacement(0.875f, 0.5f, 1.f, space);
    }
    if (mode == 1) {
        return graph.Displacement(0.125f, 0.625f, 0.75f, space, graph.Geometry().normal_);
    }

    /*
     * Feed all four inputs from a live field, then test UV sampling,
     * vector-to-scalar conversion and re-entry into another offset node.
     */
    const auto color = graph.ObjectInfo().color_;
    if (mode == 3) {
        const auto axes = graph.SplitRgb(color);
        return graph.Displacement(axes[0], axes[2], axes[1], space, color);
    }
    if (mode == 4) {
        /*
         * The periodic height is continuous across the UV seam and the
         * amplitude remains a per-instance input in the shader program.
         */
        const auto uv    = graph.Add(NodeKind::UV_MAP);
        const auto phase = graph.Multiply(
            graph.SplitXyz(ShaderLink{uv, "uv"})[0], 2.f * std::numbers::pi_v<float>);
        const auto height = graph.Math("MULTIPLY_ADD", graph.Math("COSINE", phase), 0.25f, 0.625f);
        return graph.Displacement(height, 0.25f, graph.SplitRgb(color)[2], space);
    }
    const auto offset = graph.Displacement(0.75f, 0.25f, 1.f, space, color);
    if (mode == 5) {
        return graph.Displacement(0.25f, 0.5f, 1.f, space, offset);
    }
    if (mode == 6) {
        return graph.Displacement(offset, 0.f, 1.f, "WORLD");
    }
    return offset;
}

/**
 * @brief Exercise all three axes and live color, scalar and UV sources.
 * @param graph Pool owning the tested material.
 * @param column Input expression and measurement space within the current pose.
 * @param label Stable operation and space recorded for the reference verifier.
 * @return Signed displacement to display or use as a closure weight.
 * @throws std::invalid_argument For incompatible input sockets.
 */
static ShaderLink VectorOffsetProbe(ShaderGraph& graph, unsigned column, std::string& label) {
    constexpr std::array spaces{"TANGENT", "OBJECT", "WORLD"};
    constexpr std::array names{"axes", "inward", "linked", "nested", "uv"};
    if (column == 15) {
        label = "mixWeight.TANGENT";
        return graph.VectorDisplacement(graph.ObjectInfo().color_, 0.25f, 0.5f);
    }
    const auto mode  = column / 3;
    const auto space = spaces[column % 3];
    label            = std::string{names[mode]} + "." + space;
    if (mode == 0) {
        return graph.VectorDisplacement({0.625f, 0.25f, 0.375f}, 0.f, 0.5f, space);
    }
    if (mode == 1) {
        return graph.VectorDisplacement({0.125f, 0.375f, 0.25f}, 0.5f, 0.75f, space);
    }
    const auto color    = graph.ObjectInfo().color_;
    const auto channels = graph.SplitRgb(color);
    if (mode == 2) {
        return graph.VectorDisplacement(color, channels[2], channels[1], space);
    }
    if (mode == 3) {
        const auto inner = graph.Displacement(channels[0], 0.25f, 1.f, "WORLD");
        return graph.VectorDisplacement(inner, 0.125f, 0.375f, space);
    }

    /*
     * Read the original primary UV and the signed tangent simultaneously.
     * Both attributes must survive replacement of the graph and its pose.
     */
    const auto uv = graph.Add(NodeKind::UV_MAP);
    return graph.VectorDisplacement(ShaderLink{uv, "uv"}, 0.5f, 0.25f, space);
}

/**
 * @brief Compose tangent reads with transforms, displacement and closure weights.
 * @param graph Live authoring pool of the current tile.
 * @param index Column in the current instance row.
 * @param label Output operation name checked independently by the verifier.
 * @return World or object direction, or an arithmetic combination of its components.
 * @throws std::invalid_argument For an invalid socket.
 */
static ShaderLink TangentProbe(ShaderGraph& graph, unsigned index, std::string& label) {
    constexpr std::array names{
        "radialX",
        "radialY",
        "radialZ",
        "active",
        "uv0",
        "detail",
        "missing",
        "normalCross",
        "toLocal",
        "toCamera",
        "signedUv",
        "radialPair",
        "radialAndUV",
        "height",
        "scalar",
        "mixWeight"};
    label = names.at(index);
    if (index < 3) {
        constexpr std::array axes{"X", "Y", "Z"};
        return graph.Tangent(axes[index]);
    }
    if (index < 7) {
        constexpr std::array layers{"", "UV0", "Detail", "Missing"};
        return graph.UvTangent(layers[index - 3]);
    }
    if (index == 7) {
        return graph.VectorMath("CROSS_PRODUCT", graph.Geometry().normal_, graph.UvTangent());
    }
    if (index == 8 || index == 9) {
        return graph.VectorTransform(
            graph.UvTangent(), "WORLD", index == 8 ? "OBJECT" : "CAMERA", "NORMAL");
    }
    if (index == 10) {
        return graph.VectorDisplacement(graph.UvTangent(), 0.f, 0.25f);
    }
    if (index == 11) {
        return graph.VectorMath("ADD", graph.Tangent("X"), graph.Tangent("Y"));
    }
    if (index == 12) {
        return graph.VectorMath("CROSS_PRODUCT", graph.Tangent(), graph.UvTangent());
    }
    if (index == 13) {
        return graph.Displacement(0.75f, 0.25f, 1.f, "WORLD", graph.UvTangent());
    }
    if (index == 14) {
        return graph.Multiply(graph.UvTangent(), 0.75f);
    }
    return graph.UvTangent();
}

/**
 * @brief Compare space conversions, tangents and offsets on four nonuniform model bases.
 * @param directory Directory receiving raw frames and Blender inputs.
 * @param backend Forward backend or automatic for path tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use the native WebGPU rasterizer.
 * @param angle Optional ANGLE library directory.
 * @param operation Space conversion, tangent input or displacement node.
 * @throws std::runtime_error If a warm pipeline is rebuilt or a frame changes.
 */
void WriteSpaceAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    NodeKind                     operation) {
    Scene                scene;
    nlohmann::json       tiles        = nlohmann::json::array();
    const bool           displacement = operation == NodeKind::DISPLACEMENT;
    const bool           vectorOffset = operation == NodeKind::VECTOR_DISPLACEMENT;
    const bool           tangent      = operation == NodeKind::TANGENT;
    constexpr std::array spaces{"WORLD", "OBJECT", "CAMERA"};
    constexpr std::array types{"VECTOR", "POINT", "NORMAL"};
    constexpr std::array extra{
        "geometryNormal", "roundTrip", "objectOrigin", "cameraDepth", "mixWeight"};
    constexpr std::array factors{0.5f, 1.f, 2.f, 0.25f};

    /*
     * Each row visits sixteen cases. The last five columns of the second
     * block compose live fields, nested transforms and a closure weight.
     */
    for (unsigned row = 0; row < ((displacement || vectorOffset || tangent) ? 4u : 8u); ++row) {
        const auto  pose  = row % 4;
        const float sx    = factors[pose];
        const float sy    = factors[(pose + 1) % 4];
        const float sz    = factors[(pose + 2) % 4];
        const auto  plane = std::make_shared<PlaneGeometry>(1.f / sx, 1.f / sy);
        if (tangent) {
            /*
             * Keep the projection square while tilting two planes out of
             * local XY. Vary the active name, orientation and U gradient
             * independently so a fallback to the first coordinate is visible.
             */
            if (pose % 2) {
                plane->SetUvLayerName("Detail");
            }
            for (auto& vertex : plane->EditVertices()) {
                const float u = vertex.uv_.x_;
                const float v = vertex.uv_.y_;
                vertex.uv_    = {pose >= 2 ? 1.f - u : u, v + u * 0.5f};
                if (pose % 2) {
                    vertex.position_.z_ =
                        (0.25f * vertex.position_.x_ * sx + 0.5f * vertex.position_.y_ * sy) / sz;
                    const auto n =
                        glm::normalize(glm::vec3{-0.25f * sx / sz, -0.5f * sy / sz, 1.f});
                    vertex.normal_.Set(n.x, n.y, n.z);
                }
                vertex.tangent_      = {};
                vertex.tangent_sign_ = 0;
            }
            plane->MarkNeedsUpdate();
        }
        if (vectorOffset && pose >= 2) {
            /*
             * Reverse V while keeping U fixed. Flipping only the sign of
             * the bitangent distinguishes a mirrored chart from a rotation.
             */
            for (auto& vertex : plane->EditVertices()) {
                vertex.uv_.y_        = 1.f - vertex.uv_.y_;
                vertex.tangent_      = {};
                vertex.tangent_sign_ = 0;
            }
            plane->MarkNeedsUpdate();
        }
        const glm::vec3 sample{0.125f + 0.125f * pose, 0.625f, 0.375f};
        for (unsigned col = 0; col < kColumns; ++col) {
            const auto  index = (row / 4) * kColumns + col;
            ShaderGraph graph;
            std::string label;
            ShaderLink  result;
            float       gain = 0.125f;
            if (tangent) {
                result = TangentProbe(graph, index, label);
                gain   = index == 11 ? 0.1875f : 0.375f;
            } else if (vectorOffset) {
                result = VectorOffsetProbe(graph, index, label);
                gain   = 0.5f;
            } else if (displacement) {
                result = DisplacementProbe(graph, index, label);
                gain   = 0.375f;
            } else if (index < 27) {
                const auto type = types[index / 9];
                const auto from = spaces[(index / 3) % 3];
                const auto to   = spaces[index % 3];
                label           = std::string{type} + "." + from + "." + to;
                const ShaderInput input =
                    pose < 2 ? ShaderInput{sample} : ShaderInput{graph.ObjectInfo().color_};
                result = graph.VectorTransform(input, from, to, type);
                gain   = index / 9 == 1 ? 1.f / 192.f : 0.125f;
            } else {
                label = extra[index - 27];
                if (index == 27) {
                    result = graph.VectorTransform(
                        graph.Geometry().normal_, "WORLD", "OBJECT", "NORMAL");
                } else if (index == 28) {
                    const auto camera = graph.VectorTransform(sample, "OBJECT", "CAMERA", "POINT");
                    result            = graph.VectorTransform(camera, "CAMERA", "OBJECT", "POINT");
                } else if (index == 29) {
                    result = graph.VectorTransform(
                        graph.ObjectInfo().location_, "WORLD", "OBJECT", "POINT");
                } else if (index == 30) {
                    result = graph.VectorTransform(
                        graph.ObjectInfo().location_, "WORLD", "CAMERA", "POINT");
                    gain = 1.f / 64.f;
                } else {
                    result = graph.VectorTransform(
                        graph.ObjectInfo().color_, "OBJECT", "WORLD", "NORMAL");
                }
            }

            /*
             * A signed affine encoding keeps all output channels in range
             * for the raster targets. Compare the complete patch including
             * the edges instead of selecting a single center fragment.
             */
            MeshMaterial material;
            if (displacement && index / 2 == 4) {
                material = graph.Emission(result);
            } else if (
                index == 31 || ((vectorOffset || tangent) && index == 15) ||
                (displacement && index >= 14)) {
                const auto weight =
                    graph.Math("MULTIPLY_ADD", graph.SplitXyz(result)[0], 0.375f, 0.5f);
                const auto black = graph.DiffuseNode({0, 0, 0});
                const auto white = graph.EmissionNode({0.75f, 0.5f, 0.25f});
                material         = graph.Compile(graph.MixShader(black, white, weight));
            } else {
                material = graph.Emission(
                    graph.VectorMath("MULTIPLY_ADD", result, glm::vec3{gain}, glm::vec3{0.4375f}));
            }

            /*
             * Object X and Y rotate through four quarter turns in the
             * plane facing the camera. Compensate scale in the geometry so
             * each world-space tile still occupies exactly eight pixels.
             */
            const auto       mesh = scene.CreateChild<Mesh>(plane, material);
            const glm::vec3  right{0, 0, -1}, up{0, 1, 0};
            const std::array axes{right, up, -right, -up};
            glm::mat4        model{1.f};
            model[0] = glm::vec4{sx * axes[pose], 0};
            model[1] = glm::vec4{sy * axes[(pose + 1) % 4], 0};
            model[2] = {sz, 0, 0, 0};
            model[3] = {float(pose) * 0.125f, -float(row) - 0.5f, -float(col) - 0.5f, 1};
            mesh->SetMatrix(model);
            mesh->name_         = "Transform" + std::to_string(row * kColumns + col);
            mesh->object_color_ = {sample.x, sample.y, sample.z, 1};
            tiles.push_back({
                {  "node",
                 tangent        ? "tangent"
                 : vectorOffset ? "vectorDisplacement"
                 : displacement ? "displacement"
                 : "vectorTransform"               },
                {"socket",                    label},
                { "point",             {sx, sy, sz}},
                {     "x",              col * kTile},
                {     "y",              row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare per-object inputs and combinations on shared material graphs.
 * @param directory Directory receiving raw frames and Blender inputs.
 * @param backend Forward backend or automatic for path tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use the native WebGPU rasterizer.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error If a warm pipeline is rebuilt or a frame changes.
 */
void WriteObjectInfoAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "location",
        "color",
        "alpha",
        "objectIndex",
        "materialIndex",
        "random",
        "repeat",
        "reorder",
        "indices",
        "premultiply",
        "mixed",
        "randomGain",
        "mixAlpha",
        "mixRandom",
        "mixIndex",
        "mixTint"};
    static_assert(labels.size() == kColumns);

    /*
     * The same sixteen precompiled graphs shade four rows with independent
     * object inputs. Parent translations place each row in world space.
     */
    ShaderGraph      graph;
    const auto       info          = graph.ObjectInfo();
    const auto       axes          = graph.SplitXyz(info.location_);
    const auto       rgb           = graph.SplitRgb(info.color_);
    const auto       x             = graph.Multiply(axes[0], 0.0625f);
    const auto       y             = graph.Multiply(axes[1], -0.25f);
    const auto       objectIndex   = graph.Multiply(info.object_index_, 0.0625f);
    const auto       materialIndex = graph.Multiply(info.material_index_, 0.0625f);
    const auto       dark          = graph.DiffuseNode({0, 0, 0});
    const auto       glow          = graph.EmissionNode({0.75f, 0.5f, 0.25f});
    const Color      white{1, 1, 1};
    const std::array materials{
        graph.Emission(graph.Rgb(x, y, axes[2])),
        graph.Emission(info.color_),
        graph.Emission(white, info.alpha_),
        graph.Emission(white, objectIndex),
        graph.Emission(white, materialIndex),
        graph.Emission(white, info.random_),
        graph.Emission(white, graph.Multiply(info.alpha_, info.alpha_)),
        graph.Emission(graph.Rgb(rgb[2], info.alpha_, rgb[0])),
        graph.Emission(graph.Rgb(objectIndex, materialIndex, info.random_)),
        graph.Emission(info.color_, info.alpha_),
        graph.Emission(graph.Mix(info.color_, white, info.alpha_)),
        graph.Emission(info.color_, info.random_),
        graph.Compile(graph.MixShader(dark, glow, info.alpha_)),
        graph.Compile(graph.MixShader(dark, glow, info.random_)),
        graph.Compile(graph.MixShader(dark, glow, objectIndex)),
        graph.Compile(graph.MixShader(dark, graph.EmissionNode(info.color_), info.alpha_))};
    static_assert(materials.size() == labels.size());
    const auto plane = std::make_shared<PlaneGeometry>(1, 1);
    for (unsigned row = 0; row < 4; ++row) {
        const auto parent = scene.CreateChild<Object3D>();
        parent->position_.Set(0.5f, -float(row) - 0.5f, 0.125f * float(row));
        const float t = 0.125f + float(row) * 0.25f;
        for (unsigned col = 0; col < kColumns; ++col) {
            auto material        = materials[col];
            material.pass_index_ = 14 - 3 * row;
            const auto mesh      = parent->CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col), 0, 0);
            mesh->name_         = "Probe" + std::to_string(row * kColumns + col);
            mesh->object_color_ = {t, 1.f - t, 0.5f * t, 1.f - t};
            mesh->pass_index_   = 1 + 4 * row;
            tiles.push_back({
                {  "node",                                   "objectInfo"},
                {"socket",                                    labels[col]},
                { "point", {row, mesh->pass_index_, material.pass_index_}},
                {     "x",                                    col * kTile},
                {     "y",                                    row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Check world and pixel edge masks, shared expressions and closure weights.
 * @param directory Directory receiving raw frames and Blender inputs.
 * @param backend Forward backend or automatic for path tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use the native WebGPU rasterizer.
 * @param angle Optional ANGLE library directory.
 * @param perspective Use an off-axis ray direction and a different distance on each row.
 * @throws std::runtime_error If a warm pipeline is rebuilt or a frame changes.
 */
void WriteWireframeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         perspective) {
    /*
     * Each column reuses a graph on four meshes. The slanted rows retain the
     * same screen triangle while changing true altitudes and ray footprints.
     */
    constexpr std::array labels{
        "worldFine",
        "world",
        "worldWide",
        "worldSolid",
        "pixelFine",
        "pixel",
        "pixelWide",
        "pixelSolid",
        "zero",
        "inverted",
        "ramp",
        "pixelRamp",
        "union",
        "shared",
        "channels",
        "mixWeight"};
    constexpr std::array      widths{0.027f, 0.142f, 0.232f, 1.1f, 0.41f, 1.72f, 2.75f, 9.5f};
    Scene                     scene;
    ShaderGraph               graph;
    std::vector<MeshMaterial> materials;
    for (unsigned index = 0; index < widths.size(); ++index) {
        materials.push_back(
            graph.Emission({1, 0.5f, 0.25f}, graph.Wireframe(widths[index], index >= 4)));
    }
    const auto world = graph.Wireframe(0.111f);
    const auto pixel = graph.Wireframe(1.29f, true);
    const auto local = graph.SplitXyz(graph.Uv());
    const auto ramp  = graph.Wireframe(graph.Math("MULTIPLY_ADD", local[0], 0.293f, 0.032f));
    const auto band  = graph.Wireframe(graph.Math("MULTIPLY_ADD", local[1], 2.37f, 0.26f), true);
    materials.push_back(graph.Emission(graph.Wireframe(0.f)));
    materials.push_back(graph.Emission(graph.Math("SUBTRACT", 1.f, world)));
    materials.push_back(graph.Emission(ramp));
    materials.push_back(graph.Emission(band));
    materials.push_back(graph.Emission(graph.Math("MAXIMUM", world, pixel)));
    materials.push_back(graph.Emission(
        graph.Rgb(ramp, graph.Multiply(ramp, 0.5f), graph.Math("SUBTRACT", 1.f, ramp))));
    materials.push_back(graph.Emission(graph.Rgb(world, pixel, band)));
    materials.push_back(graph.Compile(graph.MixShader(
        graph.EmissionNode({0.125f, 0.25f, 0.5f}),
        graph.EmissionNode({0.75f, 0.5f, 0.25f}),
        world)));

    nlohmann::json tiles = nlohmann::json::array();
    for (unsigned row = 0; row < 4; ++row) {
        const unsigned cells = row >= 2 ? 2 : 1;
        const float    slope = row % 2 ? 1.25f : 0.f;
        const auto     plane = std::make_shared<PlaneGeometry>(0.5f, 2.f, cells, cells);
        for (auto& vertex : plane->EditVertices()) {
            vertex.position_.z_ = slope * (2.f * vertex.position_.x_ + 0.25f * vertex.position_.y_);
        }
        plane->MarkNeedsUpdate();
        for (unsigned col = 0; col < kColumns; ++col) {
            if (perspective) {
                /*
                 * Invert the projection at each corner to preserve the tile
                 * boundary. Reciprocal depth is linear on the inclined plane.
                 */
                const auto projected = std::make_shared<PlaneGeometry>(1.f, 1.f, cells, cells);
                for (auto& v : projected->EditVertices()) {
                    const float u  = v.position_.x_;
                    const float v0 = v.position_.y_;
                    const float depth =
                        (4.f + row * 3.f) / (1.f + slope * (u + 0.5f * v0) * 0.0625f);
                    v.position_.Set(
                        (float(col) - 7.5f + u) * depth / 8.f,
                        (1.5f - float(row) + v0) * depth / 8.f,
                        -depth);
                }
                projected->MarkNeedsUpdate();
                (void)scene.CreateChild<Mesh>(projected, materials.at(col));
            } else {
                const auto mesh = scene.CreateChild<Mesh>(plane, materials.at(col));
                mesh->scale_.Set(2.f, 0.5f, 1.f);
                mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0.f);
            }
            tiles.push_back({
                {  "node",         "wireframe"},
                {"socket",         labels[col]},
                { "point", {row, cells, slope}},
                {     "x",         col * kTile},
                {     "y",         row * kTile}
            });
        }
    }
    /*
     * A 28.07249 degree vertical field of view spans four world units
     * at depth eight. The reference reader reconstructs this exact frustum.
     */
    const auto lens = MakePerspectiveCamera(28.0724869f, 4.f);
    WriteAuditFrames(
        scene,
        tiles,
        directory,
        backend,
        angle,
        0,
        tracer,
        false,
        webGpu,
        perspective ? &lens : nullptr);
}

/**
 * @brief Compare named geometry, object, instance and view-layer inputs.
 * @param directory Directory receiving raw frames and Blender inputs.
 * @param backend Forward backend or automatic for path tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use the native WebGPU rasterizer.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error If a warm pipeline is rebuilt or a frame changes.
 */
void WriteNamedAttributeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene scene;
    scene.attributes_.Set("Tint", glm::vec4{0.75f, 0.25f, 0.5f, 0.625f});
    ShaderGraph          graph;
    const auto           paint    = graph.Attribute("Paint");
    const auto           uv       = graph.Attribute("Detail");
    const auto           missing  = graph.Attribute("Deleted");
    const auto           position = graph.Attribute("position");
    const auto           object   = graph.Attribute("Tint", "OBJECT");
    const auto           scalar   = graph.Attribute("Gain", "OBJECT");
    const auto           absent   = graph.Attribute("Deleted", "OBJECT");
    const auto           layer    = graph.Attribute("Tint", "VIEW_LAYER");
    const auto           placed   = graph.Attribute("Tint", "INSTANCER");
    const auto           display  = graph.Attribute("color", "OBJECT");
    const auto           dark     = graph.DiffuseNode({0, 0, 0});
    const auto           glow     = graph.EmissionNode({0.75f, 0.5f, 0.25f});
    const auto           channel  = graph.SplitXyz(uv.vector_);
    constexpr std::array labels{
        "paint",
        "paintVector",
        "paintFactorAlpha",
        "detail",
        "detailFactorAlpha",
        "missing",
        "local",
        "object",
        "objectChannels",
        "display",
        "instancer",
        "viewLayer",
        "product",
        "mixedDomains",
        "mixFactor",
        "mixColor"};
    /*
     * Publish before assigning names and values. A repeated socket and a
     * shared name in three domains must survive independent draw binding.
     */
    const std::array materials{
        graph.Emission(paint.color_),
        graph.Emission(paint.vector_),
        graph.Emission(graph.Rgb(paint.factor_, paint.alpha_, paint.factor_)),
        graph.Emission(uv.vector_),
        graph.Emission(graph.Rgb(uv.factor_, uv.alpha_, channel[1])),
        graph.Emission(graph.Rgb(missing.alpha_, absent.alpha_, missing.factor_)),
        graph.Emission(graph.VectorMath("ADD", position.vector_, glm::vec3{0.5f})),
        graph.Emission(object.color_),
        graph.Emission(graph.Rgb(object.factor_, object.alpha_, scalar.factor_)),
        graph.Emission(display.color_, display.alpha_),
        graph.Emission(placed.vector_),
        graph.Emission(layer.color_, layer.alpha_),
        graph.Emission(graph.VectorMath("MULTIPLY", paint.vector_, object.vector_)),
        graph.Emission(graph.Rgb(paint.alpha_, channel[0], layer.factor_)),
        graph.Compile(graph.MixShader(dark, glow, scalar.factor_)),
        graph.Compile(graph.MixShader(dark, graph.EmissionNode(object.color_), paint.alpha_))};
    static_assert(materials.size() == kColumns && labels.size() == kColumns);
    nlohmann::json tiles = nlohmann::json::array();
    for (unsigned row = 0; row < 4; ++row) {
        const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
        std::array<Color, 4> colors;
        for (unsigned i = 0; i < colors.size(); ++i) {
            const auto p = plane->Vertices()[i].uv_;
            colors[i] = {0.125f + 0.5f * p.x_, 0.25f, 0.75f - p.y_ * 0.25f, 0.375f + p.y_ * 0.5f};
        }
        if (row != 2) {
            plane->SetColors(colors, row == 1 ? "Detail" : "Paint");
        }
        plane->SetUvLayerName(row == 1 ? "Paint" : row == 3 ? "UV0" : "Detail");
        const float gain = 0.125f + 0.25f * float(row);
        for (unsigned col = 0; col < kColumns; ++col) {
            const auto mesh = scene.CreateChild<Mesh>(plane, materials[col]);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            mesh->object_color_ = {gain, 0.5f, 0.25f, 0.75f};
            mesh->attributes_.Set("Gain", gain);
            if (row != 2) {
                mesh->attributes_.Set("Tint", glm::vec4{0.25f, gain, 1.f - gain, 0.625f});
            }
            tiles.push_back({
                {  "node",                   "attribute"},
                {"socket",                   labels[col]},
                { "point", {row, gain, row == 2 ? 0 : 1}},
                {     "x",                   col * kTile},
                {     "y",                   row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare live linear color, alpha, layer selection and closure weighting.
 * @param directory Directory receiving raw frames and Blender inputs.
 * @param backend Forward backend or automatic for path tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use the native WebGPU rasterizer.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error If a warm pipeline is rebuilt or a frame changes.
 */
void WriteVertexColorAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "active",
        "alpha",
        "paint",
        "paintAlpha",
        "mask",
        "maskAlpha",
        "missing",
        "missingAlpha",
        "channels",
        "premultiply",
        "namedMix",
        "combined",
        "mixAlpha",
        "mixNamed",
        "mixRed",
        "layerAndWeight"};
    static_assert(labels.size() == kColumns);
    /*
     * Compile once before creating any meshes. Four geometry versions
     * must supply different attributes to the very same material objects.
     */
    ShaderGraph      graph;
    const auto       active    = graph.VertexColor();
    const auto       paint     = graph.VertexColor("Paint");
    const auto       mask      = graph.VertexColor("Mask");
    const auto       missing   = graph.VertexColor("Deleted");
    const auto       rgb       = graph.SplitRgb(active.color_);
    const auto       fromPaint = graph.SplitRgb(paint.color_);
    const auto       fromMask  = graph.SplitRgb(mask.color_);
    const Color      white{1, 1, 1};
    const auto       dark        = graph.DiffuseNode({0, 0, 0});
    const auto       glow        = graph.EmissionNode({0.75f, 0.5f, 0.25f});
    const auto       mix         = graph.Mix(paint.color_, mask.color_, mask.alpha_);
    const auto       channels    = graph.Rgb(rgb[2], active.alpha_, rgb[0]);
    const auto       combination = graph.Rgb(fromPaint[0], fromMask[1], active.alpha_);
    const std::array materials{
        graph.Emission(active.color_),
        graph.Emission(white, active.alpha_),
        graph.Emission(paint.color_),
        graph.Emission(white, paint.alpha_),
        graph.Emission(mask.color_),
        graph.Emission(white, mask.alpha_),
        graph.Emission(missing.color_),
        graph.Emission(white, missing.alpha_),
        graph.Emission(channels),
        graph.Emission(active.color_, active.alpha_),
        graph.Emission(mix),
        graph.Emission(combination),
        graph.Compile(graph.MixShader(dark, glow, active.alpha_)),
        graph.Compile(graph.MixShader(dark, glow, paint.alpha_)),
        graph.Compile(graph.MixShader(dark, glow, rgb[0])),
        graph.Compile(graph.MixShader(dark, graph.EmissionNode(active.color_), mask.alpha_))};
    static_assert(materials.size() == labels.size());
    for (unsigned row = 0; row < 4; ++row) {
        const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
        std::array<Color, 4> colors;
        if (row == 0 || row == 3) {
            colors.fill(
                row == 0 ? Color{0.125f, 0.5f, 0.875f, 0.375f}
                         : Color{0.8125f, 0.3125f, 0.1875f, 0});
            plane->SetColors(colors, "Paint");
        } else if (row == 1) {
            for (unsigned i = 0; i < colors.size(); ++i) {
                const auto uv = plane->Vertices()[i].uv_;
                colors[i]     = {
                    0.25f + 0.25f * uv.x_,
                    0.125f + 0.25f * uv.y_,
                    0.875f - 0.5f * uv.x_,
                    0.75f - 0.375f * uv.y_};
            }
            plane->SetColors(colors, "Mask");
        }
        for (unsigned col = 0; col < kColumns; ++col) {
            const auto mesh = scene.CreateChild<Mesh>(plane, materials[col]);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",                             "colorLayers"},
                {"socket",                               labels[col]},
                { "point", {row, row == 1 ? 1 : 0, row == 2 ? 0 : 1}},
                {     "x",                               col * kTile},
                {     "y",                               row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare split seams, folded panels and triangle-corner outputs with Blender.
 * @param directory Existing directory for native and reference inputs.
 * @param backend Forward device or automatic for tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional path to ANGLE.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteAttributeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "parametric",
        "weightA",
        "weightB",
        "weightC",
        "tangent",
        "tangentX",
        "tangentY",
        "tangentZ",
        "pointiness",
        "island",
        "joint",
        "jointFrame",
        "mixPointiness",
        "mixIsland",
        "mixCorner",
        "mixTangent"};
    static_assert(labels.size() == kColumns);
    constexpr std::array heights{0.f, 0.125f, 0.375f, -0.375f};
    for (unsigned row = 0; row < heights.size(); ++row) {
        /*
         * Two disjoint index sets meet at a common ridge. Curvature
         * welds the seam, whereas the island hashes must stay distinct.
         * Leave normals empty to derive them from the folded triangles.
         */
        const auto z      = heights[row];
        const auto panels = std::make_shared<Geometry>(
            std::vector<Vertex>{
                {{-0.5f, 0.5f, 0}},
                {{0, 0.5f, z}},
                {{-0.5f, -0.5f, 0}},
                {{0, -0.5f, z}},
                {{0, 0.5f, z}},
                {{0.5f, 0.5f, 0}},
                {{0, -0.5f, z}},
                {{0.5f, -0.5f, 0}}},
            std::vector<std::uint32_t>{0, 2, 1, 1, 2, 3, 4, 6, 5, 5, 6, 7});
        ShaderGraph graph;
        const auto  hit     = graph.Geometry();
        const auto  weights = graph.SplitXyz(hit.parametric_);
        const auto  tangent = graph.SplitXyz(hit.tangent_);
        const auto  third = graph.Math("SUBTRACT", 1.f, graph.Math("ADD", weights[0], weights[1]));
        const auto bias = [&](auto lane) { return graph.Math("MULTIPLY_ADD", lane, 0.375f, 0.5f); };
        const auto cell = [&](unsigned col, ShaderNodeId node) {
            auto mesh = scene.CreateChild<Mesh>(panels, graph.Compile(node));
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node", "meshAttributes"},
                {"socket",      labels[col]},
                { "point",        {z, 2, 4}},
                {     "x",      col * kTile},
                {     "y",      row * kTile}
            });
        };
        const Color white{1, 1, 1};
        cell(0, graph.EmissionNode(hit.parametric_));
        cell(1, graph.EmissionNode(white, weights[0]));
        cell(2, graph.EmissionNode(white, weights[1]));
        cell(3, graph.EmissionNode(white, third));
        cell(
            4, graph.EmissionNode(graph.Rgb(bias(tangent[0]), bias(tangent[1]), bias(tangent[2]))));
        cell(5, graph.EmissionNode(white, bias(tangent[0])));
        cell(6, graph.EmissionNode(white, bias(tangent[1])));
        cell(7, graph.EmissionNode(white, bias(tangent[2])));
        cell(8, graph.EmissionNode(white, hit.pointiness_));
        cell(9, graph.EmissionNode(white, hit.random_per_island_));
        cell(
            10, graph.EmissionNode(graph.Rgb(hit.pointiness_, hit.random_per_island_, weights[0])));
        cell(11, graph.EmissionNode(graph.Rgb(weights[1], bias(tangent[1]), hit.pointiness_)));
        const auto dark = graph.DiffuseNode({0, 0, 0});
        const auto glow = graph.EmissionNode({0.83f, 0.61f, 0.22f});
        cell(12, graph.MixShader(dark, glow, hit.pointiness_));
        cell(13, graph.MixShader(dark, glow, hit.random_per_island_));
        cell(14, graph.MixShader(dark, glow, weights[1]));
        cell(15, graph.MixShader(dark, glow, bias(tangent[0])));
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare geometric inputs on front and back faces with flat and tilted normals.
 * @param directory Existing directory for native and reference inputs.
 * @param backend Forward device or automatic for tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional path to ANGLE.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteGeometryAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "positionX",
        "positionY",
        "positionZ",
        "normal",
        "trueNormal",
        "incoming",
        "backfacing",
        "normalX",
        "normalY",
        "normalZ",
        "direction",
        "incidence",
        "mixSide",
        "mixNormal",
        "mixPosition",
        "mixedFrame"};
    static_assert(labels.size() == kColumns);
    for (unsigned row = 0; row < 4; ++row) {
        const auto plane = std::make_shared<PlaneGeometry>(1, 1);
        if (row >= 2) {
            std::array<Vec3, 4> normals;
            normals.fill({0.36f, 0.48f, 0.8f});
            plane->SetNormals(normals);
        }
        ShaderGraph graph;
        const auto  hit  = graph.Geometry();
        const auto  p    = graph.SplitXyz(hit.position_);
        const auto  n    = graph.SplitXyz(hit.normal_);
        const auto  view = graph.SplitXyz(hit.incoming_);
        const auto  bias = [&](auto lane) {
            return graph.Math("MULTIPLY_ADD", lane, 0.375f, 0.4375f);
        };
        const auto x    = graph.Multiply(p[0], 0.0625f);
        const auto y    = graph.Multiply(p[1], -0.1875f);
        const auto z    = graph.Math("MULTIPLY_ADD", p[2], 0.1875f, 0.625f);
        const auto cell = [&](unsigned col, ShaderNodeId node) {
            auto        mesh  = scene.CreateChild<Mesh>(plane, graph.Compile(node));
            const float depth = 1.f - float(row);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, depth);
            if (row & 1) {
                mesh->rotation_.Set(0, std::numbers::pi_v<float>, 0);
            }
            tiles.push_back({
                {  "node",                 "geometry"},
                {"socket",                labels[col]},
                { "point", {depth, row & 1, row >> 1}},
                {     "x",                col * kTile},
                {     "y",                row * kTile}
            });
        };
        const Color white{1, 1, 1};
        cell(0, graph.EmissionNode(white, x));
        cell(1, graph.EmissionNode(white, y));
        cell(2, graph.EmissionNode(white, z));
        cell(3, graph.EmissionNode(hit.normal_));
        cell(4, graph.EmissionNode(hit.true_normal_));
        cell(5, graph.EmissionNode(hit.incoming_));
        cell(6, graph.EmissionNode(white, hit.backfacing_));
        cell(7, graph.EmissionNode(white, bias(n[0])));
        cell(8, graph.EmissionNode(white, bias(n[1])));
        cell(9, graph.EmissionNode(white, bias(n[2])));
        cell(10, graph.EmissionNode(graph.Rgb(bias(view[0]), bias(view[1]), bias(view[2]))));
        const auto angular = graph.Rgb(
            graph.Facing(0.5f, hit.normal_),
            graph.Fresnel(1.35f, hit.true_normal_),
            graph.LayerFresnel(0.25f, hit.normal_));
        cell(11, graph.EmissionNode(angular));
        /*
         * Preserve both a standalone response and a two-lobe graph.
         * Forward diffuse can fold into emission after dropping roughness.
         */
        const auto dark = graph.GlossyNode({0, 0, 0}, 0.4f, hit.normal_);
        const auto glow = graph.EmissionNode({0.83f, 0.61f, 0.22f});
        cell(12, graph.MixShader(dark, glow, hit.backfacing_));
        cell(13, graph.MixShader(dark, glow, n[2]));
        cell(14, graph.MixShader(dark, glow, y));
        cell(15, graph.MixShader(dark, graph.EmissionNode(graph.Rgb(x, y, bias(n[1]))), z));
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Check camera coordinates, radial distance and axial depth on four displaced rows.
 * @param directory Existing directory for native and reference inputs.
 * @param backend Forward device or automatic for tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional path to ANGLE.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteCameraAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "viewX",
        "viewY",
        "viewZ",
        "depth",
        "distance",
        "direction",
        "coordinates",
        "depthOverDistance",
        "radiusSquared",
        "axialGap",
        "firstSegment",
        "colorGain",
        "mixDepth",
        "mixDistance",
        "mixView",
        "combined"};
    static_assert(labels.size() == kColumns);
    const auto plane = std::make_shared<PlaneGeometry>(1, 1);
    for (unsigned row = 0; row < 4; ++row) {
        ShaderGraph graph;
        const auto [direction, depth, distance] = graph.CameraData();
        const auto [x, y, z]                    = graph.SplitXyz(direction);
        const auto negY                         = graph.Multiply(y, -1.f);
        const auto axial                        = graph.Multiply(depth, 0.125f);
        const auto radial                       = graph.Multiply(distance, 0.05f);
        const auto cell                         = [&](unsigned col, ShaderNodeId node) {
            auto       mesh      = scene.CreateChild<Mesh>(plane, graph.Compile(node));
            const auto zPosition = 1.f - float(row);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, zPosition);
            tiles.push_back({
                {  "node",            "cameraData"},
                {"socket",             labels[col]},
                { "point", {4.f - zPosition, 0, 1}},
                {     "x",             col * kTile},
                {     "y",             row * kTile}
            });
        };
        const Color white{1, 1, 1};
        cell(0, graph.EmissionNode(white, x));
        cell(1, graph.EmissionNode(white, negY));
        cell(2, graph.EmissionNode(white, z));
        cell(3, graph.EmissionNode(white, axial));
        cell(4, graph.EmissionNode(white, radial));
        cell(5, graph.EmissionNode(graph.Rgb(x, negY, z)));
        cell(6, graph.EmissionNode(graph.Rgb(axial, radial, z)));
        cell(7, graph.EmissionNode(white, graph.Math("DIVIDE", depth, distance)));
        cell(8, graph.EmissionNode(white, graph.Multiply(radial, radial)));
        cell(
            9,
            graph.EmissionNode(
                white, graph.Multiply(graph.Math("SUBTRACT", distance, depth), 0.05f)));
        const auto path    = graph.LightPath();
        const auto segment = graph.Multiply(graph.Output(path, "rayLength"), 0.125f);
        cell(10, graph.EmissionNode(graph.Rgb(axial, segment, radial)));
        cell(11, graph.EmissionNode(graph.Rgb(x, negY, z), radial));
        /*
         * A black glossy surface retains a separate camera-dependent
         * branch even when the forward path discards diffuse roughness.
         */
        const auto dark = graph.GlossyNode({0, 0, 0}, 0.4f);
        const auto glow = graph.EmissionNode({0.85f, 0.6f, 0.25f});
        cell(12, graph.MixShader(dark, glow, axial));
        cell(13, graph.MixShader(dark, glow, radial));
        cell(14, graph.MixShader(glow, dark, z));
        cell(15, graph.MixShader(dark, graph.EmissionNode(graph.Rgb(negY, x, z), axial), radial));
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare two metallic Fresnel models authored and republished from one pool.
 * @param directory Existing directory for native and reference inputs.
 * @param backend Forward device or automatic for tracing.
 * @param tracer Requested path integrator.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional path to ANGLE.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteMetallicAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene          scene;
    nlohmann::json tiles = nlohmann::json::array();
    const auto     sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(1.f, 0.2f, 0.8f);
    const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
    constexpr std::array names{
        "default",
        "iron",
        "copper",
        "singleCopper",
        "custom",
        "singleCustom",
        "whiteEdge",
        "blackEdge",
        "tinted",
        "singleTinted",
        "colorMap",
        "roughnessMap",
        "mixed",
        "added",
        "masked",
        "restored"};
    static_assert(names.size() == kColumns);
    for (unsigned row = 0; row < 4; ++row) {
        ShaderGraph graph;
        const float width = 0.2f * (row + 1);
        const Color base{0.93f, 0.51f, 0.27f};
        const Color tint{0.88f, 0.52f, 0.39f};
        const auto  physical =
            graph.ConductorNode({2.757f, 2.513f, 2.231f}, {3.867f, 3.404f, 3.009f}, width);
        const auto artist  = graph.MetallicNode(base, width, tint);
        const auto pattern = graph.Checker(base, {0.3f, 0.5f, 0.92f}, 2.f);
        const auto uv      = graph.Uv();
        graph.Connect(uv.first, uv.second, pattern.first, "vector");
        const auto cell = [&](unsigned col, ShaderNodeId node) {
            auto mesh = scene.CreateChild<Mesh>(plane, graph.Compile(node));
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",    "metallic"},
                {"socket",    names[col]},
                { "point", {width, 0, 1}},
                {     "x",   col * kTile},
                {     "y",   row * kTile}
            });
        };
        cell(0, graph.Add(NodeKind::METALLIC));
        cell(1, physical);
        graph.Set(physical, "ior", glm::vec3{0.27f, 0.68f, 1.32f});
        graph.Set(physical, "extinction", glm::vec3{3.61f, 2.62f, 2.29f});
        cell(2, physical);
        graph.SetProperty(physical, "distribution", "GGX");
        cell(3, physical);
        graph.Set(physical, "ior", glm::vec3{1.6f, 2.1f, 0.45f});
        graph.Set(physical, "extinction", glm::vec3{0.4f, 1.2f, 1.8f});
        graph.SetProperty(physical, "distribution", "MULTI_GGX");
        cell(4, physical);
        graph.SetProperty(physical, "distribution", "GGX");
        cell(5, physical);
        cell(6, graph.MetallicNode(base, width, {1, 1, 1}));
        cell(7, graph.MetallicNode(base, width, {0, 0, 0}));
        cell(8, artist);
        graph.SetProperty(artist, "distribution", "GGX");
        cell(9, artist);
        graph.SetProperty(artist, "distribution", "MULTI_GGX");
        cell(10, graph.MetallicNode(pattern, width, tint));
        cell(11, graph.MetallicNode(base, graph.Output(pattern, "value"), tint));
        cell(12, graph.MixShader(physical, artist, width));
        cell(13, graph.AddShader(artist, physical));
        cell(14, graph.MixShader(artist, physical, graph.Output(pattern, "value")));
        graph.SetProperty(physical, "fresnelType", "F82");
        graph.Set(physical, "baseColor", base);
        graph.Set(physical, "edgeTint", tint);
        graph.SetProperty(physical, "distribution", "MULTI_GGX");
        cell(15, physical);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare opaque holdout coverage and mixed radiance with Blender.
 * @param directory Output directory for original shader graphs and pixels.
 * @param backend Raster device or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Render through a native Dawn device.
 * @param angle Optional ANGLE library directory.
 * @param lit Use a diffuse surface under a sun instead of emission.
 * @throws std::runtime_error On device substitution or inconsistent pipeline counts.
 */
void WriteHoldoutAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         lit) {
    Scene scene;
    if (lit) {
        const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.5f);
        sun->position_.Set(0, 0, 1);
    }
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "full",
        "mix",
        "reverse",
        "nested",
        "shared",
        "saturated",
        "sum",
        "addLight",
        "camera",
        "glossy",
        "checker",
        "tinted",
        "group",
        "edited",
        "rewired",
        "restored"};
    static_assert(labels.size() == kColumns);
    constexpr std::array weights{0.125f, 0.25f, 0.5f, 0.75f};
    const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
    for (unsigned row = 0; row < weights.size(); ++row) {
        const float weight = weights[row];
        const auto  put    = [&](unsigned col, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",      "holdout"},
                {   "lit",            lit},
                {"socket",    labels[col]},
                { "point", {weight, 0, 1}},
                {     "x",    col * kTile},
                {     "y",    row * kTile}
            });
        };

        /*
         * Two colors distinguish a change in coverage from an accidental
         * scaling of all the radiance contributions by the last mask.
         */
        auto        pool = std::make_shared<ShaderNodePool>();
        ShaderGraph graph{pool};
        const Color warm{0.75f, 0.5f, 0.25f};
        const Color cool{0.125f, 0.25f, 0.5f};
        const auto  matte    = graph.HoldoutNode();
        const auto  a        = lit ? graph.DiffuseNode(warm) : graph.EmissionNode(warm);
        const auto  b        = lit ? graph.DiffuseNode(cool) : graph.EmissionNode(cool);
        const auto  mix      = graph.MixShader(a, matte, weight);
        const auto  original = graph.Compile(mix);
        put(0, graph.Holdout());
        put(1, original);
        put(2, graph.Compile(graph.MixShader(matte, a, weight)));
        put(3, graph.Compile(graph.MixShader(mix, matte, 0.5f)));
        put(4, graph.Compile(graph.MixShader(mix, graph.MixShader(matte, b, weight), weight)));
        put(5, graph.Compile(graph.AddShader(matte, a)));
        put(6, graph.Compile(graph.AddShader(mix, mix)));
        put(7, graph.Compile(graph.AddShader(mix, b)));

        const auto path = graph.LightPath();
        put(8, graph.Compile(graph.MixShader(a, matte, graph.Multiply(path, weight))));
        put(9, graph.Compile(graph.MixShader(a, matte, graph.Output(path, "isGlossyRay"))));
        const auto checker = graph.Checker(warm, cool, 2.f);
        graph.Connect(graph.Uv(), checker, "vector");
        const auto mask = graph.Multiply(graph.Output(checker, "value"), weight);
        put(10, graph.Compile(graph.MixShader(a, matte, mask)));
        put(11,
            graph.Compile(graph.MixShader(
                lit ? graph.DiffuseNode(checker) : graph.EmissionNode(checker), matte, weight)));

        auto layer = std::make_shared<ShaderGraph>(pool);
        layer->SetSurface(layer->MixShader(
            lit ? layer->DiffuseNode(cool) : layer->EmissionNode(cool),
            layer->HoldoutNode(),
            layer->Parameter("mask", 0.f)));
        put(12,
            graph.Compile(graph.Group(
                layer,
                {
                    {"mask", weight}
        })));
        graph.Set(mix, "factor", 1.f - weight);
        put(13, graph.Compile(mix));
        graph.Connect(mask, mix, "factor");
        put(14, graph.Compile(mix));
        put(15, original);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Generate a reproducible graph with shared lighting and signal branches.
 * @param seed Stable identifier independent of the normal and rendering device.
 * @return Frozen material retaining the complete graph for independent replay.
 * @throws std::runtime_error If an operator or closure cannot be published.
 */
static MeshMaterial ScatterProgram(unsigned seed) {
    /*
     * Use explicit draw order and integer samples so different C++ standard
     * libraries generate the same graph. Avoid zero mix weights at the pole.
     */
    ShaderGraph      graph;
    std::minstd_rand rng{seed + 817};
    const auto       draw    = [&] { return float(1u + rng() % 15u) / 16.f; };
    const auto       tint    = [&] { return Color{0.5f * draw(), 0.5f * draw(), 0.5f * draw()}; };
    const auto       facing  = graph.Facing(0.2f + 0.6f * draw());
    const auto       rim     = graph.Fresnel(1.f + draw());
    const auto       diffuse = tint();
    const auto       velvet  = tint();
    const auto       dust    = tint();
    const auto       signal  = graph.Sum(graph.Multiply(facing, 0.5f), graph.Multiply(rim, 0.25f));
    const auto       spread  = graph.Sum(signal, 0.25f);
    const auto       weight  = graph.Sum(0.125f, graph.Multiply(draw(), signal));

    /*
     * Both fiber laws consume the same view expression. Half of the graphs
     * also sample a spatial mask on an edge of the closure tree.
     */
    const auto cloth = graph.SheenNode(velvet, spread, "ASHIKHMIN");
    const auto fiber = graph.SheenNode(dust, graph.Multiply(spread, graph.LightPath()));
    const auto core =
        rng() % 2 ? graph.MixShader(cloth, fiber, weight) : graph.MixShader(fiber, cloth, weight);
    const auto body   = seed % 3 == 0   ? graph.ToonNode(diffuse, spread, 0.125f)
                        : seed % 3 == 1 ? graph.DiffuseNode(diffuse)
                                        : graph.EmissionNode(diffuse, 0.375f);
    auto       result = graph.MixShader(body, core, draw());
    if (seed % 2 != 0) {
        const auto mask = graph.Checker(velvet, dust, 2.f);
        graph.Connect(graph.Uv(), mask, "vector");
        result = graph.MixShader(result, core, graph.Output(mask, "value"));
    }

    /*
     * Retain an already referenced leaf or an entire subtree at each step.
     * A fixed final mix limits energy without discarding the added paths.
     */
    const std::array pool{fiber, cloth, core, body};
    const unsigned   depth = 2u + rng() % 4u;
    for (unsigned i = 0; i < depth; ++i) {
        const auto branch = pool[rng() % pool.size()];
        result            = i == 0 || rng() % 4u == 0 ? graph.AddShader(result, branch)
                                                      : graph.MixShader(branch, result, draw());
    }
    return graph.Compile(graph.MixShader(core, result, 0.375f));
}

/**
 * @brief Compare fiber and velvet reflection under a fixed directional light.
 * @param directory Output folder for the scene, linear pixels and timing.
 * @param backend Forward renderer or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional ANGLE library directory.
 * @param randomized Repeat seeded scattering graphs at four view cosines.
 * @throws std::runtime_error On device substitution or pipeline rebuilds.
 */
void WriteSheenAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         randomized) {
    /*
     * Vary normals independently of geometry. All pixels see the same light
     * and view, including the grazing row, without occlusion by adjacent cells.
     */
    Scene      scene;
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.35f);
    sun->position_.Set(0.3f, 0.12f, 1);
    sun->cast_shadow_      = false;
    scene.shadows_enabled_ = false;
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);

    /*
     * Preserve labels and poses in the packet so the reference runner can
     * reject a reordered grid, missing distribution or stale parameter edit.
     */
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "default",
        "fiber",
        "velvet",
        "zero",
        "unit",
        "velvetZero",
        "velvetUnit",
        "pattern",
        "fiberMap",
        "velvetMap",
        "pathSpread",
        "mix",
        "sum",
        "shared",
        "group",
        "restored"};
    static_assert(labels.size() == kColumns);
    constexpr std::array slopes{0.f, 0.6f, 1.25f, 3.f};
    const unsigned       rows = randomized ? 4u * slopes.size() : slopes.size();
    for (unsigned row = 0; row < rows; ++row) {
        const float slope = slopes[row % slopes.size()];
        const auto  n     = glm::normalize(glm::vec3{slope, 0, 1});
        const auto  plane = std::make_shared<PlaneGeometry>(1, 1);
        for (auto& vertex : plane->EditVertices()) {
            vertex.normal_.Set(n.x, n.y, n.z);
        }
        plane->MarkNeedsUpdate();
        const float spread = 0.25f + 0.1875f * (row % slopes.size());
        const auto  put    = [&](unsigned column, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(column) + 0.5f, -float(row) - 0.5f, 0);
            mesh->cast_shadow_    = false;
            mesh->receive_shadow_ = false;
            const unsigned seed   = (row / slopes.size()) * kColumns + column;
            tiles.push_back({
                {  "node",          randomized ? "scatter" : "sheen"                          },
                {"socket",
                 randomized ? "fiber-" + std::to_string(seed) : std::string{labels.at(column)}},
                { "point",                       {randomized ? float(seed) : spread, slope, 1}},
                {     "x",                                                      column * kTile},
                {     "y",                                                         row * kTile}
            });
        };
        if (randomized) {
            for (unsigned column = 0; column < kColumns; ++column) {
                put(column, ScatterProgram((row / slopes.size()) * kColumns + column));
            }
            continue;
        }

        /*
         * Retain the original snapshot while editing its source. Both
         * distributions must survive as separate leaves in compound graphs.
         */
        ShaderGraph graph;
        const Color warm{0.72f, 0.34f, 0.14f};
        const Color cool{0.12f, 0.27f, 0.62f};
        put(0, graph.Sheen());
        const auto cloth = graph.SheenNode(warm, spread);
        const auto first = graph.Compile(cloth);
        put(1, first);
        graph.SetProperty(cloth, "distribution", std::string{"ASHIKHMIN"});
        put(2, graph.Compile());
        put(3, graph.Sheen(warm, 0.f));
        put(4, graph.Sheen(warm, 1.f));
        put(5, graph.Sheen(cool, 0.f, "ASHIKHMIN"));
        put(6, graph.Sheen(cool, 1.f, "ASHIKHMIN"));

        /*
         * Use both outputs of one checker as well as a deferred light-path
         * expression. Reuse a mixed branch and publish the initial frame last.
         */
        const auto pattern = graph.Checker(warm, cool, 2.f);
        graph.Connect(graph.Uv(), pattern, "vector");
        const auto mask = graph.Output(pattern, "value");
        put(7, graph.Sheen(pattern, spread));
        put(8, graph.Sheen(warm, mask));
        put(9, graph.Sheen(cool, mask, "ASHIKHMIN"));
        put(10, graph.Sheen(warm, graph.Multiply(spread, graph.LightPath())));
        const auto dust = graph.SheenNode(cool, spread);
        const auto mix  = graph.MixShader(dust, cloth, 0.375f);
        put(11, graph.Compile(mix));
        put(12, graph.Compile(graph.AddShader(dust, cloth)));
        put(13, graph.Compile(graph.MixShader(mix, dust, mask)));
        auto       body      = std::make_shared<ShaderGraph>();
        const auto parameter = body->Parameter("spread", spread);
        body->SetSurface(body->SheenNode(warm, parameter, "ASHIKHMIN"));
        put(14, graph.Compile(graph.Group(body)));
        put(15, first);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare the two Toon cone axes, angular falloff and shared graph inputs.
 * @param directory Output directory for original shader graphs and pixels.
 * @param backend Raster device or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Render through a native Dawn device.
 * @param angle Optional ANGLE library directory.
 * @param tilted Tilt triangles as well as normals to include cast shadows.
 * @param fitted Cover the whole tilted grid with the directional shadow camera.
 * @throws std::runtime_error On device substitution or inconsistent pipeline counts.
 */
void WriteToonAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         tilted,
    bool                         fitted) {
    Scene      scene;
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.35f);
    sun->position_.Set(0.65f, 0.25f, 1);
    /*
     * Keep direct lighting deterministic for the sixty-frame readback test.
     * Disjoint sloping panels can shadow their neighbors. The normal-only
     * grid isolates the same graph from depth and occlusion differences.
     */
    if (fitted) {
        /*
         * Keep the light vector and every triangle fixed. The original
         * projection covers only part of the 16 by 4 grid. Center the
         * shadow camera over the receivers and move it beyond all casters.
         */
        sun->target_.Set(8, -2, 0);
        sun->position_.Set(8 + 32 * 0.65f, -2 + 32 * 0.25f, 32);
        sun->shadow_extent_     = 9.f;
        sun->shadow_.far_plane_ = 64.f;
        scene.shadow_map_size_  = 2048;
    }
    sun->cast_shadow_      = tilted;
    scene.shadows_enabled_ = tilted;
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    nlohmann::json       tiles = nlohmann::json::array();
    constexpr std::array labels{
        "default",
        "diffuse",
        "glossy",
        "smooth",
        "smoothGlossy",
        "wide",
        "hard",
        "pattern",
        "sizeMap",
        "smoothMap",
        "pathSize",
        "mix",
        "sum",
        "shared",
        "group",
        "restored"};
    static_assert(labels.size() == kColumns);
    constexpr std::array slopes{0.f, 0.27f, -0.18f, 0.49f};
    for (unsigned row = 0; row < slopes.size(); ++row) {
        /*
         * The mirror and diffuse axes separate on the three oblique rows.
         * Orthographic projection keeps all 64 pixels of each cell covered.
         */
        const float slope = slopes[row];
        const auto  n     = glm::normalize(glm::vec3{slope, 0, 1});
        const auto  plane = std::make_shared<PlaneGeometry>(1, 1);
        for (auto& vertex : plane->EditVertices()) {
            if (tilted) {
                vertex.position_.z_ = -slope * vertex.position_.x_;
            }
            vertex.normal_.Set(n.x, n.y, n.z);
        }
        plane->MarkNeedsUpdate();
        const float size = 0.16f + 0.14f * row;
        const auto  put  = [&](unsigned col, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            mesh->cast_shadow_    = tilted;
            mesh->receive_shadow_ = tilted;
            tiles.push_back({
                {  "node",           "toon"},
                {"tilted",           tilted},
                {"fitted",           fitted},
                {"socket",   labels.at(col)},
                { "point", {size, slope, 1}},
                {     "x",      col * kTile},
                {     "y",      row * kTile}
            });
        };
        ShaderGraph graph;
        const Color warm{0.72f, 0.34f, 0.14f};
        const Color cool{0.12f, 0.27f, 0.62f};
        put(0, graph.Toon());
        const auto core  = graph.ToonNode(warm, size);
        const auto first = graph.Compile(core);
        put(1, first);
        graph.SetProperty(core, "component", std::string{"GLOSSY"});
        put(2, graph.Compile());
        const auto soft = graph.ToonNode(cool, size, 0.32f);
        put(3, graph.Compile(soft));
        graph.Set(core, "smooth", 0.32f);
        put(4, graph.Compile(core));
        put(5, graph.Toon(warm, 1.f, 1.f));
        put(6, graph.Toon(warm, 0.01f, 0.f, "GLOSSY"));
        const auto pattern = graph.Checker(warm, cool, 2.f);
        graph.Connect(graph.Uv(), pattern, "vector");
        const auto mask = graph.Output(pattern, "value");
        put(7, graph.Toon(pattern, size, 0.21f));
        put(8, graph.Toon(warm, mask, 0.23f));
        put(9, graph.Toon(cool, size, mask, "GLOSSY"));
        put(10, graph.Toon(warm, graph.Multiply(size, graph.LightPath()), 0.32f));
        const auto blend = graph.MixShader(soft, core, 0.375f);
        put(11, graph.Compile(blend));
        put(12, graph.Compile(graph.AddShader(soft, core)));
        put(13, graph.Compile(graph.MixShader(blend, soft, mask)));
        auto       body      = std::make_shared<ShaderGraph>();
        const auto parameter = body->Parameter("angle", size);
        body->SetSurface(body->ToonNode(warm, parameter, 0.32f, "GLOSSY"));
        put(14, graph.Compile(graph.Group(body)));
        put(15, first);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Generate two tinted glass branches and a third scattering lobe with shared inputs.
 * @param seed Reproducible wiring and parameter seed shared by replay and image comparisons.
 * @return Published graph with independent ownership of its optical programs.
 * @throws std::runtime_error If a connected graph cannot be published.
 */
MeshMaterial RandomGlass(unsigned seed) {
    ShaderGraph          graph;
    std::minstd_rand     rng{seed + 41};
    const auto           fraction = [&] { return float(1 + rng() % 15) / 16.f; };
    constexpr std::array kModes{"GGX", "MULTI_GGX", "BECKMANN"};
    const auto           uv       = graph.Uv();
    const auto           channels = graph.SplitXyz(uv);
    const auto           path     = graph.LightPath();
    const auto           axis     = channels[rng() % 2];
    const auto           index    = graph.Sum(1.125f, graph.Multiply(axis, 0.75f));
    const auto           slope    = graph.Multiply(path, 0.5f + 0.375f * fraction());
    const auto           tile     = graph.Checker({1.25f, 0.625f, 0}, {2.f, 0.75f, 0}, 2.f);
    graph.Connect(uv, tile, "vector");
    const auto packed  = graph.SplitRgb(tile);
    const auto tint    = Color{fraction(), fraction(), fraction()};
    const auto primary = graph.GlassNode(tint, slope, index);
    const auto other = graph.GlassNode({fraction(), fraction(), fraction()}, packed[1], packed[0]);
    graph.SetProperty(primary, "distribution", std::string{kModes[seed % 3]});
    graph.SetProperty(other, "distribution", std::string{kModes[(seed + 1 + rng() % 2) % 3]});

    /*
     * Both orders of addition and mixing occur with analytical and
     * image-driven weights. Preserve all three leaves in each program.
     */
    const auto third = seed % 2 ? graph.DiffuseNode(tint) : graph.GlossyNode(tint, slope);
    const auto factor =
        seed % 4 < 2 ? graph.Output(tile, "value") : graph.Multiply(path, fraction());
    const auto left  = rng() % 2 ? primary : other;
    const auto right = left == primary ? other : primary;
    if (rng() % 2) {
        return graph.Compile(graph.AddShader(graph.MixShader(left, third, factor), right));
    }
    return graph.Compile(graph.MixShader(left, graph.AddShader(right, third), factor));
}

/**
 * @brief Exercise both checker outputs, a spatial index and a shared closure weight.
 * @param seed Select an axis, a color blend, optical distributions and branch order.
 * @return Three connected lobes sharing analytic UV and camera expressions.
 * @throws std::runtime_error If a generated material cannot be published.
 */
MeshMaterial SharedGlass(unsigned seed) {
    ShaderGraph      graph;
    std::minstd_rand rng{seed + 107};
    const auto       fraction = [&] { return float(1 + rng() % 14) / 16.f; };
    const auto       uv       = graph.Uv();
    const auto       axis     = graph.SplitXyz(uv)[rng() % 2];
    const auto       ray      = graph.LightPath();
    const auto       tile = graph.Checker({0.375f, 0.625f, 0.75f}, {0.875f, 0.75f, 0.25f}, 2.f, uv);

    /*
     * Color and Fac have independent consumers. The texture-only glossy
     * width must coexist with per-hit terms from the exact same checker.
     */
    const Color paint{fraction(), fraction(), fraction()};
    const auto  gain   = graph.Multiply(ray, fraction());
    const auto  tint   = graph.Mix(tile, paint, gain, kBlendModes[seed % kBlendModes.size()], true);
    const auto  bit    = graph.Output(tile, "value");
    const auto  step   = graph.Multiply(graph.Sum(bit, ray), 0.25f);
    const auto  index  = graph.Sum(graph.Sum(1.125f, graph.Multiply(axis, 0.375f)), step);
    const auto  edge   = seed % 2 ? graph.Fresnel(index) : graph.Facing(axis);
    const auto  width  = graph.Sum(0.5625f, graph.Multiply(edge, 0.25f));
    const auto  first  = graph.GlassNode(tint, width, index);
    const auto  second = graph.GlassNode(paint, graph.Sum(0.5f, graph.Multiply(axis, 0.25f)), 1.5f);
    constexpr std::array kDistributions{"GGX", "BECKMANN", "MULTI_GGX"};
    graph.Set(first, "distribution", std::string{kDistributions[seed % 3]});
    graph.Set(second, "distribution", std::string{kDistributions[(seed + 1 + rng() % 2) % 3]});
    const auto third  = graph.GlossyNode(paint, graph.SplitRgb(tile)[1]);
    const auto weight = seed % 4 < 2 ? axis : graph.Multiply(axis, gain);
    if (rng() % 2) {
        return graph.Compile(graph.AddShader(graph.MixShader(first, third, weight), second));
    }
    return graph.Compile(graph.MixShader(graph.AddShader(first, second), third, weight));
}

/**
 * @brief Compare transmission distributions, indexed groups and live optical edits.
 * @param directory Existing output folder for the graph packet and pixel streams.
 * @param backend Forward renderer or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional ANGLE library directory.
 * @param probe Material and orientation grid to capture.
 * @throws std::runtime_error When the target changes or its pipeline cache misses after warmup.
 */
void WriteRefractionAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    RefractionProbe              probe) {
    /*
     * Change only the interface orientation between the two dynamic
     * grids. Both keep the same oblique delta light and camera.
     */
    const bool shared     = probe == RefractionProbe::GLASS_SHARED;
    const bool randomized = shared || probe == RefractionProbe::GLASS_RANDOM;
    const bool varying    = probe != RefractionProbe::SURFACES;
    const bool oblique =
        randomized || probe == RefractionProbe::OBLIQUE || probe == RefractionProbe::GLASS_TILTED;
    const bool glass = randomized || probe == RefractionProbe::GLASS_FRONT ||
                       probe == RefractionProbe::GLASS_BACK ||
                       probe == RefractionProbe::GLASS_TILTED;
    const float lightSide = randomized || probe == RefractionProbe::GLASS_FRONT ? 1.f : -1.f;
    constexpr std::array kSlopes{0.125f, -0.25f, 0.5f, -0.75f};
    float                elevation = 0;
    Scene                scene;
    nlohmann::json       tiles = nlohmann::json::array();
    const auto           sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0.22f, 0.05f, lightSide);
    constexpr std::array labels{
        "beckmann",
        "ggx",
        "lowIor",
        "highIor",
        "clear",
        "unit",
        "external",
        "tint",
        "gain",
        "pathRoughness",
        "mask",
        "layer",
        "sum",
        "group",
        "replaced",
        "restored"};
    constexpr std::array variableLabels{
        "literal",
        "pathIndex",
        "edit",
        "reciprocal",
        "pathBoth",
        "ggxBoth",
        "mapIndex",
        "mapWidth",
        "mapBoth",
        "mapPath",
        "uvRamp",
        "linkedGroup",
        "mixIndex",
        "sumIndices",
        "twoMaps",
        "restoreIndex"};
    static_assert(labels.size() == kColumns && variableLabels.size() == kColumns);
    const unsigned rows = randomized ? 16u : 4u;
    for (unsigned row = 0; row < rows; ++row) {
        /*
         * Adjacent rows share their edge elevation. The orthographic XY
         * projection and UVs therefore cover exactly the original pixels,
         * while both true and shading normals change at every crease.
         */
        const auto plane = std::make_shared<PlaneGeometry>(1, 1);
        if (probe == RefractionProbe::FAN) {
            /*
             * The first camera sample lies on the two-triangle diagonal.
             * Preserve the complete box filter and all shadow queries while
             * changing only the internal edges. The off-axis vertex is on
             * the same affine UV plane, with an exactly representable offset.
             */
            const auto          corners = plane->Vertices();
            std::vector<Vertex> vertices(corners.begin(), corners.end());
            vertices.push_back({
                {-0.1875f, 0.09375f, 0},
                {0.3125f, 0.40625f},
                {0, 0, 1}
            });
            constexpr std::array<std::uint32_t, 12> kFaces{0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
            plane->SetData(vertices, kFaces);
        }
        const float slope  = oblique ? kSlopes[row % kSlopes.size()] : 0.f;
        const float center = elevation + slope * 0.5f;
        elevation += slope;
        if (oblique) {
            const auto n = glm::normalize(glm::vec3{0, slope, 1});
            for (auto& vertex : plane->EditVertices()) {
                vertex.position_.z_ = -slope * vertex.position_.y_;
                vertex.normal_.Set(n.x, n.y, n.z);
            }
            plane->MarkNeedsUpdate();
        }
        ShaderGraph graph;
        const float width = 0.58f + 0.07f * row;
        const Color hue{0.8f, 0.65f, 0.12f};
        const auto  put = [&](unsigned col, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, center);
            if (randomized) {
                const unsigned seed = row / 4 * kColumns + col;
                tiles.push_back({
                    {  "node",                                            "glassMix"},
                    {"socket", (shared ? "links-" : "glass-") + std::to_string(seed)},
                    { "point",                       {float(seed), slope, lightSide}},
                    {     "x",                                           col * kTile},
                    {     "y",                                           row * kTile}
                });
                return;
            }
            tiles.push_back({
                {   "node",              glass ? "glass" : "refraction"},
                {"oblique",                                     oblique},
                {    "fan",               probe == RefractionProbe::FAN},
                {"varying",                                     varying},
                { "socket", (varying ? variableLabels : labels).at(col)},
                {  "point",                   {width, slope, lightSide}},
                {      "x",                                 col * kTile},
                {      "y",                                 row * kTile}
            });
        };
        if (randomized) {
            for (unsigned col = 0; col < kColumns; ++col) {
                const auto seed = row / 4 * kColumns + col;
                put(col, shared ? SharedGlass(seed) : RandomGlass(seed));
            }
            continue;
        }
        if (varying) {
            /*
             * Preserve the same camera, grid and sun as the literal suite.
             * The first pair and the last column must agree even after the
             * original pool has published another index and distribution.
             */
            const float eta = 1.25f + 0.25f * row;
            /*
             * Build the same scalar chains for the two interface types.
             * Each saved material retains the distribution active at publication.
             */
            const auto boundary = [&](ShaderGraph& pool, ShaderInput rough, ShaderInput ior) {
                return glass ? pool.GlassNode(hue, std::move(rough), std::move(ior))
                             : pool.RefractionNode(hue, std::move(rough), std::move(ior));
            };
            put(0, graph.Compile(boundary(graph, width, eta)));
            const auto path  = graph.LightPath();
            const auto index = graph.Multiply(path, eta);
            const auto live  = boundary(graph, width, index);
            const auto saved = graph.Compile(live);
            put(1, saved);
            graph.Set(index, "b", eta + 0.125f);
            put(2, graph.Compile());
            graph.Set(index, "b", 1.f / eta);
            put(3, graph.Compile());
            graph.Set(index, "b", eta);
            const auto slope = graph.Multiply(path, width);
            graph.Connect(slope, live, "roughness");
            if (glass) {
                graph.SetProperty(live, "distribution", "BECKMANN");
            }
            put(4, graph.Compile());
            graph.SetProperty(live, "distribution", "GGX");
            put(5, graph.Compile());

            /*
             * Red and green are deliberately unrelated. Swapping the
             * packed channels or clamping the index to one loses a lobe.
             */
            const auto uv    = graph.Uv();
            const auto cells = graph.Checker({1.25f, 0.625f, 0}, {2.f, 0.75f, 0}, 2.f);
            graph.Connect(uv, cells, "vector");
            const auto fields = graph.SplitRgb(cells);
            put(6, graph.Compile(boundary(graph, width, fields[0])));
            put(7, graph.Compile(boundary(graph, fields[1], eta)));
            const auto packed = boundary(graph, fields[1], fields[0]);
            if (glass) {
                graph.SetProperty(packed, "distribution", "BECKMANN");
            }
            put(8, graph.Compile(packed));
            put(9, graph.Compile(boundary(graph, slope, graph.Multiply(fields[0], path))));
            const auto ramp = graph.Sum(1.25f, graph.Multiply(graph.SplitXyz(uv)[0], 0.75f));
            put(10, graph.Compile(boundary(graph, width, ramp)));
            auto       body      = std::make_shared<ShaderGraph>();
            const auto parameter = body->Parameter("index", 1.f);
            body->SetSurface(boundary(*body, width, parameter));
            put(11,
                graph.Compile(graph.Group(
                    body,
                    {
                        {"index", index}
            })));
            const auto diffuse = graph.DiffuseNode({0.2f, 0.1f, 0.6f});
            put(12, graph.Compile(graph.MixShader(live, diffuse, 0.375f)));
            put(13, graph.Compile(graph.AddShader(live, packed)));
            put(14, graph.Compile(graph.MixShader(packed, diffuse, graph.Output(cells, "value"))));
            put(15, saved);
            continue;
        }
        const auto node  = graph.RefractionNode(hue, width);
        const auto first = graph.Compile(node);
        put(0, first);
        graph.SetProperty(node, "distribution", "GGX");
        put(1, graph.Compile());
        graph.Set(node, "ior", 1.2f);
        put(2, graph.Compile());
        graph.Set(node, "ior", 2.2f);
        put(3, graph.Compile());
        put(4, graph.Refraction(hue));
        put(5, graph.Refraction(hue, width, 1.f));
        put(6, graph.Refraction(hue, width, 1.f / 1.45f));
        graph.Set(node, "ior", 1.45f);
        graph.Set(node, "color", Color{0.05f, 0.23f, 0.8f});
        put(7, graph.Compile(node));
        const auto path = graph.LightPath();
        const auto tint = graph.Rgb(graph.Multiply(path, 0.8f), 0.65f, 0.12f);
        graph.Connect(tint, node, "color");
        put(8, graph.Compile());
        graph.Connect(graph.Multiply(path, width), node, "roughness");
        put(9, graph.Compile());
        const auto checker = graph.Checker({0.21f, 0.04f, 0.42f}, {0.64f, 0.54f, 0.13f}, 2.f);
        graph.Connect(graph.Uv(), checker, "vector");
        put(10, graph.Refraction(checker, width));
        const auto diffuse = graph.DiffuseNode({0.6f, 0.1f, 0.8f});
        put(11, graph.Compile(graph.MixShader(node, diffuse, 0.35f)));
        put(12,
            graph.Compile(
                graph.AddShader(node, graph.RefractionNode({0.01f, 0.055f, 0.1f}, width))));
        auto       body      = std::make_shared<ShaderGraph>();
        const auto parameter = body->Parameter("r", width);
        body->SetSurface(body->RefractionNode(hue, parameter));
        const auto instance = graph.Group(body);
        put(13, graph.Compile(instance));
        auto replacement = std::make_shared<ShaderGraph>();
        replacement->SetSurface(replacement->RefractionNode({0.04f, 0.08f, 0.2f}, width, 1.3f));
        graph.SetGroup(instance, replacement);
        put(14, graph.Compile());
        put(15, first);
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare standalone and layered thin diffusers under a back light.
 * @param directory Existing output folder for the graph packet and pixel streams.
 * @param backend Forward renderer or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error When the target changes or its pipeline cache misses after warmup.
 */
void WriteTranslucentAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    /*
     * One oblique sun and no mesh lights keep direct illumination deterministic.
     * A diffuse reflector stays black. A transmitter must preserve full alpha.
     */
    Scene          scene;
    nlohmann::json tiles = nlohmann::json::array();
    const auto     sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.f);
    sun->position_.Set(0.5f, 0.35f, -1.f);
    const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
    constexpr std::array names{
        "transmit",
        "reflect",
        "default",
        "pattern",
        "mix",
        "add",
        "mixReverse",
        "twoColors",
        "twoTransmitters",
        "glossMix",
        "mask",
        "gain",
        "fresnel",
        "shared",
        "nested",
        "layerColor"};
    static_assert(names.size() == kColumns);
    for (unsigned row = 0; row < 4; ++row) {
        const float factor = 0.2f * (row + 1);
        for (unsigned column = 0; column < kColumns; ++column) {
            ShaderGraph graph;
            const Color color{factor, 0.24f, 1.f - factor};
            const auto  transmit = graph.TranslucentNode(color);
            const auto  matte    = graph.DiffuseNode({0.3f, 0.7f, 0.12f});
            const auto  other    = graph.TranslucentNode({0.15f, 0.6f, 0.45f});
            const auto  gloss    = graph.GlossyNode({0.5f, 0.4f, 0.1f}, 0.3f);
            const auto  blend    = graph.MixShader(matte, transmit, factor);
            const auto  pattern  = graph.Checker(color, {0.6f, 0.3f, 0.1f}, 2.f);
            const auto  uv       = graph.Uv();
            graph.Connect(uv.first, uv.second, pattern.first, "vector");
            const auto gain = graph.Multiply(graph.LightPath(), factor);
            const auto root = [&] {
                switch (column) {
                case 0:  return transmit;
                case 1:  return matte;
                case 2:  return graph.Add(NodeKind::TRANSLUCENT);
                case 3:  return graph.TranslucentNode(pattern);
                case 4:  return blend;
                case 5:  return graph.AddShader(transmit, matte);
                case 6:  return graph.MixShader(transmit, matte, factor);
                case 7:  return graph.MixShader(transmit, other, factor);
                case 8:  return graph.AddShader(transmit, other);
                case 9:  return graph.MixShader(gloss, transmit, factor);
                case 10: return graph.MixShader(matte, transmit, graph.Output(pattern, "value"));
                case 11: return graph.MixShader(gloss, transmit, gain);
                case 12: return graph.MixShader(transmit, gloss, graph.Fresnel(1.f + factor));
                case 13: return graph.AddShader(blend, transmit);
                case 14: return graph.MixShader(blend, other, gain);
                default:
                    return graph.AddShader(
                        gloss, graph.TranslucentNode(graph.Rgb(gain, graph.LightPath(), gain)));
                }
            }();
            const auto mesh = scene.CreateChild<Mesh>(plane, graph.Compile(root));
            mesh->position_.Set(float(column) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",   "translucent"},
                {"socket",   names[column]},
                { "point", {factor, 0, -1}},
                {     "x",  column * kTile},
                {     "y",     row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Compare a grid of independent scattering and emission closures at four mix weights.
 * @param directory Existing destination for the shared scene packet and native frame.
 * @param backend Forward renderer or automatic for path tracing.
 * @param tracer Requested tracing backend, ignored in forward mode.
 * @param webGpu Use the native Dawn forward target.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error On an invalid render or unexpected pipeline rebuild.
 */
void WriteClosureAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    Scene          scene;
    nlohmann::json tiles = nlohmann::json::array();
    const auto     sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.f);
    sun->position_.Set(0.5f, 0.35f, 1);
    const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
    constexpr std::array names{
        "diffuseGloss",
        "glossWidths",
        "twoMaps",
        "uvMask",
        "sharedBranch",
        "principledMix",
        "emissionMix",
        "facingMix"};
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned col = 0; col < kColumns; ++col) {
            ShaderGraph graph;
            const auto  mix    = (row + 1) * 0.2f;
            const auto  path   = graph.LightPath();
            const auto  factor = graph.Multiply(path, mix);
            const auto  matte  = graph.DiffuseNode({0.7f, 0.1f, 0.18f});
            const auto  glossy = graph.GlossyNode({0.13f, 0.66f, 0.45f}, 0.42f);
            const auto  broad  = graph.GlossyNode({0.65f, 0.28f, 0.1f}, 0.82f);
            const auto  metal  = graph.PrincipledNode({0.1f, 0.34f, 0.72f}, 0.63f, 0.65f);
            const auto  pair   = graph.MixShader(matte, glossy, factor);
            const auto  first  = graph.Checker({0.8f, 0, 0}, {0, 0.3f, 0}, 2.f);
            const auto  second = graph.Checker({0, 0, 0.55f}, {0.35f, 0, 0}, 2.f);
            const auto  uv     = graph.Uv();
            graph.Connect(uv.first, uv.second, first.first, "vector");
            graph.Connect(uv.first, uv.second, second.first, "vector");
            const auto source = graph.EmissionNode({0.47f, 0.11f, 0.08f}, factor);
            const auto family = col % names.size();
            const auto root   = [&] {
                switch (family) {
                case 0: return pair;
                case 1: return graph.MixShader(glossy, broad, mix);
                case 2:
                    return graph.MixShader(
                        graph.EmissionNode(first), graph.EmissionNode(second), factor);
                case 3: return graph.MixShader(matte, broad, graph.Output(first, "value"));
                case 4:
                    return graph.MixShader(
                        graph.AddShader(pair, broad), graph.AddShader(pair, metal), mix);
                case 5:  return graph.MixShader(matte, metal, factor);
                case 6:  return graph.AddShader(pair, source);
                default: return graph.MixShader(source, broad, graph.Sum(graph.Facing(0.4f), mix));
                }
            }();
            const auto result = col < names.size() ? root : graph.AddShader(root, glossy);
            const auto mesh   = scene.CreateChild<Mesh>(plane, graph.Compile(result));
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            const auto label = std::string(col < names.size() ? "" : "add_") + names[family];
            tiles.push_back({
                {  "node",   "closure"},
                {"socket",       label},
                { "point", {mix, 0, 1}},
                {     "x", col * kTile},
                {     "y", row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Tilt a unit tile while preserving the same orthographic footprint.
 * @param sine Positive X component of the unit normal.
 * @param cosine Positive Z component of the unit normal.
 * @param fixedUv Optional shared value for every corner, empty to preserve the original UVs.
 * @return Shared plane with the requested incidence and coordinates.
 */
static std::shared_ptr<PlaneGeometry>
ProgramPlane(float sine, float cosine, std::optional<Vec2> fixedUv = std::nullopt) {
    const auto plane = std::make_shared<PlaneGeometry>(1, 1);
    for (auto& vertex : plane->EditVertices()) {
        vertex.position_.z_ = -vertex.position_.x_ * sine / cosine;
        vertex.normal_.Set(sine, 0, cosine);
        if (fixedUv) {
            vertex.uv_ = *fixedUv;
        }
    }
    plane->MarkNeedsUpdate();
    return plane;
}

/**
 * @brief Exercise angular interpolation independently of the original photometry parser.
 * @param directory Existing directory for native frames and Blender scene export.
 * @param backend Forward renderer or automatic for a trace.
 * @param tracer Required path device when rasterization is disabled.
 * @param webGpu Select native WebGPU with both linear and display readback.
 * @param angle Optional GLES implementation directory.
 * @param playback Select nine rows of eighty-pixel tiles for the 720p playback.
 * @throws std::exception On a failed render, incorrect edit or invalid profile binding.
 */
void WritePhotometryAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         playback) {
    if (playback && !webGpu && backend == Backend::AUTOMATIC) {
        throw std::invalid_argument("Photometric playback requires a realtime device");
    }
    const unsigned tileSize = playback ? 80u : kTile;
    const auto     rows     = playback ? 9u : kProgramCosines.size();

    /*
     * The first profile deliberately has nonuniform increments. The second
     * is axial. The third clips steep rays at the last measured polar angle.
     */
    const std::string header     = "IESNA:LM-63-2002\nTILT=NONE\n1 -1 1 ";
    const auto        asymmetric = IesProfile::Parse(
        header +
        "5 3 1 2 0 0 0\n1 1 20\n0 23 70 115 180\n0 31 90\n"
               "9 6 3 1 0\n7 8 5 3 0\n6 4 7 2 0\n");
    const auto axial =
        IesProfile::Parse(header + "4 1 1 2 0 0 0\n1 1 20\n0 27 110 180\n0\n9 6 2 0\n");
    const auto cutoff = IesProfile::Parse(
        header + "4 3 1 2 0 0 0\n1 1 20\n15 39 48 57\n0 45 90\n3 5 7 1\n2 9 8 5\n4 1 3 7\n");
    Scene                 scene;
    std::shared_ptr<Mesh> last;
    nlohmann::json        tiles = nlohmann::json::array();
    for (unsigned row = 0; row < rows; ++row) {
        const auto  cosine = playback ? 0.36f + 0.07f * float(row) : kProgramCosines[row];
        const auto  sine   = std::sqrt(1.f - cosine * cosine);
        const auto  plane  = ProgramPlane(sine, cosine);
        ShaderGraph graph;
        const auto  normal = graph.Geometry().normal_;
        const auto  xyz    = graph.SplitXyz(normal);
        const auto  down   = graph.Multiply(xyz[2], -1.f);
        const auto  ray    = graph.Xyz(xyz[0], 0.35f, down);
        const auto  gain   = graph.Math("MULTIPLY_ADD", xyz[2], 0.6f, 0.25f);
        const auto  first  = graph.IesTexture(asymmetric, ray);
        const auto  cell   = [&](const char* label, ShaderLink value) {
            const auto  material = graph.Emission(value);
            const auto& set      = material.Standard()->closures_;

            /*
             * A gain or vector can also read an ordinary UV image. Require
             * the angular grid in the separately indexed explicit suffix.
             */
            if (!set || set->masks_.size() != set->static_mask_count_ + 1 ||
                !set->masks_.back()->IsRgba16f()) {
                throw std::runtime_error(
                    std::string("Missing live photometric lookup for ") + label);
            }
            const auto col = unsigned(tiles.size() % kColumns);
            last           = scene.CreateChild<Mesh>(plane, material);
            last->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",      "iesDirection"},
                {"socket",               label},
                { "point", {sine, 0.f, cosine}},
                {     "x",      col * tileSize},
                {     "y",      row * tileSize}
            });
        };
        cell("measured", first);
        cell("axial", graph.IesTexture(axial, ray));
        cell("cutoff", graph.IesTexture(cutoff, ray));
        cell("gain", graph.IesTexture(asymmetric, ray, gain));
        cell("opposite", graph.IesTexture(asymmetric, normal));
        cell("quadrant", graph.IesTexture(asymmetric, graph.Xyz(-0.76f, xyz[0], down)));
        cell("seam", graph.IesTexture(asymmetric, graph.Xyz(0.001f, -0.86f, down)));
        cell(
            "scaled",
            graph.IesTexture(asymmetric, graph.VectorMath("MULTIPLY", ray, glm::vec3{7.f})));
        const auto uv     = graph.SplitXyz(graph.Uv());
        const auto offset = graph.Math("MULTIPLY_ADD", uv[0], 1.4f, -0.7f);
        const auto beam   = graph.IesTexture(asymmetric, graph.Xyz(offset, xyz[0], down));
        cell("projection", beam);
        cell("square", graph.Multiply(first, first));
        cell("mixed", graph.Mix(first, beam, gain));
        cell("shared", graph.Rgb(first, beam, first));
        const auto tex      = graph.ImageTexture(SignalImage(false, false), graph.Uv());
        const auto strength = graph.Output(tex, "alpha");
        cell("textured", graph.IesTexture(asymmetric, ray, strength));
        cell("dependent", graph.IesTexture(asymmetric, graph.Xyz(strength, xyz[0], down)));
        graph.SetIesProfile(first.first, axial);
        cell("swapped", first);
        graph.SetIesProfile(first.first, asymmetric);
        cell("restored", first);
    }

    /*
     * Switch the last mesh between two measured profiles, an independently
     * rebuilt pool with the same second profile, and its original snapshot.
     */
    const auto original = last->GetMaterial();
    const auto declare  = [&](ShaderGraph& graph) {
        const auto xyz = graph.SplitXyz(graph.Geometry().normal_);
        return graph.IesTexture(
            axial, graph.Xyz(xyz[0], 0.35f, graph.Multiply(xyz[2], -1.f)), 0.65f);
    };
    ShaderGraph editor;
    const auto  beam = declare(editor);
    const auto  edit = [&](unsigned phase) {
        if (phase == 3) {
            last->SetMaterial(original);
        } else if (phase == 2) {
            ShaderGraph replacement;
            const auto  other = declare(replacement);
            replacement.SetIesProfile(other.first, asymmetric);
            last->SetMaterial(replacement.Emission(other));
        } else {
            editor.SetIesProfile(beam.first, phase == 0 ? axial : asymmetric);
            last->SetMaterial(editor.Emission(beam));
        }
    };
    WriteAuditFrames(
        scene, tiles, directory, backend, angle, 0, tracer, false, webGpu, nullptr, edit, tileSize);
}

/**
 * @brief Compare independent red-channel maps against uniform widths on the requested device.
 * @param tracer Path backend for every frame including the forced packed-texture pass.
 * @param transmitting Include a colored medium with an independent glass weight.
 * @throws std::runtime_error For an incorrect device, inactive field or stale map.
 */
static void CheckDiffuseWidthMap(TraceBackend tracer, bool transmitting) {
    Scene      scene;
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0, 0, 1);
    OrthographicCamera camera{-0.5f, 0.5f, 0.5f, -0.5f};
    camera.position_.Set(0, 0, 4);
    MeshStandardMaterial material;
    material.color_     = {0.75f, 0.5f, 0.25f};
    material.roughness_ = 0.5f;
    if (transmitting) {
        /*
         * The blue extinction coefficient differs from both tested widths.
         * Varying it must leave the reflected light unchanged at the entry.
         */
        material.microfacet_           = MicrofacetModel::PRINCIPLED;
        material.transmission_         = 0.375f;
        material.thickness_            = 1.f;
        material.attenuation_distance_ = 0.75f;
        material.attenuation_color_    = {0.8f, 0.5f, 0.2f};
    }
    const auto mesh = scene.CreateChild<Mesh>(ProgramPlane(0.8f, 0.6f), MeshMaterial{material});
    Renderer   renderer;
    renderer.SetSize(4, 4);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = tracer;
    const auto capture         = [&](float factor, std::shared_ptr<const Texture> map = {}) {
        material.diffuse_roughness_     = factor;
        material.diffuse_roughness_map_ = std::move(map);
        mesh->SetMaterial(MeshMaterial{material});
        const auto frame = renderer.Render(scene, camera);
        if (!frame || frame.backend_ != tracer || frame.linear_pixels_.size() != 16 ||
            frame.gpu_integration_ != (tracer != TraceBackend::CPU) ||
            (!renderer.options_.allow_bindless_ && frame.bindless_texture_count_)) {
            throw std::runtime_error("Invalid diffuse roughness map frame: " + frame.error_);
        }
        const auto pixel = frame.linear_pixels_.at(5);
        return glm::vec3{pixel.r_, pixel.g_, pixel.b_};
    };
    /*
     * The factor intentionally exceeds one. Clamping it before reading
     * red would produce a quarter-width lobe instead of half width.
     */
    const auto half                   = capture(0.5f);
    const auto full                   = capture(1.f);
    const auto low                    = Texture::FromRgba16f({1, 1}, {0x3400, 0x3c00, 0, 0x3a00});
    const auto high                   = Texture::FromRgba16f({1, 1}, {0x3800, 0x3c00, 0, 0x3a00});
    const auto mapped                 = capture(2.f, low);
    const auto replaced               = capture(2.f, high);
    renderer.options_.allow_bindless_ = false;
    const auto packed                 = capture(2.f, low);
    if (transmitting) {
        material.attenuation_color_ = {0.8f, 0.5f, 1.f};
        if (glm::distance(half, capture(0.5f)) > 1.e-5f) {
            throw std::runtime_error("Extinction changed the entry surface width");
        }
    }
    if (!(glm::distance(half, full) > 0.001f && glm::distance(half, mapped) < 1.e-5f &&
          glm::distance(full, replaced) < 1.e-5f && glm::distance(half, packed) < 1.e-5f)) {
        throw std::runtime_error("Diffuse roughness map disagrees with uniform control");
    }
}

/**
 * @brief Compare independent diffuse and specular widths on inclined panels.
 * @param directory Packet and image destination.
 * @param backend Raster backend, or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Select the native Dawn raster backend.
 * @param angle Optional library directory for GLES.
 * @param probe Select the light sources and glass parameters.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteRoughnessAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    WidthProbe                   probe) {
    const bool transmitting = probe != WidthProbe::OPAQUE;
    const bool backlit      = probe == WidthProbe::BACKLIT;
    if (!webGpu && backend == Backend::AUTOMATIC) {
        CheckDiffuseWidthMap(tracer, transmitting);
    }
    std::shared_ptr<Mesh> last;
    Scene                 scene;
    nlohmann::json        tiles = nlohmann::json::array();
    const auto            sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0, 0, 1);
    /*
     * The scene keeps these optional controls alive through every capture.
     */
    std::array<DirectionalLight*, 2> sources{};
    if (backlit) {
        /*
         * The front source keeps both roughness controls observable.
         * The second source exercises the transmitted GGX Jacobian.
         */
        const auto rear = scene.CreateChild<DirectionalLight>(Color{0.4f, 0.7f, 1.f}, 0.25f);
        rear->position_.Set(0, 0, -1);
        rear->cast_shadow_ = false;
        sources            = {sun.get(), rear.get()};
    }
    sun->cast_shadow_      = false;
    scene.shadows_enabled_ = false;
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    for (unsigned row = 0; row < kProgramCosines.size(); ++row) {
        const auto  cosine = kProgramCosines[row];
        const auto  sine   = std::sqrt(1.f - cosine * cosine);
        const auto  plane  = ProgramPlane(sine, cosine);
        ShaderGraph graph;
        const auto  root = graph.PrincipledNode(Color{0.7f, 0.38f, 0.15f}, 0.5f, 0.f);
        if (transmitting) {
            graph.Set(root, "transmission", 0.375f);
        }
        if (backlit) {
            graph.Set(root, "specularTint", Color{0.875f, 0.5f, 0.25f});
            graph.Set(root, "specular", 0.25f);
        }
        const auto cell = [&](const char* name, ShaderNodeId node) {
            const auto mesh = scene.CreateChild<Mesh>(plane, graph.Compile(node));
            const auto col  = unsigned(tiles.size() % kColumns);
            last            = mesh;
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {   "node", transmitting ? "transmissionWidth" : "roughness"},
                {"backlit",                                          backlit},
                { "socket",                                             name},
                {  "point",                              {sine, 0.f, cosine}},
                {      "x",                                      col * kTile},
                {      "y",                                      row * kTile}
            });
        };
        /*
         * Earlier publications must survive edits to both links and constants.
         * Every row uses the same graph sequence and a different normal.
         */
        graph.Set(root, "diffuseRoughness", 0.f);
        cell("smooth", root);
        graph.Set(root, "diffuseRoughness", 1.f);
        cell("rough", root);
        const auto path    = graph.LightPath();
        const auto dot     = graph.NormalDot(graph.Geometry().normal_);
        const auto inverse = graph.Math("SUBTRACT", 1.f, dot);
        graph.Connect(path, root, "diffuseRoughness");
        cell("camera", root);
        graph.Connect(dot, root, "diffuseRoughness");
        cell("normal", root);
        graph.Connect(inverse, root, "roughness");
        cell("opposite", root);
        graph.Connect(dot, root, "roughness");
        cell("shared", root);
        const auto first  = graph.ImageTexture(SignalImage(false, false), graph.Uv());
        const auto second = graph.ImageTexture(SignalImage(false, true), graph.Uv());
        const auto alpha  = graph.Output(first, "alpha");
        const auto red    = graph.SplitRgb(first)[0];
        const auto other  = graph.Output(second, "alpha");
        const auto gain   = graph.Multiply(alpha, path);
        const auto gloss  = graph.Math("MULTIPLY_ADD", other, 0.5f, 0.25f);
        graph.Disconnect(root, "roughness");
        graph.Set(root, "roughness", 0.5f);
        graph.Connect(alpha, root, "diffuseRoughness");
        cell("alpha", root);
        graph.Connect(red, root, "diffuseRoughness");
        cell("red", root);
        graph.Connect(gain, root, "diffuseRoughness");
        cell("alphaPath", root);
        graph.Connect(graph.Multiply(gloss, path), root, "roughness");
        cell("twoImages", root);
        graph.Connect(graph.Math("MULTIPLY_ADD", red, 2.f, -0.25f), root, "diffuseRoughness");
        cell("clamp", root);
        graph.Connect(graph.Multiply(red, dot), root, "diffuseRoughness");
        /*
         * The uniform alloy matches the normal in the third row only.
         * Follow both controls with a texture and a shared branch.
         */
        if (transmitting) {
            graph.Set(root, "metalness", 0.75f);
        }
        cell(transmitting ? "fixedMetal" : "redNormal", root);
        if (transmitting) {
            graph.Connect(dot, root, "metalness");
        } else {
            graph.Connect(graph.Math("MULTIPLY_ADD", alpha, 0.5f, 0.25f), root, "roughness");
        }
        cell(transmitting ? "normalMetal" : "sameImage", root);
        if (transmitting) {
            graph.Connect(other, root, "metalness");
        }
        graph.Connect(first, root, "baseColor");
        cell(transmitting ? "texturedMetal" : "tinted", root);
        cell("layer", graph.MixShader(root, graph.DiffuseNode(Color{0.1f, 0.5f, 0.2f}), other));
        if (transmitting) {
            graph.Disconnect(root, "metalness");
            graph.Set(root, "metalness", 0.f);
        }
        graph.Disconnect(root, "baseColor");
        graph.Disconnect(root, "roughness");
        graph.Disconnect(root, "diffuseRoughness");
        graph.Set(root, "baseColor", Color{0.7f, 0.38f, 0.15f});
        graph.Set(root, "roughness", 0.5f);
        graph.Set(root, "diffuseRoughness", 0.f);
        cell("restored", root);
    }
    /*
     * Edit a sampler-driven GGX width on the final panel, then swap the
     * entire graph. The diffuse input shares the source texture but is
     * pruned from the forward variant. Earlier frames must stay immutable.
     */
    const auto  original = last->GetMaterial();
    ShaderGraph editor;
    const auto  declare = [transmitting](ShaderGraph& graph) {
        const auto image = graph.ImageTexture(SignalImage(false, true), graph.Uv());
        const auto alpha = graph.Output(image, "alpha");
        const auto width = graph.Math("MULTIPLY_ADD", alpha, 0.25f, 0.6f);
        const auto node  = graph.PrincipledNode(Color{0.7f, 0.38f, 0.15f}, width);
        if (transmitting) {
            graph.Set(node, "transmission", 0.375f);
            graph.Connect(alpha, node, "metalness");
        }
        graph.Connect(graph.SplitRgb(image)[0], node, "diffuseRoughness");
        return std::pair{node, width};
    };
    const auto [node, width] = declare(editor);
    const auto edit          = [&](unsigned phase) {
        if (phase == 3) {
            last->SetMaterial(original);
        } else if (phase == 2) {
            ShaderGraph replacement;
            const auto  other = declare(replacement);
            last->SetMaterial(replacement.Compile(other.first));
        } else {
            editor.Set(width, "c", phase == 0 ? 0.1f : 0.6f);
            last->SetMaterial(editor.Compile(node));
        }
    };
    WriteAuditFrames(
        scene,
        tiles,
        directory,
        backend,
        angle,
        0,
        tracer,
        false,
        webGpu,
        nullptr,
        edit,
        kTile,
        0,
        std::span{sources}.first(backlit ? 2u : 0u));
}

/**
 * @brief Evaluate forward pixel centers independently of vertex packing and output conversion.
 * @param material Same snapshot as the corresponding atlas mesh.
 * @param normal Analytic unit normal before device-specific interpolation.
 * @param pixels Full RGBA control frame in scanline order.
 * @param col Tile column.
 * @param row Tile row.
 * @throws std::runtime_error If a color signal unexpectedly disappeared during compilation.
 */
static void SampleColorCenters(
    const MeshMaterial&  material,
    glm::vec3            normal,
    std::span<glm::vec4> pixels,
    unsigned             col,
    unsigned             row) {
    const auto*                                     surface  = material.Standard();
    std::size_t                                     implicit = 0;
    std::span<const std::shared_ptr<const Texture>> views;
    if (surface && surface->closures_) {
        const auto& leaves = surface->closures_->leaves_;
        if (leaves.size() != 1 || leaves.front().weight_ != 1.f) {
            throw std::runtime_error("Expected one unweighted emitting surface");
        }
        views    = surface->closures_->masks_;
        implicit = std::min(views.size(), surface->closures_->static_mask_count_);
        surface  = leaves.front().material_.Standard();
    }
    std::vector<glm::vec4> samples(implicit);
    if (!surface || !surface->view_response_ ||
        !surface->view_response_->programs_[Detail::ViewResponse::EMISSION]) {
        throw std::runtime_error("Missing dynamic color program at a raster sample");
    }
    Detail::ShadingPoint point;
    point.normal_ = normal;
    for (unsigned y = 0; y < kTile; ++y) {
        for (unsigned x = 0; x < kTile; ++x) {
            point.uv_ = (glm::vec2{x, y} + 0.5f) / float(kTile);
            for (std::size_t i = 0; i < implicit; ++i) {
                samples[i] = Detail::SampleMaterialTexture(*views[i], point.uv_);
            }
            const auto rgb = surface->view_response_->Evaluate(
                Detail::ViewResponse::EMISSION,
                normal,
                {0, 0, 1},
                true,
                1.f,
                {},
                {},
                point,
                samples,
                views);
            pixels[(row * kTile + y) * kColumns * kTile + col * kTile + x] = glm::vec4{rgb, 1.f};
        }
    }
}

/**
 * @brief Replay the main image grid with diagnostic materials and the original camera rays.
 * @param path Destination of tightly packed scene-linear RGBA floats.
 * @param scene Original tilted atlas with the selected lookup routed to emission.
 * @param meshCount Number of fixed-size tiles in complete rows.
 * @param tracer Device used by the primary capture.
 * @throws std::runtime_error If the requested renderer does not return a complete sample grid.
 * @throws std::ios_base::failure If the diagnostic image cannot be recorded.
 */
static void CaptureImageControl(
    const std::filesystem::path& path,
    Scene&                       scene,
    std::size_t                  meshCount,
    TraceBackend                 tracer) {
    /*
     * Match WriteAuditFrames for image programs, including zero secondary bounces.
     */
    const unsigned     rows = static_cast<unsigned>(meshCount) / kColumns;
    OrthographicCamera camera{0, float(kColumns), 0, -float(rows)};
    camera.position_.Set(0, 0, 4);
    Renderer renderer;
    renderer.SetSize(kTile * kColumns, kTile * rows);
    renderer.SetSampling(128, 0);
    renderer.options_.backend_ = tracer;
    const auto frame           = renderer.Render(scene, camera);
    if (!frame || frame.backend_ != tracer ||
        frame.gpu_integration_ != (tracer != TraceBackend::CPU) ||
        frame.linear_pixels_.size() != meshCount * kTile * kTile) {
        throw std::runtime_error("Incomplete image sampling control");
    }
    std::ofstream control;
    control.exceptions(std::ios::failbit | std::ios::badbit);
    control.open(path, std::ios::binary);
    control.write(
        reinterpret_cast<const char*>(frame.linear_pixels_.data()),
        frame.linear_pixels_.size() * sizeof(Color));
    control.close();
}

/**
 * @brief Repeat the same path samples using one bit per RGB channel to identify the chosen texel.
 * @param directory Folder containing the unmodified native image and reference packet.
 * @param scene Original tilted atlas, reused after the primary capture.
 * @param meshes Tile meshes in the same order as the material programs.
 * @param tracer Selected device for both captures.
 * @throws std::runtime_error If the requested renderer does not return a complete sample grid.
 * @throws std::ios_base::failure If the diagnostic image cannot be recorded.
 */
static void CaptureTexelMarkers(
    const std::filesystem::path&           directory,
    Scene&                                 scene,
    std::span<const std::shared_ptr<Mesh>> meshes,
    TraceBackend                           tracer) {
    /*
     * Point filtering on a four by two image has eight outcomes. The
     * first two channels encode the column, the last one encodes the row.
     */
    std::vector<std::uint16_t> words;
    for (unsigned i = 0; i < 8; ++i) {
        for (const auto bit : {1u, 2u, 4u}) {
            words.push_back(glm::packHalf1x16(float((i & bit) != 0)));
        }
        words.push_back(glm::packHalf1x16(1.f));
    }
    const auto  sampler = SignalImage(false, false)->Sampling();
    ShaderGraph graph;
    const auto  image = graph.ImageTexture(Texture::FromRgba16f({4, 2}, std::move(words), sampler));
    graph.Connect(graph.Uv(), image, "vector");
    const auto marker = graph.Emission(graph.Gamma(image, graph.LightPath()));
    for (const auto& mesh : meshes) {
        mesh->SetMaterial(marker);
    }
    CaptureImageControl(directory / "texel-native.bin", scene, meshes.size(), tracer);
}

/**
 * @brief Capture tilted color programs with a shared camera and pixel footprint.
 * @param directory Existing destination for the scene, graph records and raw frame.
 * @param backend Forward device or automatic for a tracing run.
 * @param tracer Required path device, ignored for rasterization.
 * @param webGpu Select the native Dawn forward renderer and its presentation transform.
 * @param angle Optional ANGLE library directory for GLES.
 * @param generate Graph factory selecting the fixture and its reference controls.
 * @throws std::exception On a failed publication, render, pipeline check or file write.
 */
static void WriteSignalGrid(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    MeshMaterial (*generate)(unsigned)) {
    /*
     * Each block covers 16 seeds at four angles. Rebuild the same pool
     * independently at every pose to catch nondeterministic publication.
     */
    constexpr unsigned kSeeds = 64;
    static_assert(kSeeds % kColumns == 0);
    nlohmann::json tiles = nlohmann::json::array();
    Scene          scene;
    const bool     lit         = generate == ImageLitProgram;
    const bool     controls    = !lit && (webGpu || backend != Backend::AUTOMATIC);
    const bool     handles     = generate == CurveHandleProgram;
    const bool     curves      = handles || generate == CurveProgram;
    const bool     images      = generate != ColorProgram && !curves;
    const bool     traceImages = images && !webGpu && backend == Backend::AUTOMATIC;
    const auto*    family      = lit       ? "imageLit"
                                 : images  ? "imageSignal"
                                 : handles ? "curveHandleProgram"
                                 : curves  ? "curveProgram"
                                           : "colorProgram";
    const auto*    label       = lit                          ? "lit-"
                                 : generate == ImageUvProgram ? "lookup-"
                                 : images                     ? "image-"
                                 : handles                    ? "handle-"
                                 : curves                     ? "curve-"
                                                              : "color-";
    if (lit) {
        /*
         * Parallel camera and light rays prevent adjacent inclined panels
         * from occluding one another. The highlight still moves with tilt.
         */
        const auto sun = scene.CreateChild<DirectionalLight>(Color{1.f, 1.f, 1.f}, 2.f);
        sun->position_.Set(0.f, 0.f, 1.f);
        sun->cast_shadow_      = false;
        scene.shadows_enabled_ = false;
        scene.SetScreenSpaceIndirectLight(std::nullopt);
        scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene.SetScreenSpaceReflections(std::nullopt);
    }
    std::vector<std::shared_ptr<Mesh>> markers;
    std::vector<glm::vec4> centers(controls ? kSeeds * kProgramCosines.size() * kTile * kTile : 0);
    for (unsigned row = 0; row < kSeeds / kColumns * kProgramCosines.size(); ++row) {
        const auto base   = unsigned(row / kProgramCosines.size()) * kColumns;
        const auto cosine = kProgramCosines[row % kProgramCosines.size()];
        const auto sine   = std::sqrt(1.f - cosine * cosine);
        const auto plane  = ProgramPlane(sine, cosine);
        for (unsigned col = 0; col < kColumns; ++col) {
            const auto seed     = base + col;
            const auto material = generate(seed);
            if (controls) {
                SampleColorCenters(material, {sine, 0, cosine}, centers, col, row);
            }
            const auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
            if (traceImages) {
                markers.push_back(mesh);
            }
            tiles.push_back({
                {  "node",                       family},
                {"socket", label + std::to_string(seed)},
                { "point",          {sine, 0.f, cosine}},
                {     "x",                  col * kTile},
                {     "y",                  row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
    if (traceImages && (lit || generate == ImageUvProgram)) {
        /*
         * A block contains the same seeds in each tilted row. Keep the original
         * meshes in place so intersections match the blended or lit surface.
         */
        for (const auto stage : {LookupOutput::FIRST, LookupOutput::SECOND}) {
            for (std::size_t i = 0; i < markers.size(); ++i) {
                const auto block = i / kColumns / kProgramCosines.size();
                const auto seed  = static_cast<unsigned>(block * kColumns + i % kColumns);
                markers[i]->SetMaterial(LookupStage(seed, stage));
            }
            const auto* file =
                stage == LookupOutput::FIRST ? "first-native.bin" : "second-native.bin";
            CaptureImageControl(directory / file, scene, markers.size(), tracer);
        }
    } else if (traceImages) {
        CaptureTexelMarkers(directory, scene, markers, tracer);
    }
    if (controls) {
        static_assert(sizeof(glm::vec4) == 4 * sizeof(float));
        std::ofstream control;
        control.exceptions(std::ios::failbit | std::ios::badbit);
        control.open(directory / "centers.bin", std::ios::binary);
        control.write(
            reinterpret_cast<const char*>(centers.data()), centers.size() * sizeof(glm::vec4));
        control.close();
    }
}

/**
 * @brief Freeze a spatial color correction atlas for independent Blender evaluation.
 * @param directory Existing destination for the scene, graph records and raw frame.
 * @param backend Forward device or automatic for a tracing run.
 * @param tracer Required path device, ignored for rasterization.
 * @param webGpu Select the native Dawn forward renderer and its presentation transform.
 * @param angle Optional ANGLE library directory for GLES.
 * @param fixture Select the control points, handle schedule and extension mode.
 * @throws std::exception On a failed publication, render, pipeline check or file write.
 */
void WriteColorAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    CurveFixture                 fixture) {
    /*
     * A distinct factory gives each capture its own tile identity and labels.
     */
    const auto generate = fixture == CurveFixture::HANDLES    ? CurveHandleProgram
                          : fixture == CurveFixture::OFF_GRID ? CurveProgram
                                                              : ColorProgram;
    WriteSignalGrid(directory, backend, tracer, webGpu, angle, generate);
}

/**
 * @brief Freeze the same sampled graphs used by the live material replacement sequence.
 * @param directory Existing destination for the scene, graph records and raw frame.
 * @param backend Forward device or automatic for a tracing run.
 * @param tracer Required path device, ignored for rasterization.
 * @param webGpu Select the native Dawn forward renderer and its presentation transform.
 * @param angle Optional ANGLE library directory for GLES.
 * @param generate Image graph factory shared with the live benchmark.
 * @throws std::exception On a failed publication, render, pipeline check or file write.
 */
void WriteImageSignalAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    MeshMaterial (*generate)(unsigned)) {
    WriteSignalGrid(directory, backend, tracer, webGpu, angle, generate);
}

/**
 * @brief Use tilted geometry to change incidence without injecting a normal into the graph.
 * @param directory Output directory for the frozen graph, geometry and native frame.
 * @param backend Requested forward backend, or automatic for a path run.
 * @param tracer Explicit path device, ignored for forward shading.
 * @param webGpu Use native Dawn and its sRGB presentation transform.
 * @param angle Optional ANGLE library directory.
 * @param randomize Replace the isolated probes with seeded cross-domain compositions.
 */
void WriteProgramAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         randomize) {
    nlohmann::json tiles = nlohmann::json::array();
    Scene          scene;
    /*
     * Retain existing coordinates for arithmetic probes. Append a complete
     * row of Light Path graphs at each incidence angle.
     */
    const auto catalog = nlohmann::json::parse(ShaderGraph::Catalog());
    const auto math =
        catalog.at("math").at("properties").at("operation").get<std::vector<std::string>>();
    const auto vectors =
        catalog.at("vectorMath").at("properties").at("operation").get<std::vector<std::string>>();
    auto operations = math;
    operations.insert(
        operations.end(),
        {"deep", "wide", "alias", "negativePower", "zeroDivisors", "zeroWidth", "clamped"});
    const auto compositions = operations.size();
    operations.insert(
        operations.end(),
        {"rampLinear",
         "rampSmooth",
         "rampStep",
         "rampAlpha",
         "mixThenMath",
         "mapRange",
         "smoother",
         "clampBounds",
         "mixFactors",
         "colorCycle",
         "varyingTint",
         "jointRadiance",
         "inverted",
         "levels",
         "squeeze",
         "luminance",
         "colorProduct",
         "splitVector"});
    const auto vectorStart = operations.size();
    operations.insert(operations.end(), vectors.begin(), vectors.end());
    const auto pathStart = operations.size();
    for (const auto& [socket, domain] : catalog.at("lightPath").at("outputs").items()) {
        operations.push_back(socket);
    }
    operations.push_back("pathFacing");
    if (operations.size() != 7 * kColumns) {
        throw std::logic_error(
            "Update the four-pose scalar audit when the operation catalog changes");
    }
    for (unsigned row = 0; row < 8 * kProgramCosines.size(); ++row) {
        const unsigned group = row / kProgramCosines.size();
        const float    c     = kProgramCosines[row % kProgramCosines.size()];
        const float    s     = std::sqrt(1.f - c * c);
        const auto     plane = ProgramPlane(s, c);
        for (unsigned seed = 0; seed < kColumns; ++seed) {
            ShaderGraph    graph;
            const unsigned id       = group * kColumns + seed;
            const auto     name     = randomize    ? "random" + std::to_string(id)
                                      : group == 0 ? "seed" + std::to_string(seed)
                                                   : operations[(group - 1) * kColumns + seed];
            const auto     offset   = group == 0 ? 0u : (group - 1) * kColumns + seed;
            const auto     material = randomize             ? RandomProgram(graph, id)
                                      : group == 0          ? ProgramProbe(graph, seed, c)
                                      : offset >= pathStart ? LightPathProbe(graph, name)
                                      : offset < compositions
                                          ? ArithmeticProbe(graph, name)
                                          : CompositionProbe(graph, name, offset >= vectorStart);
            const auto     mesh     = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(seed) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",
                 randomize               ? "random"
                 : group == 0            ? "graph"
                 : offset >= pathStart   ? "lightPath"
                 : offset < compositions ? "math"
                 : offset < vectorStart  ? "composition"
                 : "vectorMath"                        },
                {"socket",                         name},
                { "point",                  {s, 0.f, c}},
                {     "x",                 seed * kTile},
                {     "y",                  row * kTile}
            });
        }
    }
    WriteAuditFrames(scene, tiles, directory, backend, angle, 0, tracer, false, webGpu);
}

/**
 * @brief Produce a fixed-size batch of connected scalar and vector operation pairs.
 * @param directory Destination for the native frame, scene and per-tile audit metadata.
 * @param backend Forward device, or automatic to select tracing or Dawn.
 * @param tracer Required device for a path capture.
 * @param webGpu Use the native Dawn forward renderer.
 * @param angle Optional path to the GLES libraries.
 * @param batch Zero-based index of the 128-program batch.
 * @throws std::out_of_range For a batch outside the two-order schedule.
 * @throws std::exception For an invalid catalog, graph, capture or file operation.
 */
void WriteRandomPairsAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    unsigned                     batch) {
    /*
     * The two catalog sizes are coprime. Taking the same seed modulo each
     * size visits every ordered pair exactly once in the first 1,230 seeds.
     * Adding 1,230 flips bit one, reversing the edge between the same two
     * operations. The final 100 seeds vary the wiring and the UV again.
     */
    constexpr unsigned kGroups     = 8;
    constexpr unsigned kBatchSize  = kGroups * kColumns;
    constexpr unsigned kBatchCount = (2 * 41 * 30 + kBatchSize - 1) / kBatchSize;
    if (batch >= kBatchCount) {
        throw std::out_of_range("Random operation pair batch must be in [0, 19]");
    }

    /*
     * Compile each graph once, then share its snapshot across the four
     * poses. Keep packet order identical to the row-major tile inventory.
     */
    Scene scene;
    auto  tiles = nlohmann::json::array();
    for (unsigned group = 0; group < kGroups; ++group) {
        std::array<MeshMaterial, kColumns>   materials;
        std::array<nlohmann::json, kColumns> metadata;
        std::array<Vec2, kColumns>           coordinates;
        for (unsigned col = 0; col < kColumns; ++col) {
            /*
             * A separate random stream keeps the UV stable when graph wiring
             * changes. Binary fractions in the open unit interval prevent
             * wrap seams and are exact at all four corners of every tile.
             */
            const unsigned   seed = batch * kBatchSize + group * kColumns + col;
            std::minstd_rand random{seed + 19013};
            const float      u = float(2 * (random() % 128) + 1) / 256.f;
            const float      v = float(2 * (random() % 128) + 1) / 256.f;
            coordinates[col]   = {u, v};
            metadata[col]      = {
                {  "node",                        "random"},
                {"socket", "random" + std::to_string(seed)},
                {    "uv",                          {u, v}},
                {     "x",                     col * kTile}
            };
            ShaderGraph graph;
            materials[col] = ComposeRandomProgram(graph, seed, 0.f, &metadata[col]);
        }
        for (unsigned pose = 0; pose < kProgramCosines.size(); ++pose) {
            const unsigned row    = group * kProgramCosines.size() + pose;
            const float    cosine = kProgramCosines[pose];
            const float    sine   = std::sqrt(1.f - cosine * cosine);
            for (unsigned col = 0; col < kColumns; ++col) {
                const auto plane = ProgramPlane(sine, cosine, coordinates[col]);
                const auto mesh  = scene.CreateChild<Mesh>(plane, materials[col]);
                mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0);
                auto tile     = metadata[col];
                tile["point"] = {sine, 0.f, cosine};
                tile["y"]     = row * kTile;
                tiles.push_back(std::move(tile));
            }
        }
    }

    /*
     * Each tile has spatially constant shader inputs. One camera sample
     * avoids contaminating the result with a neighboring graph's radiance.
     */
    WriteAuditFrames(
        scene, tiles, directory, backend, angle, 0, tracer, false, webGpu, nullptr, {}, kTile, 1);
}

/**
 * @brief Send explicit Z-up directions to the native and reference daylight nodes.
 * @param scene Atlas receiving one emissive plane per probe.
 * @param tiles Capture data in the same order as the planes.
 * @throws std::exception If any sky parameter, socket or material is invalid.
 */
static void AppendPreethamCases(Scene& scene, nlohmann::json& tiles) {
    /*
     * The same radiometric gain reaches the emission node in both engines.
     * Keep solar highlights inside the normalized forward color attachment.
     */
    constexpr float kStrength = 0.25f;
    const auto      submit    = [&](const std::string&              label,
                            glm::vec3                       sun,
                            float                           turbidity,
                            const std::array<glm::vec3, 3>& directions) {
        for (const auto point : directions) {
            ShaderGraph graph;
            ShaderLink  color;
            if (label.empty()) {
                /*
                 * The unconfigured node must use Preetham even when the
                 * reference host creates its node with a different sky model.
                 */
                const auto node = graph.Add(NodeKind::SKY_TEXTURE);
                SetPoint(graph, node, "vector", point);
                color = graph.Output(node, "color");
            } else {
                color = graph.SkyTexture(sun, turbidity, graph.Xyz(point.x, point.y, point.z));
                graph.SetProperty(color.first, "skyType", std::string{"PREETHAM"});
            }
            const auto index = static_cast<unsigned>(tiles.size());
            const auto mesh  = scene.CreateChild<Mesh>(
                std::make_shared<PlaneGeometry>(1, 1), graph.Emission(color, kStrength));
            mesh->position_.Set(float(index % kColumns) + 0.5f, -float(index / kColumns) - 0.5f, 0);
            tiles.push_back({
                {        "node",                "skyTexture"},
                {      "socket",                     "color"},
                {     "variant",                       label},
                {     "skyType",                  "PREETHAM"},
                {"sunDirection",       {sun.x, sun.y, sun.z}},
                {   "turbidity",                   turbidity},
                {    "strength",                   kStrength},
                {       "point", {point.x, point.y, point.z}},
                {           "x",  (index % kColumns) * kTile},
                {           "y",  (index / kColumns) * kTile}
            });
        }
    };

    /*
     * Start at the solar zenith, the horizon and a lower-hemisphere sample.
     * A tilted sun exposes the distinct path and raster elevation conventions
     * for collinear vectors with different lengths. The hazy case straddles
     * the horizon while retaining the original angle to the sun.
     */
    submit(
        "",
        glm::vec3(0, 0, 1),
        2.2f,
        {
            glm::vec3{   0, 0,     1},
            glm::vec3{   1, 0,     0},
            glm::vec3{0.6f, 0, -0.8f}
    });
    submit(
        "PREETHAM.OBLIQUE",
        glm::vec3(0.8f, 0, 0.6f),
        3.75f,
        {
            glm::vec3{ 0.6f, 0, 0.8f},
            glm::vec3{ 1.2f, 0, 1.6f},
            glm::vec3{-0.6f, 0, 0.8f}
    });
    submit(
        "PREETHAM.HAZE",
        glm::vec3(0, -0.96f, 0.28f),
        5.5f,
        {
            glm::vec3{-0.25f, -1,  0.01f},
            glm::vec3{-0.25f, -1, -0.01f},
            glm::vec3{     0,  1,  -0.5f}
    });
}

/**
 * @brief Render an orthographic atlas and record every input, socket and tile location.
 * @param directory Existing private directory for this run.
 * @param backend Explicit realtime device, or AUTOMATIC to audit the selected path integrator.
 * @param angle Optional ANGLE driver directory for GLES.
 * @param bounces Number of indirect scattering events allowed in the comparison.
 * @param tracer Required tracing backend for path-integrated comparisons.
 * @param webGpu Use the native Dawn forward renderer for the atlas and world tiles.
 * @throws std::exception For a shader, capture or file error.
 */
void WriteNodeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    const std::filesystem::path& angle,
    int                          bounces,
    TraceBackend                 tracer,
    bool                         webGpu) {
    const auto     catalog = nlohmann::json::parse(ShaderGraph::Catalog());
    nlohmann::json tiles   = nlohmann::json::array();
    Scene          scene;
    /*
     * Opaque backgrounds otherwise enable the high quality preset's FXAA.
     * Compare unfiltered shader outputs on all devices, including thin edges.
     */
    scene.SetPostEffects({});
    scene.background_ = Color{0.07f, 0.11f, 0.15f, 1};
    const auto sun    = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0.5f, 0.35f, 1.f);
    const auto appendNode =
        [&](const std::string& type, const nlohmann::json& schema, bool generated = false) {
            auto outputs = schema.at("outputs");
            if (type == "output") {
                outputs["surface"] = "surface";
            }
            for (const auto& [socket, domain] : outputs.items()) {
                if (type == "coordinates" && (socket == "generated") != generated) {
                    continue;
                }
                for (const auto point : kPoints) {
                    const auto index = static_cast<unsigned>(tiles.size());
                    if (domain == "world") {
                        tiles.push_back({
                            {    "node",                        type},
                            {  "socket",                      socket},
                            {   "point", {point.x, point.y, point.z}},
                            {"strength",              0.5f + point.y},
                            {       "x",  (index % kColumns) * kTile},
                            {       "y",  (index / kColumns) * kTile}
                        });
                        continue;
                    }
                    const auto plane = std::make_shared<PlaneGeometry>(1, 1);
                    /*
                     * Numeric UV probes read a constant barycentric attribute. Normal
                     * reconstruction needs the original nondegenerate UV derivatives.
                     */
                    if (type == "vertexColor" || type == "attribute") {
                        std::array<Color, 4> colors;
                        colors.fill({point.x, point.y, point.z, point.y});
                        plane->SetColors(colors);
                    }
                    if (type == "coordinates" || type == "uvMap") {
                        for (auto& vertex : plane->EditVertices()) {
                            vertex.uv_ = {point.x, point.y};
                        }
                        plane->MarkNeedsUpdate();
                    }
                    const auto mesh =
                        scene.CreateChild<Mesh>(plane, Sample(type, schema, socket, point));
                    if (type == "objectInfo") {
                        mesh->name_                     = "ObjectProbe" + std::to_string(index);
                        mesh->object_color_             = {point.x, point.y, point.z, point.y};
                        mesh->pass_index_               = 1 + index % 13;
                        mesh->GetMaterial().pass_index_ = 2 + index % 11;
                        mesh->GetMaterial().MarkNeedsUpdate();
                    }
                    mesh->position_.Set(
                        float(index % kColumns) + 0.5f, -float(index / kColumns) - 0.5f, 0);
                    tiles.push_back({
                        {  "node",                        type},
                        {"socket",                      socket},
                        { "point", {point.x, point.y, point.z}},
                        {     "x",  (index % kColumns) * kTile},
                        {     "y",  (index / kColumns) * kTile}
                    });
                }
            }
        };

    /*
     * Retain the pixel coordinates of the original atlas, including the
     * noise and photometry probes. Moving a tile changes spatial sampling
     * and the screen-space dithering pattern on the same device. Volume
     * closures require closed meshes. Portal checks need a second surface
     * behind the entry plane and an explicit world-space destination.
     */
    for (const auto& [type, schema] : catalog.items()) {
        if (type != "objectInfo" && type != "vectorTransform" && type != "displacement" &&
            type != "vectorDisplacement" && type != "tangent" && type != "attribute" &&
            type != "wireframe" && type != "toon" && type != "sheen" &&
            type != "volumeAbsorption" && type != "volumeScatter" && type != "volumeCoefficients" &&
            type != "principledVolume" && type != "rayPortal" && type != "skyTexture") {
            appendNode(type, schema);
        }
    }

    /*
     * Both engines evaluate the same signed field. The affine encoding keeps
     * the entire signal inside the normalized raster attachment. The verifier
     * reverses it before measuring errors in the original units.
     */
    AddNoiseCases([&](const std::string& label,
                      std::size_t,
                      glm::vec3         point,
                      ShaderGraph&      graph,
                      const ShaderLink& field) {
        const auto transform = graph.Add(
            NodeKind::VECTOR_MATH,
            {
                {"operation",    "MULTIPLY_ADD"},
                {   "vector",             field},
                {  "vectorB", glm::vec3{0.125f}},
                {  "vectorC",   glm::vec3{0.5f}}
        });
        const auto index = static_cast<unsigned>(tiles.size());
        const auto mesh  = scene.CreateChild<Mesh>(
            std::make_shared<PlaneGeometry>(1, 1), graph.Emission(ShaderLink{transform, "vector"}));
        mesh->position_.Set(float(index % kColumns) + 0.5f, -float(index / kColumns) - 0.5f, 0);
        tiles.push_back({
            {   "node",                     "noise"},
            { "socket",                field.second},
            {"variant",                       label},
            {  "point", {point.x, point.y, point.z}},
            {      "x",  (index % kColumns) * kTile},
            {      "y",  (index / kColumns) * kTile}
        });
    });
    const TextureCaseSink emitTexture = [&](const std::string& label,
                                            std::size_t,
                                            glm::vec3         point,
                                            ShaderGraph&      graph,
                                            const ShaderLink& field) {
        const auto index = static_cast<unsigned>(tiles.size());
        const auto mesh =
            scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1, 1), graph.Emission(field));
        mesh->position_.Set(float(index % kColumns) + 0.5f, -float(index / kColumns) - 0.5f, 0);
        tiles.push_back({
            {   "node", graph.Get(field.first).type_},
            { "socket",                 field.second},
            {"variant",                        label},
            {  "point",  {point.x, point.y, point.z}},
            {      "x",   (index % kColumns) * kTile},
            {      "y",   (index / kColumns) * kTile}
        });
    };
    AddEnvironmentCases(emitTexture);
    AddIesCases(emitTexture);
    appendNode("objectInfo", catalog.at("objectInfo"));
    appendNode("vectorTransform", catalog.at("vectorTransform"));
    appendNode("displacement", catalog.at("displacement"));
    appendNode("vectorDisplacement", catalog.at("vectorDisplacement"));
    appendNode("tangent", catalog.at("tangent"));
    appendNode("attribute", catalog.at("attribute"));

    /*
     * Sky-only frames fit in the unused end of the last row. Keep the
     * preceding surface samples at their original coordinates.
     */
    for (const auto variant : {"", "sharedAdd", "camera"}) {
        for (const auto point : kPoints) {
            const auto index = static_cast<unsigned>(tiles.size());
            tiles.push_back({
                {    "node",               "outputWorld"},
                {  "socket",                   "surface"},
                { "variant",                     variant},
                {   "point", {point.x, point.y, point.z}},
                {"strength",                        0.5f},
                {       "x",  (index % kColumns) * kTile},
                {       "y",  (index / kColumns) * kTile}
            });
        }
    }
    appendNode("wireframe", catalog.at("wireframe"));
    appendNode("toon", catalog.at("toon"));
    appendNode("sheen", catalog.at("sheen"));
    appendNode("coordinates", catalog.at("coordinates"), true);
    AppendPreethamCases(scene, tiles);
    WriteAuditFrames(scene, tiles, directory, backend, angle, bounces, tracer, true, webGpu);
}

/**
 * @brief Compare closed homogeneous slabs at normal incidence, with and without a BSDF.
 * @param directory Destination for the scene packet, native image and analytic samples.
 * @param backend Raster backend, or AUTOMATIC for tracing or Dawn.
 * @param tracer Requested integrator with no device fallback.
 * @param webGpu Select native Dawn forward rendering.
 * @param angle Optional directory containing the GLES libraries.
 * @param glass Include two refractive surface crossings.
 * @param playback Expand to 144 visible placements at 1280 by 720 for animation timing.
 * @throws std::runtime_error For a stale graph, wrong coefficient or incorrect device.
 */
void WriteVolumeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         glass,
    bool                         playback) {
    Scene scene;
    scene.SetPostEffects({});
    scene.background_           = Color{1, 1, 1, 1};
    nlohmann::json        tiles = nlohmann::json::array();
    ShaderGraph           graph;
    const auto            density = graph.Multiply(0.5f, 2.f);
    const auto            red     = graph.VolumeAbsorptionNode(Color{0.25f, 0.5f, 1.f}, density);
    const auto            blue    = graph.VolumeAbsorptionNode(Color{1.f, 0.75f, 0.125f}, 0.5f);
    const auto            mix     = graph.MixShader(red, blue, 0.25f);
    const auto            sum     = graph.AddShader(mix, red);
    std::shared_ptr<Mesh> last;
    if (glass) {
        graph.SetSurface(graph.RefractionNode(Color{1.f, 1.f, 1.f}, 0.f, 1.45f));
        /*
         * A uniform white world isolates the transmitted lobe on devices
         * with either screen or environment refraction.
         */
        const std::array<float, 6> white{1, 1, 1, 1, 1, 1};
        scene.environment_            = Environment::FromEquirectangular({2, 1}, white);
        scene.background_environment_ = scene.environment_;
    }
    /*
     * Every placement owns its published material. Editing the next column
     * must leave the previously submitted color, density and topology intact.
     */
    const unsigned tileSize = playback ? 80 : kTile;
    const unsigned rows     = playback ? 9 : 4;
    for (unsigned row = 0; row < rows; ++row) {
        const float thickness = 0.25f * float(playback ? row + 1 : (1u << row));
        const auto  box       = std::make_shared<BoxGeometry>(1.f, 1.f, thickness);
        for (unsigned col = 0; col < kColumns; ++col) {
            const float amount = (int(col % 8) - 1) * 0.5f;
            graph.Set(density, "value", 0.5f * amount);
            graph.SetVolume(col < 8 ? red : col < 12 ? mix : sum);
            const glm::vec3 primary  = glm::vec3{0.75f, 0.5f, 0.f} * std::max(0.f, amount);
            const auto      mixed    = 0.75f * primary + 0.125f * glm::vec3{0.f, 0.25f, 0.875f};
            const auto      sigma    = col < 8 ? primary : col < 12 ? mixed : mixed + primary;
            const auto      material = graph.Compile();
            const auto*     standard = material.Standard();
            if (!standard || standard->volume_only_ == glass ||
                glm::length(standard->volume_absorption_ - sigma) > 1e-6f) {
                throw std::runtime_error("Volume branch or linked coefficient was lost");
            }
            last = scene.CreateChild<Mesh>(box, material);
            last->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0.f);
            const auto expected = glm::exp(-sigma * thickness);
            tiles.push_back({
                {    "node",glass ? "volumeGlass" : "volumeAbsorption"                            },
                {  "socket",
                 col < 8    ? "volume"
                 : col < 12 ? "mix"
                 : "add"                                               },
                {   "point",            {thickness, amount, float(col)}},
                {"expected",       {expected.x, expected.y, expected.z}},
                {       "x",                             col * tileSize},
                {       "y",                             row * tileSize}
            });
        }
    }
    if (glass) {
        graph.ClearVolume();
        if (graph.Compile().Standard()->volume_absorption_ != glm::vec3{0}) {
            throw std::runtime_error("Disconnected volume affected the remaining BSDF");
        }
    }
    const auto edit = [&](unsigned phase) {
        if (phase == 2) {
            ShaderGraph replacement;
            if (glass) {
                replacement.SetSurface(replacement.RefractionNode(Color{1, 1, 1}, 0.f, 1.45f));
            }
            last->SetMaterial(replacement.VolumeAbsorption(Color{0.25f, 0.5f, 1.f}, 1.f));
            return;
        }
        graph.Set(density, "value", phase == 0 ? 0.f : phase == 1 ? 0.5f : 1.5f);
        graph.SetVolume(phase == 3 ? sum : red);
        last->SetMaterial(graph.Compile());
    };
    WriteAuditFrames(
        scene,
        tiles,
        directory,
        backend,
        angle,
        glass ? 2 : 0,
        tracer,
        false,
        webGpu,
        nullptr,
        edit,
        tileSize);
}

/**
 * @brief Trace camera misses and perfect mirror escapes through the same animated world.
 * @param directory Empty test directory for authored parameters and raw RGBA frames.
 * @param tracer Required path backend, without a device fallback.
 * @throws std::runtime_error On invalid capture, device substitution or a failed write.
 */
void WriteWorldAudit(const std::filesystem::path& directory, TraceBackend tracer) {
    /*
     * Both views use an orthographic lens. The oversized mirror has no
     * visible boundary, so all pixels exercise the same escape classification.
     */
    ShaderGraph graph;
    const auto  warm      = graph.BackgroundNode({1.5f, 0.25f, 0.125f});
    const auto  cool      = graph.BackgroundNode({0.125f, 0.5f, 2.f});
    const auto  incident  = graph.MixShader(warm, cool);
    const auto  cameraSky = graph.BackgroundNode();
    const auto  output = graph.WorldOutput(graph.MixShader(incident, cameraSky, graph.LightPath()));
    Scene       scene;
    const auto  mirror = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(8, 8), graph.Glossy({1, 1, 1}, 0.f));
    OrthographicCamera camera{-1, 1, 1, -1, 0.25f, 20};
    camera.position_.Set(0, 0, 4);
    Renderer renderer;
    renderer.SetSize(kTile, kTile);
    renderer.SetSampling(8, 1);
    renderer.options_.backend_     = tracer;
    renderer.options_.cpu_threads_ = 2;

    /*
     * Export the authored parameters only. The reference creates its own
     * background shaders and ray switch without reading the baked fields.
     */
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(directory / "native.bin", std::ios::binary);
    nlohmann::json inputs = nlohmann::json::array();
    for (unsigned i = 0; i < 12; ++i) {
        /*
         * The first eight inputs are exact binary fractions. The final
         * four also exercise intensities and weights below half precision.
         */
        const auto green             = float(i + 1) * 0.25f;
        const auto factor            = i < 8 ? float(i) * 0.125f : float(i - 7) * 0.18371f;
        scene.environment_intensity_ = i < 8 ? 1.f : float(i - 7) * 0.8731f;
        graph.Set(cameraSky, "color", Color{0.0625f, green, 0.25f});
        graph.Set(incident, "factor", factor);
        scene.SetWorld(graph.CompileWorld(output));
        inputs.push_back({
            {      "sky",      {0.0625f, green, 0.25f}},
            {   "factor",                       factor},
            {"intensity", scene.environment_intensity_}
        });
        for (const bool reflect : {false, true}) {
            mirror->visible_ = reflect;
            const auto frame = renderer.Render(scene, camera);
            if (!frame || frame.backend_ != tracer ||
                frame.gpu_integration_ != (tracer != TraceBackend::CPU) ||
                frame.linear_pixels_.size() != kTile * kTile) {
                throw std::runtime_error("Unexpected world ray frame " + frame.error_);
            }
            stream.write(
                reinterpret_cast<const char*>(frame.linear_pixels_.data()),
                kTile * kTile * sizeof(Color));
        }
    }
    stream.close();
    stream.open(directory / "world.json");
    stream << inputs;
    stream.close();
}

}
