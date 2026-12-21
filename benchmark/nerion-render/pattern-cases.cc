/**
 * @file pattern-cases.cc
 * @brief Pointwise checks of coordinate transforms and procedural texture features.
 */

#include "pattern-cases.h"

#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Force a constant spatial input even on hosts that use generated coordinates.
 * @param graph Owner of the numeric nodes.
 * @param point Three signed coordinates.
 * @return Vector socket with the requested value.
 */
ShaderLink Point(ShaderGraph& graph, glm::vec3 point) {
    return {
        graph.Add(NodeKind::COMBINE, {{"x", point.x}, {"y", point.y}, {"z", point.z}}
         ), "vector"
    };
}

/**
 * @brief Shift signed signals above zero for a linear, unclamped emission comparison.
 * @param graph Owner of the source node.
 * @param node Producer that exposes the requested socket.
 * @param name Unique parameter combination.
 * @param socket Active output under test.
 * @param submit Atlas writer invoked immediately with the compiled material.
 */
void Record(
    ShaderGraph&       graph,
    ShaderNodeId       node,
    const std::string& name,
    std::string_view   socket,
    const PatternSink& submit) {
    /*
     * Translation by a constant preserves the absolute error. Avoid nonlinear
     * display transforms and do not divide by the expected signal magnitude.
     */
    const auto offset = graph.Add(
        NodeKind::VECTOR_MATH,
        {
            {"operation",                                 "ADD"},
            {   "vector", ShaderLink{node, std::string{socket}}},
            {  "vectorB",                        glm::vec3{4.f}}
    });
    submit(name + "." + std::string{socket}, graph.Emission(ShaderLink{offset, "vector"}));
}

/**
 * @brief Compare every dimension, metric and feature as well as inactive-socket transitions.
 * @param submit Atlas writer invoked once per distinct active output.
 */
void SampleCells(const PatternSink& submit) {
    /*
     * Use a negative cell, independent W, fractional detail and nondefault
     * lacunarity. Each mode sees exactly the same input in both renderers.
     */
    for (int dimensions = 1; dimensions <= 4; ++dimensions) {
        const auto  prefix = std::to_string(dimensions) + "D";
        ShaderGraph graph;
        const auto  point = Point(graph, {-0.141f, 0.37f, 0.218f});
        const auto  hash  = graph.Add(
            NodeKind::WHITE_NOISE,
            {
                {"dimensions", prefix}
        });
        const auto cell = graph.Add(
            NodeKind::VORONOI,
            {
                {"dimensions", prefix},
                {"randomness",  0.72f}
        });
        for (const auto id : {hash, cell}) {
            if (dimensions != 1) {
                graph.Connect(point.first, point.second, id, "vector");
            }
            if (dimensions == 1 || dimensions == 4) {
                graph.Set(id, "w", -0.473f);
            }
        }
        Record(graph, hash, "white." + prefix, "value", submit);
        Record(graph, hash, "white." + prefix, "color", submit);
        graph.Set(cell, "scale", 3.23f);
        graph.SetProperty(cell, "feature", "N_SPHERE_RADIUS");
        Record(graph, cell, "sphere." + prefix, "radius", submit);
        graph.SetProperty(cell, "feature", "DISTANCE_TO_EDGE");
        graph.SetProperty(cell, "normalize", true);
        graph.Set(cell, "detail", 1.44f);
        graph.Set(cell, "roughness", 0.38f);
        graph.Set(cell, "lacunarity", 1.88f);
        Record(graph, cell, "edge." + prefix, "value", submit);
        for (const auto* mode : {"F1", "F2", "SMOOTH_F1"}) {
            graph.SetProperty(cell, "feature", mode);
            if (std::string_view{mode} == "SMOOTH_F1") {
                graph.Set(cell, "smoothness", 0.67f);
            }
            for (const auto* metric : {"EUCLIDEAN", "MANHATTAN", "CHEBYCHEV", "MINKOWSKI"}) {
                graph.SetProperty(cell, "metric", metric);
                if (std::string_view{metric} == "MINKOWSKI") {
                    graph.Set(cell, "exponent", 1.38f);
                }

                /*
                 * Position is inactive in 1D. Only the 1D and 4D modes expose W.
                 */
                const auto label = prefix + "." + mode + "." + metric;
                Record(graph, cell, label, "value", submit);
                Record(graph, cell, label, "color", submit);
                if (dimensions > 1) {
                    Record(graph, cell, label, "position", submit);
                }
                if (dimensions == 1 || dimensions == 4) {
                    Record(graph, cell, label, "w", submit);
                }
                if (dimensions == 1) {
                    break;
                }
            }
        }
    }

    /*
     * Remove all jitter so four sites tie. A stable search must return the
     * same two sites as the host even when their distances are identical.
     */
    ShaderGraph graph;
    const auto  tile = graph.Add(
        NodeKind::VORONOI,
        {
            {"dimensions", "2D"},
            {"vector", Point(graph, {0.5f, 0.5f, 0})},
            {"scale", 1.f},
            {"randomness", 0.f}
    });
    for (const auto* mode : {"F1", "F2"}) {
        graph.SetProperty(tile, "feature", mode);
        Record(graph, tile, std::string{"tie."} + mode, "position", submit);
        Record(graph, tile, std::string{"tie."} + mode, "color", submit);
    }
}

