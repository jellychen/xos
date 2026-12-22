/**
 * @file node-audit.h
 * @brief Create a common native and reference render for every declared node output.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_NODE_AUDIT_H
#define NXR_BENCHMARK_NERION_RENDER_NODE_AUDIT_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"
#include "../../components/nerion-render/shader/node-kind.h"

#include <filesystem>

namespace XOS::Nerion::Test {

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
    const std::filesystem::path& angle);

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
 */
void WriteProgramAudit(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 tracer,
    bool                         webGpu = false,
    const std::filesystem::path& angle  = {});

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
