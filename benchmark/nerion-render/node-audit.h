/**
 * @file node-audit.h
 * @brief Create a common native and reference render for every declared node output.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_NODE_AUDIT_H
#define NXR_BENCHMARK_NERION_RENDER_NODE_AUDIT_H

#include "image-programs.h"
#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"
#include "../../components/nerion-render/shader/node-kind.h"
#include "../../components/nerion-render/shader/shader-graph.h"

#include <array>
#include <filesystem>

namespace XOS::Nerion::Test {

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
    bool                         playback);

/**
 * @brief Mix Color modes exercised by both the register and uniform evaluators.
 */
inline constexpr std::array kBlendModes{
    "MIX",
    "MULTIPLY",
    "ADD",
    "SUBTRACT",
    "SCREEN",
    "DIVIDE",
    "DIFFERENCE",
    "DARKEN",
    "LIGHTEN",
    "OVERLAY",
    "DODGE",
    "BURN",
    "SOFT_LIGHT",
    "LINEAR_LIGHT",
    "EXCLUSION",
    "HUE",
    "SATURATION",
    "VALUE",
    "COLOR"};

/**
 * @brief Compile one reproducible combination of shading, scalar and vector nodes.
 * @param graph Empty node pool for the generated material.
 * @param seed Graph identifier used by both the Blender atlas and live replay.
 * @param matte Optional holdout weight for the animated composition test.
 * @return Immutable surface snapshot independent of the pool lifetime.
 * @throws std::runtime_error On an unsupported generated program.
 */
[[nodiscard]] MeshMaterial RandomProgram(ShaderGraph& graph, unsigned seed, float matte = 0.f);

/**
 * @brief Build a spatial color correction graph for the atlas and live material replacement.
 * @param seed Stable selector for the coordinate transform, curve, palette and blend.
 * @return Emissive snapshot retaining its program after the local node pool is released.
 * @throws std::runtime_error If the graph cannot be published.
 */
[[nodiscard]] MeshMaterial ColorProgram(unsigned seed);

/**
 * @brief Generate two tinted glass branches and a third scattering lobe with shared inputs.
 * @param seed Reproducible wiring and parameter seed shared by replay and image comparisons.
 * @return Published graph with independent ownership of its optical programs.
 * @throws std::runtime_error If a connected graph cannot be published.
 */
[[nodiscard]] MeshMaterial RandomGlass(unsigned seed);

/**
 * @brief Build a seeded glass mixture sharing a checker between color, IOR and glossy width.
 * @param seed Stable selector for the blend, distributions and graph connections.
 * @return Compiled material shared by image comparisons and interactive playback.
 * @throws std::runtime_error If a generated material cannot be published.
 */
[[nodiscard]] MeshMaterial SharedGlass(unsigned seed);

/**
 * @brief Trace camera misses and perfect mirror escapes through the same animated world.
 * @param directory Empty test directory for authored parameters and raw RGBA frames.
 * @param tracer Required path backend, without a device fallback.
 * @throws std::runtime_error On invalid capture, device substitution or a failed write.
 */
void WriteWorldAudit(const std::filesystem::path& directory, TraceBackend tracer);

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
    const std::filesystem::path& angle);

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
    NodeKind                     operation);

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
    const std::filesystem::path& angle);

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
    bool                         perspective);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle);

/**
 * @brief Replay live photometric directions and profile swaps at multiple surface slopes.
 * @param directory Destination for the raw frame and original graph packet.
 * @param backend Forward renderer or automatic for tracing.
 * @param tracer Required trace device when rasterization is disabled.
 * @param webGpu Use the native Dawn renderer.
 * @param angle Optional GLES implementation directory.
 * @param playback Render the 1280 by 720 editing workload instead of the audit grid.
 * @throws std::exception On invalid programs, stale material edits or failed capture.
 */
void WritePhotometryAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    bool                         playback);

/**
 * @brief Lighting and boundary conditions of the Principled width comparison.
 */
enum class WidthProbe {
    /**
     * @brief Opaque substrate under frontal light.
     */
    OPAQUE,
    /**
     * @brief Isolate reflected light on a partially transmitting surface.
     */
    TRANSMISSION,
    /**
     * @brief Add a rear source and an independent spectral specular tint.
     */
    BACKLIT
};

/**
 * @brief Exercise the two independent roughness inputs of the Principled BSDF.
 * @param directory Output directory for graph snapshots and rendered pixels.
 * @param backend Raster device or automatic for path tracing.
 * @param tracer Requested path device.
 * @param webGpu Use the Dawn raster backend.
 * @param angle Optional path to ANGLE.
 * @param probe Select the light sources and glass parameters.
 * @throws std::runtime_error For unstable frames or unexpected pipeline builds.
 */
void WriteRoughnessAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    WidthProbe                   probe = WidthProbe::OPAQUE);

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
    bool                         lit);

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
    bool                         randomized);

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
    bool                         fitted);

/**
 * @brief Geometric and material variations for the refraction comparison.
 */
enum class RefractionProbe {
    /**
     * @brief Cover fixed distributions, shader replacement and tint.
     */
    SURFACES,
    /**
     * @brief Connect dynamic parameters at normal incidence.
     */
    SIGNALS,
    /**
     * @brief Keep the same signals and tilt the physical interfaces.
     */
    OBLIQUE,
    /**
     * @brief Retessellate the planar signals without changing normals, UVs or shadows.
     */
    FAN,
    /**
     * @brief Evaluate both glass lobes with the sun above a planar grid.
     */
    GLASS_FRONT,
    /**
     * @brief Isolate glass transmission with a light below the grid.
     */
    GLASS_BACK,
    /**
     * @brief Tilt the glass without changing the optical programs.
     */
    GLASS_TILTED,
    /**
     * @brief Repeat seeded mixtures over four oblique lighting configurations.
     */
    GLASS_RANDOM,
    /**
     * @brief Share one UV signal across optical, incidence, color and weight programs.
     */
    GLASS_SHARED
};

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
    RefractionProbe              probe);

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
    const std::filesystem::path& angle);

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
    const std::filesystem::path& angle = {});

/**
 * @brief Render a grid of deterministic multi-node expressions for Blender comparison.
 * @param directory Existing destination for a scene packet and native samples.
 * @param backend Forward device, or automatic to select a tracing run.
 * @param tracer Requested path device, ignored for rasterization.
 * @param webGpu Use native Dawn and its sRGB presentation transform.
 * @param angle Optional ANGLE library directory.
 * @param randomize Replace the isolated probes with seeded cross-domain compositions.
 */
void WriteProgramAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu    = false,
    const std::filesystem::path& angle     = {},
    bool                         randomize = false);

/**
 * @brief Capture 128 seeded Math and Vector Math pairs at four incidence angles.
 * @param directory Existing destination for scene.json, programs.json and native.bin.
 * @param backend Forward device, or automatic for tracing or Dawn.
 * @param tracer Required path backend, ignored for a forward capture.
 * @param webGpu Select the native Dawn forward renderer.
 * @param angle Optional ANGLE library directory for GLES.
 * @param batch Zero through nineteen. The full schedule connects each pair in both orders.
 * @throws std::out_of_range For an invalid batch index.
 * @throws std::exception For unsupported graphs, failed captures or incomplete output.
 */
void WriteRandomPairsAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu,
    const std::filesystem::path& angle,
    unsigned                     batch);

/**
 * @brief Curve controls applied to the same 64 spatial color graphs.
 */
enum class CurveFixture {
    /**
     * @brief Linear bends aligned to the sampling grid used in live playback.
     */
    ALIGNED,

    /**
     * @brief Five off-grid knots with linear segments in each active channel.
     */
    OFF_GRID,

    /**
     * @brief Reuse the off-grid knots with automatic and mixed handles and both tail modes.
     */
    HANDLES
};

/**
 * @brief Capture 64 spatial color programs at four incidence angles.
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
    bool                         webGpu  = false,
    const std::filesystem::path& angle   = {},
    CurveFixture                 fixture = CurveFixture::ALIGNED);

/**
 * @brief Capture 64 image-driven material graphs at four incidence angles.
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
    bool                         webGpu = false,
    const std::filesystem::path& angle  = {},
    MeshMaterial (*generate)(unsigned)  = ImageSignalProgram);

/**
 * @brief Render distinct samples of every node socket and export the same scene for Cycles.
 * @param directory Private, existing comparison directory.
 * @param backend Explicit realtime device, or AUTOMATIC to audit the selected path integrator.
 * @param angle Optional ANGLE driver directory for GLES.
 * @param bounces Number of indirect scattering events allowed in the comparison.
 * @param tracer Required tracing backend for path-integrated comparisons.
 * @param webGpu Use the native Dawn forward renderer for the atlas and world tiles.
 * @throws std::exception For an unsupported graph, failed render or incomplete write.
 */
void WriteNodeAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    const std::filesystem::path& angle,
    int                          bounces,
    TraceBackend                 tracer = TraceBackend::CPU,
    bool                         webGpu = false);

}

#endif