/**
 * @brief Probe the regular face, curved profile and both sides of a partial segment.
 * @param submit Atlas writer receiving all four outputs per sample.
 */
void SampleSectors(const PatternSink& submit) {
    /*
     * Columns are sides, fillet fraction, polar angle in radians and radius.
     * Negative angles approach the wrap from the final sector. Keep the
     * partially rounded two-sided case in the strict score even when the
     * reference reports a singular width near the tangent of a right angle.
     */
    constexpr std::array kShapes{
        glm::vec4{  2.f,   0.f,   1.2f, 0.85f},
        glm::vec4{  2.f, 0.45f,  0.47f, 0.78f},
        glm::vec4{  2.f,   1.f, -0.79f, 0.53f},
        glm::vec4{2.45f, 0.34f, -0.16f, 0.94f},
        glm::vec4{  3.f,   0.f,  -0.3f,  1.3f},
        glm::vec4{  5.f, 0.48f,   0.5f,  0.9f},
        glm::vec4{  5.f, 0.48f, -0.06f,  1.2f},
        glm::vec4{  6.f,   1.f,  2.18f,  0.4f},
        glm::vec4{  6.f, 0.24f,    0.f,   0.f},
        glm::vec4{3.45f,   0.f, -0.12f, 0.56f},
        glm::vec4{4.35f, 0.47f, -0.25f, 0.85f},
        glm::vec4{4.35f, 0.47f, -0.04f,  1.1f},
        glm::vec4{4.35f, 0.47f,  0.05f, 0.83f},
        glm::vec4{4.35f, 0.47f, -0.57f, 0.54f},
        glm::vec4{4.35f, 0.47f, -0.84f,  1.2f},
        glm::vec4{ 5.7f,  0.7f,  1.15f, 1.15f},
        glm::vec4{ 5.7f,   1.f, -0.09f, 0.78f},
        glm::vec4{ 5.7f,   1.f,  0.14f,  0.8f}
    };
    for (std::size_t i = 0; i < kShapes.size(); ++i) {
        const auto  p = kShapes[i];
        ShaderGraph graph;
        const auto  uv = Point(graph, {p.w * std::cos(p.z), p.w * std::sin(p.z), 0});
        for (bool normalized : {false, true}) {
            const auto sector = graph.RadialTiling(p.x, p.y, normalized, uv);
            const auto label  = "sector." + std::to_string(i) + (normalized ? ".unit" : ".raw");
            for (const auto* socket : {"vector", "id", "width", "rotation"}) {
                Record(graph, sector.first, label, socket, submit);
            }
        }
    }
}

/**
 * @brief Exercise all transform modes including degenerate scale and reversed rotation.
 * @param submit Atlas writer for each resulting vector.
 */
void SampleTransforms(const PatternSink& submit) {
    /*
     * The pivot and Euler components are deliberately asymmetric so reversed
     * transform order cannot accidentally agree with the reference.
     */
    ShaderGraph     graph;
    const auto      point = Point(graph, {-0.17f, 0.3f, 0.57f});
    const glm::vec3 angles{0.45f, -0.85f, 1.1f};
    const glm::vec3 pivot{0.11f, 0.32f, -0.14f};
    const auto      mapping = graph.Add(
        NodeKind::MAPPING,
        {
            {  "vector",                     point},
            {"rotation",                    angles},
            {  "offset",                     pivot},
            {   "scale", glm::vec3{2.4f, -0.7f, 0}}
    });
    for (const auto* mode : {"POINT", "VECTOR", "NORMAL", "TEXTURE"}) {
        graph.SetProperty(mapping, "transform", mode);
        Record(graph, mapping, mode, "vector", submit);
    }
    const auto rotation = graph.Add(
        NodeKind::VECTOR_ROTATE,
        {
            {  "vector",                         point},
            {"rotation",                        angles},
            {  "center",                         pivot},
            {    "axis", glm::vec3{0.4f, 0.5f, -0.07f}},
            {   "angle",                          0.7f}
    });
    for (const auto* mode : {"X_AXIS", "Y_AXIS", "Z_AXIS", "AXIS_ANGLE", "EULER_XYZ"}) {
        graph.SetProperty(rotation, "rotationType", mode);
        for (bool reverse : {false, true}) {
            graph.SetProperty(rotation, "invert", reverse);
            Record(
                graph,
                rotation,
                std::string{mode} + (reverse ? ".inverse" : ".direct"),
                "vector",
                submit);
        }
    }
}

}  // namespace

