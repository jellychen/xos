/**
 * @file node-audit.cc
 * @brief Evaluate every output using deterministic camera, geometry and material inputs.
 */

#include "node-audit.h"
#include "pattern-cases.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <array>
#include <chrono>
#include <fstream>
#include <random>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Number of independently authored points and pixels per test tile edge.
 */
constexpr unsigned   kColumns = 16, kTile = 8;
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
 */
static void WriteAuditFrames(
    Scene&                       scene,
    const nlohmann::json&        tiles,
    const std::filesystem::path& directory,
    Backend                      backend,
    const std::filesystem::path& angle,
    int                          bounces,
    TraceBackend                 tracer,
    bool                         worlds,
    bool                         webGpu = false,
    const Camera*                lens   = nullptr) {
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
    renderer.SetSize(kTile * kColumns, static_cast<int>(rows * kTile));
    const bool     realtime = webGpu || backend != Backend::AUTOMATIC;
    nlohmann::json timings;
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
            if (image.pixels_.size() != rows * kTile * kColumns * kTile * 4) {
                throw std::runtime_error("Unexpected audit framebuffer size");
            }
            if (!worlds) {
                const auto         builds  = target.ForwardPipelineBuildCount();
                constexpr unsigned kFrames = 60;
                const auto         begin   = Clock::now();
                for (unsigned frame = 0; frame < kFrames; ++frame) {
                    if (target.RenderToImage(scene, camera).pixels_ != image.pixels_) {
                        throw std::runtime_error("Unstable program atlas after warmup");
                    }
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
                unsigned expected = 1;
                if (tiles[0]["node"] == "refraction") {
                    /*
                     * Transmissive geometry requires a background pass plus
                     * a shaded pass. Metal specializes the independent maps,
                     * view expressions, fixed and layered surface records.
                     * GLES uses one transmissive program for the entire grid,
                     * including groups with zero transmission on the parent.
                     */
                    if (backend == Backend::METAL) {
                        expected = 8;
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
                    if (tiles[0]["node"] == "group") {
                        expected = 3;
                    } else if (
                        tiles[0]["node"] == "translucent" || tiles[0]["node"] == "toon" ||
                        tiles[0]["node"] == "metallic" || cameraGrid ||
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
                const bool shared =
                    webGpu ? prebuilt == 1 && builds == 1 : builds == prebuilt + expected;
                if (!shared || target.ForwardPipelineBuildCount() != builds) {
                    throw std::runtime_error(
                        "Unexpected number of graph pipelines, got " +
                        std::to_string(builds - prebuilt) + " new and " +
                        std::to_string(target.ForwardPipelineBuildCount() - builds) + " rebuilds");
                }
            }
            return image;
        };

        Image image;
        if (webGpu) {
#if defined(NXR_RENDER_HAS_DAWN)
            WebGpuRenderer target{int(kTile * kColumns), int(rows * kTile), 1};
            image = capture(target);
#else
            throw std::runtime_error("WebGPU program audit requires native Dawn");
#endif
        } else {
            RealtimeRenderer raster{
                int(kTile * kColumns),
                int(rows * kTile),
                {.backend_ = backend, .angle_library_directory_ = angle}
            };
            if (raster.GetBackend() != backend) {
                throw std::runtime_error("Unexpected audit device");
            }
            image = capture(raster);
        }
        std::vector<float> values;
        values.reserve(image.pixels_.size());
        for (auto byte : image.pixels_) {
            values.push_back(byte / 255.f);
        }
        pixels.write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
    } else {
        const auto capture = [&](std::ofstream& output) {
            const auto frame = renderer.Render(scene, camera);
            if (!frame) {
                throw std::runtime_error(frame.error_);
            }
            if (frame.backend_ != tracer ||
                frame.gpu_integration_ != (tracer != TraceBackend::CPU) ||
                frame.linear_pixels_.size() != rows * kTile * kColumns * kTile) {
                throw std::runtime_error("Unexpected trace audit framebuffer or device");
            }
            output.write(
                reinterpret_cast<const char*>(frame.linear_pixels_.data()),
                frame.linear_pixels_.size() * sizeof(Color));
        };
        capture(pixels);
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
        {"tileSize", kTile},
        {   "tiles", tiles}
    };
    if (compareSampling) {
        record["proceduralControl"] = true;
    }
    if (!timings.is_null()) {
        record["forward"] = timings;
    }
    if (realtime) {
        record["encoding"] = webGpu ? "sRGB" : "linear";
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
        const auto dark = graph.DiffuseNode({0, 0, 0}, 0.4f, hit.normal_);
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
         * Use rough diffuse to keep the lobes separate and black so other rows cannot add
         * direct lighting to the camera-dependent closure weight.
         */
        const auto dark = graph.DiffuseNode({0, 0, 0}, 0.4f);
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
 * @brief Compare transmission distributions, indexed groups and live optical edits.
 * @param directory Existing output folder for the graph packet and pixel streams.
 * @param backend Forward renderer or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Use native WebGPU rasterization.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error When the target changes or its pipeline cache misses after warmup.
 */
void WriteRefractionAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    /*
     * Leave all tiles coplanar and use an oblique delta light. Refraction
     * has a narrow directional response even with a wide slope distribution.
     */
    Scene          scene;
    nlohmann::json tiles = nlohmann::json::array();
    const auto     sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0.22f, 0.05f, -1);
    const auto           plane = std::make_shared<PlaneGeometry>(1, 1);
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
    static_assert(labels.size() == kColumns);
    for (unsigned row = 0; row < 4; ++row) {
        /*
         * Keep each published state alive while the next column changes the
         * distribution, optical constants or upstream signal of the same node.
         */
        ShaderGraph graph;
        const float width = 0.58f + 0.07f * row;
        const Color hue{0.8f, 0.65f, 0.12f};
        const auto  put = [&](unsigned col, const MeshMaterial& material) {
            auto mesh = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(col) + 0.5f, -float(row) - 0.5f, 0.f);
            tiles.push_back({
                {  "node",   "refraction"},
                {"socket", labels.at(col)},
                { "point", {width, 0, -1}},
                {     "x",    col * kTile},
                {     "y",    row * kTile}
            });
        };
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
 * @brief Use tilted geometry to change incidence without injecting a normal into the graph.
 * @param directory Output directory for the frozen graph, geometry and native frame.
 * @param backend Requested forward backend, or automatic for a path run.
 * @param tracer Explicit path device, ignored for forward shading.
 * @param webGpu Use native Dawn and its sRGB presentation transform.
 * @param angle Optional ANGLE library directory.
 */
void WriteProgramAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle) {
    constexpr std::array kCosines{0.39f, 0.58f, 0.75f, 0.92f};
    nlohmann::json       tiles = nlohmann::json::array();
    Scene                scene;
    /*
     * Retain existing coordinates for arithmetic probes. Append a complete
     * row of Light Path graphs at each incidence angle.
     */
    const auto catalog = nlohmann::json::parse(ShaderGraph::Catalog());
    auto       operations =
        catalog.at("math").at("properties").at("operation").get<std::vector<std::string>>();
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
    for (const auto& op : catalog.at("vectorMath").at("properties").at("operation")) {
        operations.push_back(op.get<std::string>());
    }
    const auto pathStart = operations.size();
    for (const auto& [socket, domain] : catalog.at("lightPath").at("outputs").items()) {
        operations.push_back(socket);
    }
    operations.push_back("pathFacing");
    if (operations.size() != 7 * kColumns) {
        throw std::logic_error(
            "Update the four-pose scalar audit when the operation catalog changes");
    }
    for (unsigned row = 0; row < 8 * kCosines.size(); ++row) {
        const unsigned group = row / kCosines.size();
        const float    c     = kCosines[row % kCosines.size()];
        const float    s     = std::sqrt(1.f - c * c);
        const auto     plane = std::make_shared<PlaneGeometry>(1, 1);
        for (auto& vertex : plane->EditVertices()) {
            vertex.position_.z_ = -vertex.position_.x_ * s / c;
            vertex.normal_.Set(s, 0, c);
        }
        plane->MarkNeedsUpdate();
        for (unsigned seed = 0; seed < kColumns; ++seed) {
            ShaderGraph graph;
            const auto  name     = group == 0 ? "seed" + std::to_string(seed)
                                              : operations[(group - 1) * kColumns + seed];
            const auto  offset   = group == 0 ? 0u : (group - 1) * kColumns + seed;
            const auto  material = group == 0            ? ProgramProbe(graph, seed, c)
                                   : offset >= pathStart ? LightPathProbe(graph, name)
                                   : offset < compositions
                                       ? ArithmeticProbe(graph, name)
                                       : CompositionProbe(graph, name, offset >= vectorStart);
            const auto  mesh     = scene.CreateChild<Mesh>(plane, material);
            mesh->position_.Set(float(seed) + 0.5f, -float(row) - 0.5f, 0);
            tiles.push_back({
                {  "node",
                 group == 0              ? "graph"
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
    const auto appendNode = [&](const std::string& type, const nlohmann::json& schema) {
        auto outputs = schema.at("outputs");
        if (type == "output") {
            outputs["surface"] = "surface";
        }
        for (const auto& [socket, domain] : outputs.items()) {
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
     * and the screen-space dithering pattern on the same device.
     */
    for (const auto& [type, schema] : catalog.items()) {
        if (type != "objectInfo" && type != "vectorTransform" && type != "displacement" &&
            type != "vectorDisplacement" && type != "tangent" && type != "attribute" &&
            type != "wireframe" && type != "toon") {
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
    WriteAuditFrames(scene, tiles, directory, backend, angle, bounces, tracer, true, webGpu);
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