/**
 * @brief Visit both noise outputs across every dimension and fractal mode.
 * @param submit Synchronous consumer with the live graph and sample identity.
 * @throws std::exception For a rejected texture mode or an invalid graph.
 */
void AddNoiseCases(const TextureCaseSink& submit) {
    /*
     * Include the default mode and its signed variant. Non-fBM functions
     * ignore the normalization control. Mixed signs expose axis swaps.
     */
    constexpr std::array kModes{
        "FBM",
        "FBM_SIGNED",
        "MULTIFRACTAL",
        "HETERO_TERRAIN",
        "HYBRID_MULTIFRACTAL",
        "RIDGED_MULTIFRACTAL"};
    constexpr std::array kPositions{
        glm::vec3{-0.137f,  0.293f,  0.527f},
        glm::vec3{ 0.617f, -0.217f, -0.511f},
        glm::vec3{0.0007f,    0.4f,   0.12f}
    };
    for (const auto* dimension : {"1D", "2D", "3D", "4D"}) {
        for (std::string_view mode : kModes) {
            const auto label = std::string{dimension} + "." + std::string{mode};
            for (std::size_t i = 0; i < kPositions.size(); ++i) {
                ShaderGraph graph;
                const auto  point = kPositions[i];
                const auto  field = graph.Noise4D(
                    point.y - point.x,
                    i == 2 ? -2.17f : 3.23f,
                    i == 0   ? 0.f
                     : i == 1 ? 2.68f
                              : 1.35f,
                    Point(graph, point));
                graph.Set(field, "dimensions", dimension);
                graph.Set(
                    field,
                    "fractal",
                    mode == "FBM_SIGNED" ? std::string{"FBM"} : std::string{mode});
                graph.Set(field, "normalize", mode != "FBM_SIGNED");
                graph.Set(field, "distortion", i == 0 ? 0.f : i == 1 ? 0.58f : -0.41f);
                graph.Set(field, "roughness", i == 2 ? 1.07f : 0.46f);
                graph.Set(field, "lacunarity", i == 2 ? -1.58f : 1.93f);
                graph.Set(field, "offset", 0.51f);
                graph.Set(field, "gain", 1.65f);
                for (const auto* socket : {"color", "value"}) {
                    submit(label, i, point, graph, graph.Output(field, socket));
                }
            }
        }
    }
}

/**
 * @brief Compare distinct photometric axes and symmetry rules without importing native tables.
 * @param submit Synchronous comparison for one original LM-63 file and ray.
 * @throws std::exception For an invalid profile or graph.
 */
void AddIesCases(const TextureCaseSink& submit) {
    /*
     * Every row differs in both horizontal and vertical directions, with
     * irregular knot spacing and three independent photometric multipliers.
     */
    constexpr std::array directions{
        glm::vec3{-0.55f,  0.83f, -0.17f},
        glm::vec3{-0.08f, -0.98f, -0.51f},
        glm::vec3{ 0.64f,  0.27f,  0.81f}
    };
    const auto exercise = [&](const char* name, std::string data) {
        const auto source = IesProfile::Parse("IESNA:LM-63-2002\n[TEST] independent\nTILT=" + data);
        for (std::size_t i = 0; i < directions.size(); ++i) {
            ShaderGraph graph;
            const auto  strength = graph.Add(NodeKind::NUMBER);
            graph.SetOutput(strength, "value", 0.37f + float(i) * 0.23f);
            const auto beam = graph.IesTexture(
                source, Point(graph, directions[i]), ShaderLink{strength, "value"});
            submit(name, i, directions[i], graph, beam);
        }
    };
    constexpr auto kSamples     = "3 5 7 1\n2 9 8 5\n4 1 3 7\n";
    const auto     distribution = [&](const char* name, const char* type, const char* angles) {
        exercise(
            name,
            std::string{"NONE\n1 -1 1.23 4 3 "} + type + " 2 0 0 0\n0.93 0.81 20\n" + angles +
                kSamples);
    };
    distribution("A", "3", "-90 -17 21 90\n-90 -30 90\n");
    distribution("A_SYMMETRIC", "3", "-90 -17 21 90\n0 60 90\n");
    distribution("B", "2", "-90 -17 21 90\n-90 11 90\n");
    distribution("B_SYMMETRIC", "2", "0 25 65 90\n0 35 90\n");
    distribution("C_QUADRANT", "1", "0 30 95 180\n0 31 90\n");
    distribution("C_HALF", "1", "0 30 95 180\n0 68 180\n");
    distribution("C_ROTATED", "1", "0 30 95 180\n90 158 270\n");
    distribution("C_SEAM", "1", "0 30 95 180\n0 120 240\n");
    distribution("C_CUTOFF", "1", "15 39 77 93\n0 45 90\n");
    exercise(
        "C_AXIAL",
        "INCLUDE\n1 2\n0 90\n1 0.78\n1,-1,1,4,1,1,2,0,0,0\n1 1 60\n0 27 110 180\n0\n9 6 2 0\n");
}

/**
 * @brief Probe interpolation, latitude extension and longitude wrapping independently.
 * @param submit Synchronous consumer with the live graph and direction.
 * @throws std::exception For invalid graph or image bindings.
 */
void AddEnvironmentCases(const TextureCaseSink& submit) {
    /*
     * Distinct row and column signals detect flipping either axis. The
     * nonlinear channel distinguishes cubic reconstruction from bilinear.
     */
    Image image{
        {8, 4},
        {}
    };
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x) {
            image.pixels_.push_back(static_cast<std::uint8_t>(27 * x + y));
            image.pixels_.push_back(static_cast<std::uint8_t>(61 * y + x));
            image.pixels_.push_back(static_cast<std::uint8_t>((x + y) % 2 ? 231 : 36));
            image.pixels_.push_back(255);
        }
    }
    const auto           map = std::make_shared<Texture>(std::move(image), TextureColorSpace::SRGB);
    constexpr std::array directions{
        glm::vec3{ 0.57f, -0.63f,  0.29f},
        glm::vec3{-0.94f,  0.03f, -0.26f},
        glm::vec3{-0.08f, -0.16f,  0.96f}
    };
    for (const auto* projection : {"EQUIRECTANGULAR", "MIRROR_BALL"}) {
        for (const auto* filter : {"LINEAR", "CLOSEST", "CUBIC", "SMART"}) {
            const auto name = std::string{projection} + "." + filter;
            for (std::size_t i = 0; i < directions.size(); ++i) {
                ShaderGraph graph;
                const auto  color = graph.EnvironmentTexture(map, Point(graph, directions[i]));
                graph.Set(color, "projection", std::string{projection});
                graph.Set(color, "interpolation", std::string{filter});
                submit(name, i, directions[i], graph, color);
            }
        }
    }
}

/**
 * @brief Add active pattern and transformation outputs to a single reference render.
 * @param submit Synchronous consumer that retains each immutable snapshot.
 * @throws std::exception For invalid graphs or an unavailable material expression.
 */
void AddPatternCases(const PatternSink& submit) {
    SampleCells(submit);
    SampleSectors(submit);
    AddIesCases([&](const std::string& label,
                    std::size_t        index,
                    glm::vec3,
                    ShaderGraph&      graph,
                    const ShaderLink& field) {
        Record(
            graph, field.first, "ies." + label + "." + std::to_string(index), field.second, submit);
    });
    AddEnvironmentCases([&](const std::string& label,
                            std::size_t        index,
                            glm::vec3,
                            ShaderGraph&      graph,
                            const ShaderLink& field) {
        Record(
            graph, field.first, "env." + label + "." + std::to_string(index), field.second, submit);
    });
    SampleTransforms(submit);
    AddNoiseCases([&](const std::string& label,
                      std::size_t        index,
                      glm::vec3,
                      ShaderGraph&      graph,
                      const ShaderLink& field) {
        Record(
            graph,
            field.first,
            "noise." + label + "." + std::to_string(index),
            field.second,
            submit);
    });
}

}  // namespace XOS::Nerion::Test
