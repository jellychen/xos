/**
 * @file webgpu-renderer.cc
 * @brief Submit a device-local forward pass to a WebGPU canvas.
 */

#include "webgpu-renderer.h"
#include "forward-pass.h"
#include "../../../svm/geometry-fields.h"
#include "../../../svm/closure-set.h"
#include "../../rect-area-tables.h"
#include "../../shadow-atlas-cache.h"
#include "../../shadow-draw.h"
#include "../../../scene/camera/projection.h"
#include "../../../scene/ibl/forward-ggx.h"
#include "../../../scene/scene.h"
#include "../../../svm/forward/closure-lookup.h"
#include "../../../svm/forward/closure-table.h"
#include "../../../scene/capture/captured-mesh.h"

#if defined(NXR_RENDER_HAS_DAWN)
#include "dawn-target.h"
#else
#include <emscripten.h>
#endif
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>

namespace XOS::Nerion {
namespace {

/**
 * @brief Device-local WGSL packaged by the WebGPU raster target.
 */
constexpr char kForward[] =
#include <webgpu-forward.inc>
    ;

#if !defined(NXR_RENDER_HAS_DAWN)
// clang-format off
/**
 * @brief Create persistent WebGPU resources and a forward pipeline.
 * @param id Null-terminated canvas id.
 * @param source Null-terminated WGSL module.
 * @param matrices Borrowed 64 by 64 matrix grid.
 * @param integrals Borrowed reflection and transmission grids.
 * @param lookup Full-resolution GGX coefficients, scattering thresholds and glass slices.
 * @param lookupRows Height of the 64-wide RGBA16F atlas in texels.
 * @param samples Fixed coverage sample count.
 * @param shadowBytes Size of the host shadow uniform block.
 * @return Nonzero state key or zero after logging the browser diagnostic.
 */
EM_ASYNC_JS(unsigned, NxrOpenCanvas, (const char* id, const char* source,
    const void* matrices, const void* integrals, const void* lookup, unsigned lookupRows, unsigned samples, unsigned shadowBytes), {
    let device, context;
    try {
        const canvas = document.getElementById(UTF8ToString(id));
        const adapter = await navigator.gpu.requestAdapter({powerPreference: 'high-performance'});
        if (!canvas || !adapter) throw Error("WebGPU adapter or canvas missing");
        device = await adapter.requestDevice();
        context = canvas.getContext('webgpu');
        const format = navigator.gpu.getPreferredCanvasFormat();
        context.configure({device, format, alphaMode: 'opaque'});
        const module = device.createShaderModule({code: UTF8ToString(source)});
        const blend = {
            color: {srcFactor: 'one', dstFactor: 'one-minus-src-alpha'},
            alpha: {srcFactor: 'one', dstFactor: 'one-minus-src-alpha'}
        };
        const attributes = Array.from({length:7}, (_, i) =>
            ({format:'float32x4', offset:16*i, shaderLocation:i}));
        /*
         * Compile the fixed layouts together. The depth pass reads position
         * directly from the interleaved camera stream, including deformation.
         */
        const camera = {
            layout:'auto',
            vertex:{module, entryPoint:'project', buffers:[{arrayStride:112, attributes}]},
            fragment:{module, entryPoint:'shade', targets:[{format, blend}]},
            depthStencil:{format:'depth24plus', depthWriteEnabled:true, depthCompare:'less-equal'},
            multisample:{count:samples}
        };
        const matte = {...camera, fragment:{module, entryPoint:'shadeMatte', targets:[{format}]}};
        const absorption = {...camera,
            fragment:{module, entryPoint:'shade', targets:[{format, blend:{
                color:{srcFactor:'zero', dstFactor:'src'},
                alpha:{srcFactor:'zero', dstFactor:'one'}
            }}]},
            depthStencil:{...camera.depthStencil, depthWriteEnabled:false}
        };
        /*
         * The four camera states have a fixed layout independent of the
         * graph. Compile them together so replacing an opaque surface
         * with a transparent graph never blocks the first animated frame.
         */
        const readOnlyCamera = {
            ...camera, depthStencil:{...camera.depthStencil, depthWriteEnabled:false}
        };
        const [pipeline, mattePipeline, absorptionPipeline, readOnlyPipeline, shadowPipeline] = await Promise.all([
            device.createRenderPipelineAsync(camera),
            device.createRenderPipelineAsync(matte),
            device.createRenderPipelineAsync(absorption),
            device.createRenderPipelineAsync(readOnlyCamera),
            device.createRenderPipelineAsync({
            layout:'auto',
            vertex:{module, entryPoint:'projectCaster',
                    buffers:[{arrayStride:112, attributes:[attributes[0]]}]},
            fragment:{module, entryPoint:'cover', targets:[]},
            depthStencil:{format:'depth32float', depthWriteEnabled:true, depthCompare:'less'}
        })]);
        const shadowUniform = device.createBuffer({size:shadowBytes,
            usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
        const uniform = device.createBuffer({size:4336, usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
        const linear = device.createSampler({magFilter:'linear', minFilter:'linear'});
        // Upload once at initialization. Neither frame edits nor resizing replace this buffer.
        const optical = device.createBuffer({size:47104, usage:GPUBufferUsage.STORAGE, mappedAtCreation:true});
        const bytes = new Uint8Array(optical.getMappedRange());
        bytes.set(HEAPU8.subarray(matrices, matrices + 32768));
        bytes.set(HEAPU8.subarray(integrals, integrals + 14336), 32768);
        optical.unmap();
        const table = device.createTexture({size:[64,lookupRows], format:'rgba16float',
            usage:GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST});
        device.queue.writeTexture({texture:table}, HEAPU8.subarray(lookup, lookup + 512 * lookupRows),
                                  {bytesPerRow:512}, [64,lookupRows]);
        const state = {device, canvas, context, format, samples, pipeline,
                       cameraPipelines:[pipeline, mattePipeline, absorptionPipeline, readOnlyPipeline],
                       uniform, linear, optical,
                       closureLookup:table.createView(), maps:new Map(), groups:new Map(), draws:[], epoch:0,
                       shadowPipeline, shadowUniform, casters:[]};
        device.lost.then(() => { state.lost = true; });
        device.onuncapturederror = event => {
            state.lost = true;
            console.error(event.error.message);
        };
        const registry = Module.nxrCanvases ||= {next:1, states:new Map()};
        const key = registry.next++;
        registry.states.set(key, state);
        return key;
    } catch (error) {
        console.error(error);
        context?.unconfigure();
        device?.destroy();
        return 0;
    }
});

/**
 * @brief Release browser handles on the owning thread.
 * @param key State created by NxrOpenCanvas.
 */
EM_JS(void, NxrCloseCanvas, (unsigned key), {
    const states = Module.nxrCanvases.states;
    const state = states.get(key);
    states.delete(key);
    state.context.unconfigure();
    state.device.destroy();
});

/**
 * @brief Schedule one retained material image for the current frame.
 * @param key Canvas handle.
 * @param image Immutable texture identity, zero selects white.
 * @param data Borrowed base-level pixel bytes.
 * @param width Image columns.
 * @param height Image rows.
 * @param format Linear RGBA8, sRGB RGBA8 or half-float RGBA.
 * @param flags Packed wrapping and filtering settings.
 */
EM_JS(void, NxrBindImage, (unsigned key, unsigned image, const void* data,
    int width, int height, int format, unsigned flags), {
    const state = Module.nxrCanvases.states.get(key);
    if (!image) {
        state.draws.length = 0;
        state.casters.length = 0;
    }
    let binding = state.maps.get(image);
    if (!binding) {
        const device = state.device;
        const size = [width, height];
        const texture = device.createTexture({size,
            format:['rgba8unorm','rgba8unorm-srgb','rgba16float'][format],
            usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING});
        const bytesPerRow = width * (format == 2 ? 8 : 4);
        const pixels = image ? HEAPU8.subarray(data, data + height * bytesPerRow)
                             : new Uint8Array([255,255,255,255]);
        device.queue.writeTexture({texture}, pixels, {bytesPerRow}, size);
        const wrap = ['clamp-to-edge','repeat','mirror-repeat'];
        const sampler = device.createSampler({
            addressModeU: wrap[flags & 3], addressModeV: wrap[(flags>>2) & 3],
            minFilter: (flags&16) ? 'linear' : 'nearest',
            magFilter: (flags&32) ? 'linear' : 'nearest'
        });
        binding = {texture, view:texture.createView(), sampler};
        state.maps.set(image, binding);
    }
    binding.epoch = state.epoch;
});

/**
 * @brief Record one contiguous range of triangles sharing texture bindings.
 * @param key Canvas handle.
 * @param first First vertex in the frame stream.
 * @param count Number of vertices to submit.
 * @param base Albedo texture identity.
 * @param glow Emission texture identity.
 * @param normal Tangent-space normal texture identity.
 * @param parameters Packed metallic and roughness texture identity.
 * @param command Depth instance for casters or the camera blend layout.
 * @param x Left shadow viewport edge.
 * @param y Top shadow viewport edge.
 * @param extent Shadow tile width or zero for a camera range.
 */
EM_JS(void, NxrDrawRange, (unsigned key, unsigned first, unsigned count, unsigned base,
                          unsigned glow, unsigned normal, unsigned parameters,
                          unsigned command, unsigned x, unsigned y, unsigned extent), {
    const state = Module.nxrCanvases.states.get(key);
    /*
     * A material's scalar values live in the vertex stream. Reuse the group
     * for every visible range that samples the same immutable texture owners.
     */
    /*
     * Group lengths distinguish the depth and camera auto-layouts.
     * The second mask texture supplies independent green-channel alpha.
     */
    const ids = extent ? [base, glow] : [base, glow, normal, parameters];

    const pipeline = extent ? state.shadowPipeline : state.cameraPipelines[command];
    const signature = (extent ? "shadow/" : command + "/") + ids.join("/");
    let cached = state.groups.get(signature);
    if (!cached) {
        const entries = ids.flatMap((id,i) => {
            const binding = state.maps.get(id);
            return [{binding:2*i, resource:binding.view}, {binding:2*i+1, resource:binding.sampler}];
        });
        cached = {group:state.device.createBindGroup({
            layout:pipeline.getBindGroupLayout(1), entries
        })};
        state.groups.set(signature, cached);
    }
    cached.epoch = state.epoch;
    if (extent) {
        const prior = state.casters.at(-1);
        if (prior && prior.command === command && prior.group === cached.group &&
            prior.first + prior.count === first) {
            prior.count += count;
        } else {
            state.casters.push({group:cached.group, first, count, command, x, y, extent});
        }
    } else {
        state.draws.push({group:cached.group, first, count, mode:command});
    }
});

/**
 * @brief Upload one interleaved stream, resolve MSAA and present without a CPU wait.
 * @param key Canvas handle.
 * @param width Target width in pixels.
 * @param height Target height in pixels.
 * @param uniform Borrowed frame constants.
 * @param stream Borrowed vertex stream.
 * @param bytes Vertex data length.
 * @param angular Borrowed per-draw response rows.
 * @param angularBytes Bytes in the response stream.
 * @param background Linear clear color converted to display space.
 * @param environment Environment texture identity.
 * @param sky Background texture identity.
 * @param shadows Borrowed light uniforms or null for a disabled atlas.
 * @param atlasWidth Atlas width in pixels, including cascade borders.
 * @param atlasHeight Atlas height in pixels.
 * @param redraw Write the depth atlas before forward shading.
 * @return One after submission or zero for a lost device or unsupported extent.
 */
EM_JS(int, NxrPresentCanvas, (unsigned key, int width, int height, const void* uniform,
    const void* stream, unsigned bytes, const void* angular, unsigned angularBytes,
    const float* background, unsigned environment, unsigned sky,
    const void* shadows, unsigned atlasWidth, unsigned atlasHeight, bool redraw), {
    const s = Module.nxrCanvases.states.get(key);
    const {device, canvas, pipeline, context, format} = s;
    const draws = s.draws;
    if (s.lost || Math.max(width,height,atlasWidth,atlasHeight) > device.limits.maxTextureDimension2D ||
        bytes > device.limits.maxBufferSize ||
        angularBytes > device.limits.maxStorageBufferBindingSize) return 0;
    /*
     * Keep one storage binding across scalar edits and ordinary buffer updates.
     * A replacement on capacity growth invalidates the frame group only.
     */
    if (!s.angular || angularBytes > s.angular.size) {
        s.angular?.destroy();
        s.angular = device.createBuffer({size:Math.max(angularBytes,4096),
            usage:GPUBufferUsage.STORAGE|GPUBufferUsage.COPY_DST});
        s.frame = null;
        s.shadowFrame = null;
    }
    if (!s.atlas || s.atlas.width !== atlasWidth || s.atlas.height !== atlasHeight) {
        s.atlas?.destroy();
        s.atlas = device.createTexture({size:[atlasWidth,atlasHeight], format:'depth32float',
            usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.TEXTURE_BINDING});
        s.shadowView = s.atlas.createView();
        s.frame = null;
    }
    if (shadows) {
        device.queue.writeBuffer(s.shadowUniform, 0,
            HEAPU8.subarray(shadows, shadows + s.shadowUniform.size));
    }
    if (angularBytes) {
        device.queue.writeBuffer(s.angular, 0, HEAPU8.subarray(angular, angular + angularBytes));
    }
    if (!s.depth || width != canvas.width || height != canvas.height) {
        s.depth?.destroy();
        s.color?.destroy();
        canvas.width = width;
        canvas.height = height;
        const config = {size:[width,height], sampleCount:s.samples, usage:GPUTextureUsage.RENDER_ATTACHMENT};
        s.depth = device.createTexture({...config, format:'depth24plus'});
        if (s.samples > 1) s.color = device.createTexture({...config, format});
    }
    if (!s.vertices || bytes > s.vertices.size) {
        s.vertices?.destroy();
        s.vertices = device.createBuffer({size:Math.max(bytes,4096),
            usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.VERTEX});
    }
    /*
     * Evict stale references before releasing their textures. The C++ owners
     * remain pinned across the previous and current submission.
     */
    for (const [signature, cached] of s.groups) {
        if (cached.epoch !== s.epoch) s.groups.delete(signature);
    }
    for (const [id, binding] of s.maps) {
        if (binding.epoch != s.epoch) {
            binding.texture.destroy();
            s.maps.delete(id);
        }
    }
    ++s.epoch;
    if (bytes) device.queue.writeBuffer(s.vertices, 0, HEAPU8.subarray(stream, stream+bytes));
    device.queue.writeBuffer(s.uniform, 0, HEAPU8.subarray(uniform, uniform+s.uniform.size));
    const envView = s.maps.get(environment).view;
    const skyView = s.maps.get(sky).view;
    if (!s.frame || s.frame.envView !== envView || s.frame.skyView !== skyView) {
        const entries = [
            {binding:0,resource:{buffer:s.uniform}}, {binding:1,resource:envView},
            {binding:2,resource:skyView}, {binding:3,resource:s.linear},
            {binding:4,resource:{buffer:s.angular}}, {binding:5,resource:{buffer:s.optical}},
            {binding:6,resource:s.closureLookup}, {binding:7,resource:{buffer:s.shadowUniform}},
            {binding:8,resource:s.shadowView}
        ];
        const bind = p => device.createBindGroup({layout:p.getBindGroupLayout(0), entries});
        s.frame = {envView, skyView, groups:s.cameraPipelines.map(p => bind(p))};
    }
    const encoder = device.createCommandEncoder();
    if (redraw) {
        /*
         * A separate group excludes the sampled view during attachment writes.
         * The command stream orders those writes before the camera samples it.
         */
        if (!s.shadowFrame) {
            s.shadowFrame = device.createBindGroup({layout:s.shadowPipeline.getBindGroupLayout(0),
                entries:[{binding:4,resource:{buffer:s.angular}},
                         {binding:7,resource:{buffer:s.shadowUniform}}]});
        }
        const depth = encoder.beginRenderPass({colorAttachments:[],
            depthStencilAttachment:{view:s.shadowView, depthClearValue:1,
                                    depthLoadOp:'clear', depthStoreOp:'store'}});
        depth.setPipeline(s.shadowPipeline);
        depth.setBindGroup(0, s.shadowFrame);
        depth.setVertexBuffer(0, s.vertices);
        let group;
        for (const draw of s.casters) {
            depth.setViewport(draw.x, draw.y, draw.extent, draw.extent, 0, 1);
            depth.setScissorRect(draw.x, draw.y, draw.extent, draw.extent);
            if (group !== draw.group) {
                depth.setBindGroup(1, draw.group);
                group = draw.group;
            }
            depth.draw(draw.count, 1, draw.first, draw.command);
        }
        depth.end();
    }
    const clearValue = HEAPF32.slice(background>>2, (background>>2)+4);
    const output = context.getCurrentTexture().createView();
    const color = {view:output, clearValue, loadOp:'clear', storeOp:'store'};
    if (s.samples > 1) {
        color.view = s.color.createView();
        color.resolveTarget = output;
        color.storeOp = 'discard';
    }
    const pass = encoder.beginRenderPass({
        colorAttachments:[color],
        depthStencilAttachment:{view:s.depth.createView(), depthClearValue:1,
                                depthLoadOp:'clear', depthStoreOp:'discard'}
    });
    pass.setVertexBuffer(0, s.vertices);
    let bound, active;
    for (const draw of draws) {
        if (active !== draw.mode) {
            active = draw.mode;
            pass.setPipeline(s.cameraPipelines[active]);
            pass.setBindGroup(0, s.frame.groups[active]);
            bound = null;
        }
        if (bound !== draw.group) {
            pass.setBindGroup(1, draw.group);
            bound = draw.group;
        }
        pass.draw(draw.count, 1, draw.first);
    }
    pass.end();
    device.queue.submit([encoder.finish()]);
    return 1;
});
// clang-format on
#endif

/**
 * @brief Map a texture's selected UV set through its affine transform.
 * @param texture Optional texture view, null maps to the origin.
 * @param vertex Captured vertex after skinning and morphing.
 * @return Top-down texture coordinates.
 */
glm::vec2 Coordinates(
    const std::shared_ptr<const Texture>& texture,
    const Detail::CapturedVertex&         vertex) {
    if (!texture) {
        return {};
    }
    const auto  uv = vertex.uv_.at(texture->Coordinates().channel_);
    const auto& m  = texture->UvTransform();
    return {m[0] * uv.x + m[1] * uv.y + m[2], m[4] * uv.x + m[5] * uv.y + m[6]};
}

/**
 * @brief Identify surfaces that blend over the shaded camera backdrop.
 * @param material Resolved camera material including inherited opacity.
 * @return True for ordinary source-over surfaces and portal graphs.
 */
bool UsesSourceOver(const MeshMaterial& material) noexcept {
    return material.RasterBlendMode() == MaterialBlendMode::NORMAL || material.HasRayPortal();
}

/**
 * @brief Encode linear scene radiance for a normalized canvas clear.
 * @param x Exposed channel value.
 * @return sRGB channel in the unit interval.
 */
float Encode(float x) noexcept {
    x = std::clamp(x, 0.f, 1.f);
    return x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f;
}

/**
 * @brief Pack view, light and exposure records in the WebGPU uniform layout.
 * @param frame Captured camera, lighting and environment bindings.
 * @param exposure Linear gain for the display transform.
 * @param height Frame height for bottom-up material sampling.
 * @param srgb Encode RGB for display when true, otherwise preserve the linear channels.
 * @param highQuality Apply the scene's slope-space GGX filter independently of shadow maps.
 * @return Complete uniform block with unused light slots cleared.
 */
auto Uniforms(
    const Detail::SceneCapture& frame,
    float                       exposure,
    int                         height,
    bool                        srgb,
    bool                        highQuality) {
    const auto&                                                      light = frame.lighting_;
    std::array<glm::vec4, 15 + 4 * Detail::SceneLighting::capacity_> data{};
    static_assert(sizeof(data) == 4336);
    const auto [left, right, bottom, top] = frame.bounds_;
    auto projection                       = frame.orthographic_
                                                ? glm::orthoRH_ZO(left, right, bottom, top, frame.near_, frame.far_)
                                                : glm::frustumRH_ZO(left, right, bottom, top, frame.near_, frame.far_);
    if (!frame.orthographic_ && std::isinf(frame.far_)) {
        projection[2][2] = -1;
        projection[3][2] = -frame.near_;
    }
    const auto matrix =
        projection * glm::lookAtRH(frame.eye_, frame.eye_ + frame.forward_, frame.up_);
    for (unsigned i = 0; i < 4; ++i) {
        data[i] = matrix[i];
    }
    data[4] = {frame.eye_, exposure};
    data[5] = {glm::vec3{light.ambient_}, light.camera_.w};
    std::ranges::copy(light.diffuse_gradient_, data.begin() + 6);
    /*
     * Gradient RGB contains lighting. Its spare lanes hold the constant view direction
     * for orthographic projections, or zero for perspective projections.
     */
    for (unsigned i = 0; i < 3; ++i) {
        data[6 + i].w = frame.orthographic_ ? -frame.forward_[i] : 0.f;
    }
    data[9]  = frame.environment_rotation_;
    data[10] = frame.sky_rotation_;
    /*
     * Negative gain signals an RGBM texture. Half-float panoramas store linear radiance.
     */
    const auto gain = [](const auto& texture, float intensity) {
        return texture ? (texture->IsRgba16f() ? intensity : -intensity) : 0.f;
    };
    data[11] = {
        gain(frame.environment_, frame.environment_intensity_),
        gain(frame.sky_, frame.sky_intensity_),
        frame.sky_level_,
        static_cast<float>(height)};
    for (unsigned i = 0; i < static_cast<unsigned>(light.camera_.w); ++i) {
        data[12 + 4 * i]   = light.lights_[i];
        data[13 + 4 * i]   = light.energy_[i];
        data[14 + 4 * i]   = light.cones_[i];
        data[15 + 4 * i].x = light.light_decay_[i / 4][i % 4];
    }
    /*
     * Only XYZ participates in the camera basis. Bit zero of right.w selects
     * the output transfer and bit one selects the GGX pixel filter.
     */
    data[data.size() - 3]  = {frame.right_, float(unsigned(srgb) | (unsigned(highQuality) << 1))};
    const unsigned uv      = (frame.geometry_fields_ & Detail::kPrimaryUvFields) ? 1u : 0u;
    const unsigned tangent = (frame.geometry_fields_ & Detail::kUvTangentFields) ? 2u : 0u;
    const unsigned rest    = (frame.geometry_fields_ & Detail::kRestPositionField) ? 4u : 0u;
    data[data.size() - 2]  = {frame.up_, float(uv | tangent | rest)};
    data.back()            = {
        frame.forward_,
        (frame.geometry_fields_ & Detail::kVertexColorFields) ? 2.f
                   : (frame.geometry_fields_ & Detail::kTangentFields)   ? 1.f
                                                                         : 0.f};
    return data;
}

}

#if defined(NXR_RENDER_HAS_DAWN)
/**
 * @brief Create persistent native resources for offscreen WebGPU draws.
 * @param width Horizontal pixel count.
 * @param height Vertical pixel count.
 * @param samples Forward coverage sample count, either one or four.
 * @throws std::invalid_argument If the extent is empty or the sample count unsupported.
 * @throws std::runtime_error On device or WGSL failure.
 */
WebGpuRenderer::WebGpuRenderer(int width, int height, unsigned samples) {
    SetSize(width, height);
    target_ = std::make_unique<Detail::DawnTarget>(kForward, samples);
}

/**
 * @brief Release native GPU resources before returning to the application.
 */
WebGpuRenderer::~WebGpuRenderer() = default;

/**
 * @brief Submit the ordinary offscreen scene and wait for its final color write.
 * @param scene Borrowed scene with live graph bindings.
 * @param camera Camera used to record this frame.
 * @throws std::exception For invalid inputs or a device completion failure.
 */
void WebGpuRenderer::RenderOffscreenAndWait(const Scene& scene, const Camera& camera) {
    if (Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("Dawn submission failed");
    }
    Detail::WaitForDawnDraws();
}

/**
 * @brief Submit one frame and copy its resolved sRGB pixels.
 * @param scene Animated scene borrowed until submission.
 * @param camera View and projection source.
 * @return Owned tightly packed RGBA image.
 * @throws std::exception For invalid scene data or GPU readback failure.
 */
Image WebGpuRenderer::RenderToImage(const Scene& scene, const Camera& camera) {
    if (Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("Dawn submission failed");
    }
    return target_->Read();
}

/**
 * @brief Inspect the lifetime pipeline creation count.
 * @return Count unaffected by resizing and material edits.
 */
std::uint64_t WebGpuRenderer::ForwardPipelineBuildCount() const noexcept {
    return target_->BuildCount();
}

/**
 * @brief Return the adapter selected at construction.
 * @return Process-lifetime native device name.
 */
std::string_view WebGpuRenderer::GetDriverName() const noexcept {
    return Detail::RasterDawnDevice().name_;
}
#else
/**
 * @brief Create a persistent browser presentation context.
 * @param width Drawing buffer width in pixels.
 * @param height Drawing buffer height in pixels.
 * @param canvasId Borrowed UTF-8 element id.
 * @param samples Forward coverage sample count, either one or four.
 * @throws std::invalid_argument For invalid id, dimensions or sample count.
 * @throws std::runtime_error If device creation fails.
 */
WebGpuRenderer::WebGpuRenderer(int width, int height, std::string_view canvasId, unsigned samples) {
    if (samples != 1 && samples != 4) {
        throw std::invalid_argument("WebGPU supports one or four raster samples");
    }
    SetSize(width, height);
    if (canvasId.empty() || canvasId.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid canvas id");
    }
    static_assert(sizeof(Detail::RectAreaTables().front()) * 2 == 32768);
    static_assert(sizeof(Detail::ForwardGgx()) == 14336);
    handle_ = NxrOpenCanvas(
        std::string{canvasId}.c_str(),
        kForward,
        Detail::RectAreaTables().data(),
        Detail::ForwardGgx().data(),
        Detail::ClosureLookup()->PixelBytes().data(),
        Detail::kClosureLookupSize.height_,
        samples,
        sizeof(Detail::ShadowUniforms));
    if (!handle_) {
        throw std::runtime_error("Cannot open the WebGPU canvas");
    }
}

/**
 * @brief Dispose of the browser context before releasing image owners.
 */
WebGpuRenderer::~WebGpuRenderer() {
    NxrCloseCanvas(handle_);
}
#endif

/**
 * @brief Set the dimensions applied on the next submission.
 * @param width Positive width in pixels.
 * @param height Positive height in pixels.
 * @throws std::invalid_argument For an empty drawing buffer.
 */
void WebGpuRenderer::SetSize(int width, int height) {
    if (width <= 0 || height <= 0) {
        throw std::invalid_argument("Invalid canvas size");
    }
    size_ = {width, height};
}

/**
 * @brief Retain the storage behind the browser texture cache key.
 * @param texture Optional image or UV view.
 * @return Key of the base image, zero for opaque white.
 */
std::uintptr_t WebGpuRenderer::Bind(const std::shared_ptr<const Texture>& texture) {
    if (!texture) {
        return 0;
    }
    const auto& owner = Texture::ImageSource(texture);
    pending_.push_back(owner);
    const auto     id      = reinterpret_cast<std::uintptr_t>(owner.get());
    const auto     size    = owner->GetImage().size_;
    const auto&    sampler = owner->Sampling();
    const unsigned flags   = unsigned(sampler.wrap_u_) | unsigned(sampler.wrap_v_) << 2 |
                           unsigned(sampler.minification_) << 4 |
                           unsigned(sampler.magnification_) << 5;
#if defined(NXR_RENDER_HAS_DAWN)
    target_->Bind(
        id,
        owner->PixelBytes().data(),
        size,
        owner->IsRgba16f() ? 2 : int(owner->ColorSpace()),
        flags);
#else
    NxrBindImage(
        handle_,
        id,
        owner->PixelBytes().data(),
        size.width_,
        size.height_,
        owner->IsRgba16f() ? 2 : int(owner->ColorSpace()),
        flags);
#endif
    return id;
}

/**
 * @brief Submit a deformed triangle range once per selected light face.
 * @param frame Camera triangles and light projections from the same snapshot.
 * @param caster Caster index for face culling.
 * @param firstFace First captured triangle for auxiliary mask UVs.
 * @param first Starting device vertex, including the optional sky triangle.
 * @param count Number of deformed vertices.
 * @throws std::length_error If mask offsets cannot fit the instance command.
 */
void WebGpuRenderer::Cast(
    const Detail::SceneCapture& frame,
    std::size_t                 caster,
    std::size_t                 firstFace,
    unsigned                    first,
    unsigned                    count) {
    const auto&              plan = *frame.shadows_;
    const auto&              draw = frame.draws_[plan.casters_[caster]];
    const Detail::ShadowDraw shadow{draw};

    /*
     * Preserve the camera vertex order even for a mirrored placement.
     * Bits 0..4 select the face, 5..6 select the corrected cull policy.
     */
    unsigned command     = (static_cast<unsigned>(shadow.side_) ^ unsigned(shadow.mirrored_)) << 5;
    std::uintptr_t color = 0, alpha = 0;
    const auto&    settings = draw.Material().clipping_;
    const auto     planes   = frame.local_clipping_ && settings.clip_shadows_
                                  ? settings.Planes()
                                  : std::span<const ClippingPlane>{};
    if (shadow.alpha_mask_ || !planes.empty()) {
        /*
         * Store a one-based row offset above the seven command bits.
         * Negative counts reject only fragments outside every half-space.
         */
        if (angular_.size() >= (std::numeric_limits<unsigned>::max() >> 7)) {
            throw std::length_error("WebGPU shadow mask exceeds the instance command range");
        }
        command |= static_cast<unsigned>(angular_.size() + 1) << 7;
        const float clipCount = static_cast<float>(planes.size());
        angular_.emplace_back(
            shadow.coverage_.x,
            shadow.alpha_mask_ ? shadow.coverage_.y : 0.f,
            float(first),
            settings.clip_intersection_ ? -clipCount : clipCount);
        for (const auto& plane : planes) {
            const auto& n = plane.normal_;
            angular_.emplace_back(n.x_, n.y_, n.z_, plane.constant_);
        }
        if (shadow.alpha_mask_) {
            /*
             * Shadow coverage can use an independent UV set and transform.
             * The same UV rows serve all six point-light faces.
             */
            const auto& base = draw.Material().map_;
            color            = Bind(base);
            alpha            = Bind(shadow.alpha_map_);
            for (unsigned i = 0; i < count / 3; ++i) {
                for (const auto id : frame.faces_[firstFace + i].vertices_) {
                    const auto& vertex = frame.vertices_[id];
                    angular_.emplace_back(
                        Coordinates(base, vertex), Coordinates(shadow.alpha_map_, vertex));
                }
            }
        }
    }
    plan.ForEachCasterFace(caster, [&](unsigned face, bool) {
        const auto tile = plan.Tile(face);
#if defined(NXR_RENDER_HAS_DAWN)
        target_->Cast(first, count, command | face, tile, {color, alpha});
#else
        NxrDrawRange(handle_, first, count, color, alpha, 0, 0, command | face,
                     tile.x_, tile.y_, tile.width_);
#endif
    });
}

/**
 * @brief Expand deformation once and submit light depth before camera shading.
 * @param scene Scene borrowed until submission.
 * @param camera Projection borrowed until submission.
 * @return Rendered for a submitted frame, surface lost for an unavailable device.
 * @throws std::exception For invalid camera, geometry or texture inputs.
 */
FrameStatus WebGpuRenderer::Render(const Scene& scene, const Camera& camera) {
    /*
     * Select the forward variant before capture binds object and matrix operands.
     * Only generated tangent directions and vertex color are needed in the raster stream.
     */
    auto frame = Detail::CaptureScene(scene, camera, size_, Detail::CaptureShading::FORWARD);
    /*
     * The camera can override a caster material. Original depth packets
     * follow the camera draws and are skipped entirely on a cache hit.
     */
    const auto*              plan      = frame.shadows_.get();
    const auto               cameraEnd = plan ? plan->standalone_first_ : frame.draws_.size();
    bool                     redraw    = false;
    std::vector<std::size_t> casterSlots;
    if (plan) {
        if (!shadow_cache_) {
            shadow_cache_ = std::make_unique<Detail::ShadowAtlasCache>();
        }
        if (!shadow_valid_) {
            shadow_cache_->Invalidate();
        }
        shadow_valid_ = false;
        redraw        = !shadow_cache_->MatchOrRemember(frame.draws_, *plan);
        if (redraw) {
            /*
             * Culling and camera overrides can reorder caster indices.
             * Zero marks a range used only by the camera.
             */
            casterSlots.resize(frame.draws_.size());
            for (std::size_t i = 0; i < plan->casters_.size(); ++i) {
                casterSlots[plan->casters_[i]] = i + 1;
            }
        }
    } else {
        shadow_valid_ = false;
    }
    std::vector<glm::vec4> positions;
    const auto             append = [&](std::uint32_t index) {
        const auto& draw     = frame.draws_[index];
        const auto  geometry = Detail::ResolveCapturedMesh(draw);
        if (!geometry) {
            return;
        }
        const auto fields = Detail::GeometryFields(draw.Material().Standard());
        frame.geometry_fields_ |= fields;
        const auto tangent = (fields & Detail::kTangentFields) ? Detail::CapturedTangent::DIRECTION
                                                                           : Detail::CapturedTangent::NONE;
        Detail::AppendCapturedMesh(
            frame, index, *geometry, positions, tangent, (fields & Detail::kUvTangentFields) != 0);
    };

    /*
     * Scene capture preserves traversal order and the shadow plan owns the
     * original packet indices. Ordinary transparent objects and portals need
     * the same back-to-front order, including distinct instance transforms.
     * Leave adjacent volume filter and source packets in their original order.
     */
    using BlendKey = std::tuple<float, float, float, std::uint64_t, std::uint32_t>;
    std::vector<BlendKey> blended;
    for (std::uint32_t index = 0; index < (redraw ? frame.draws_.size() : cameraEnd); ++index) {
        const auto& draw = frame.draws_[index];
        if (index >= cameraEnd || !UsesSourceOver(draw.Material())) {
            append(index);
            continue;
        }
        const auto center = draw.geometry_->SortCenter();
        const auto world  = draw.model_ * glm::vec4{center.x_, center.y_, center.z_, 1};
        const auto depth  = glm::dot(frame.forward_, frame.eye_ - glm::vec3{world});
        blended.emplace_back(
            draw.group_order_,
            draw.render_order_,
            std::isfinite(depth) ? depth : std::numeric_limits<float>::infinity(),
            draw.sort_id_,
            index);
    }
    if (blended.size() > 1) {
        std::ranges::sort(blended);
    }
    for (const auto& key : blended) {
        append(std::get<std::uint32_t>(key));
    }
    const auto exposure = std::exp2(camera.ExposureStops());
    const auto uniform =
        Uniforms(frame, exposure, size_.height_, srgb_, scene.IsHighQualityRenderingEnabled());
    /*
     * The clear bypasses the fragment shader. Apply the same exposure and output
     * transfer once so an empty pixel agrees with an equally bright emissive surface.
     */
    const auto bg      = frame.background_;
    const auto channel = [&](float value) {
        const float exposed = value * exposure;
        return srgb_ ? Encode(exposed) : std::clamp(exposed, 0.f, 1.f);
    };
    const glm::vec4 clear{channel(bg.r_), channel(bg.g_), channel(bg.b_), bg.a_};
    vertices_.clear();
    angular_.clear();
    if (closures_) {
        closures_->BeginFrame();
    }
    vertices_.reserve((frame.faces_.size() + 1) * 21);
    pending_.clear();
#if defined(NXR_RENDER_HAS_DAWN)
    target_->Begin();
#else
    NxrBindImage(handle_, 0, nullptr, 1, 1, 0, 0);
#endif
    if (frame.sky_) {
        /*
         * The oversized sky triangle interpolates unnormalized rays across the entire viewport.
         * Orthographic corners share one direction independent of their pixel position.
         */
        const auto [left, right, bottom, top] = frame.bounds_;
        for (const glm::vec2 p : {
                 glm::vec2{-1, -1},
                 glm::vec2{ 3, -1},
                 glm::vec2{-1,  3}
        }) {
            auto ray = frame.forward_;
            if (!frame.orthographic_) {
                ray = ray * frame.near_ + frame.right_ * glm::mix(left, right, p.x * 0.5f + 0.5f) +
                      frame.up_ * glm::mix(bottom, top, p.y * 0.5f + 0.5f);
            }
            vertices_.emplace_back(p, 0, -1);
            vertices_.emplace_back(ray, 0);
            vertices_.resize(vertices_.size() + 5, glm::vec4{0});
        }
#if defined(NXR_RENDER_HAS_DAWN)
        target_->Draw(0, 3, {});
#else
        NxrDrawRange(handle_, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0);
#endif
    }
    /*
     * An optional prefix in the existing program buffer carries generated
     * directions, layer bindings, unmultiplied colors, UVs and tangents.
     * A single surface otherwise stores only map-transformed UVs. Indices
     * include the background triangle. Neither the vertex format nor
     * bind groups depend on which attributes the current graph uses.
     */
    const auto attributes = static_cast<unsigned>(uniform.back().w);
    const auto uvMask     = static_cast<unsigned>(uniform[uniform.size() - 2].w);
    const auto uvPlanes   = uvMask & 1u;
    const auto stride     = attributes + std::popcount(uvMask);
    if (stride) {
        angular_.resize(stride * (vertices_.size() / 7 + frame.faces_.size() * 3), glm::vec4{});
    }
    std::size_t index = 0;
    while (index < frame.faces_.size()) {
        const auto  firstFace  = index;
        const auto  first      = vertices_.size() / 7;
        const auto  drawId     = frame.faces_[index].draw_;
        const auto& draw       = frame.draws_[drawId];
        const auto& material   = draw.Material();
        const auto* pbr        = material.Standard();
        const auto* surface    = material.Surface();
        const auto  emit       = surface ? surface->emissive_ : Color{};
        const auto  strength   = surface ? surface->emissive_intensity_ : 0.f;
        const auto  glow       = surface ? surface->emissive_map_ : nullptr;
        const auto  parameters = pbr ? pbr->metallic_roughness_map_ : nullptr;
        const auto  normal     = surface ? surface->normal_map_ : nullptr;
        auto        base       = draw.MaterialColor();
        Detail::ForwardClosureTable::Binding binding{
            0.f, {material.map_, glow, normal, parameters}
        };
        glm::vec2 response{};
        if (pbr && pbr->closures_) {
            if (!closures_) {
                closures_ = std::make_unique<Detail::ForwardClosureTable>();
                closures_->BeginFrame();
            }
            binding = closures_->Pack(*pbr->closures_, angular_);
            base    = draw.ApplyInstanceTint({1, 1, 1, base.a_});
        } else {
            response = Detail::PackForwardResponse(pbr, angular_);
        }
        const auto& [root, maps] = binding;
        const glm::vec4 tint{base.r_, base.g_, base.b_, material.Opacity() * base.a_};
        const bool      filter =
            !material.Lit() && material.RasterBlendMode() == MaterialBlendMode::MULTIPLY;
        const float specular = material.Lit() ? response.y : filter ? -2.f : -1.f;

        /*
         * Keep the original triangle order for Parametric. The vertex
         * shader decodes a mirror flag above the normal-space tags and
         * the -1 closure tag, preserving a single front-face pipeline.
         */
        const float mirror = glm::determinant(glm::mat3{draw.model_}) < 0.f ? 8.f : 0.f;
        const float flags =
            mirror + (plan && draw.receive_shadow_ && material.ReceivesShadows() ? 16.f : 0.f);
        do {
            const auto& face = frame.faces_[index];
            for (unsigned corner = 0; corner < 3; ++corner) {
                const auto  vertex = face.vertices_[corner];
                const auto& v      = frame.vertices_[vertex];
                if (stride) {
                    const auto offset = stride * (vertices_.size() / 7);
                    const auto axis   = vertex < frame.generated_tangents_.size()
                                            ? frame.generated_tangents_[vertex]
                                            : glm::vec3{};
                    if (attributes) {
                        angular_[offset] = {axis, float(draw.color_binding_)};
                    }
                    if (attributes == 2) {
                        angular_[offset + 1] = v.color_;
                    }
                    if (uvPlanes) {
                        angular_[offset + attributes] = {v.uv_[0], 0.f, 0.f};
                    }
                    if ((uvMask & 4u) && vertex < frame.rest_positions_.size()) {
                        angular_[offset + stride - 1] = {frame.rest_positions_[vertex], 0.f};
                    }
                    if (uvMask & 2u) {
                        angular_[offset + attributes + uvPlanes] = {v.tangent_, v.tangent_sign_};
                    }
                }
                const auto position = glm::vec3{frame.primitives_[index].positions_[corner]};
                const auto n        = glm::dot(v.normal_, v.normal_) > 0 ? v.normal_ : face.normal_;
                vertices_.emplace_back(position, pbr ? pbr->roughness_ : 1.f);
                vertices_.emplace_back(n, pbr ? pbr->metalness_ : 0.f);
                vertices_.push_back(draw.color_binding_ ? tint : tint * v.color_);
                if (root > 0) {
                    /*
                     * Preserve all four coordinate sets until the fragment selects a leaf.
                     * A negative normal space identifies this alternate vertex payload.
                     */
                    /*
                     * The table owns leaf emission. Its vacant vertex lanes
                     * carry the instance-dependent medium across every leaf.
                     */
                    const auto filterTint = pbr->attenuation_color_;
                    vertices_.emplace_back(filterTint.r_, filterTint.g_, filterTint.b_, 0.f);
                    vertices_.emplace_back(v.uv_[0], v.uv_[1]);
                    vertices_.emplace_back(v.uv_[2], v.uv_[3]);
                    vertices_.emplace_back(0.f, 0.f, root, flags - 1.f);
                    continue;
                }
                vertices_.emplace_back(
                    emit.r_ * strength, emit.g_ * strength, emit.b_ * strength, specular);
                vertices_.emplace_back(Coordinates(material.map_, v), Coordinates(glow, v));
                vertices_.emplace_back(
                    Coordinates(normal, v),
                    normal ? surface->normal_scale_.x_ : 0.f,
                    normal ? surface->normal_scale_.y_ : 0.f);
                vertices_.emplace_back(
                    Coordinates(parameters, v),
                    response.x,
                    flags + (normal ? static_cast<float>(surface->normal_map_space_) : 0.f));
            }
            ++index;
        } while (index < frame.faces_.size() && frame.faces_[index].draw_ == drawId);
        if (redraw && casterSlots[drawId]) {
            Cast(frame, casterSlots[drawId] - 1, firstFace, first, vertices_.size() / 7 - first);
        }
        if (drawId >= cameraEnd) {
            continue;
        }
        const std::array keys{Bind(maps[0]), Bind(maps[1]), Bind(maps[2]), Bind(maps[3])};
        /*
         * A matte covers depth like an opaque object. Blending zero alpha
         * would incorrectly reveal an earlier draw. Choose the state from
         * the reachable leaves, independently of their animated weights.
         */
        const bool matte = pbr && (pbr->closures_ ? pbr->closures_->holdout_
                                                  : pbr->microfacet_ == MicrofacetModel::HOLDOUT);
        const bool readOnly =
            material.depth_test_ && UsesSourceOver(material) && !draw.DepthWrite();
        const auto mode = matte      ? Detail::ForwardPass::MATTE
                          : filter   ? Detail::ForwardPass::ABSORPTION
                          : readOnly ? Detail::ForwardPass::READ_ONLY
                                     : Detail::ForwardPass::BLEND;
#if defined(NXR_RENDER_HAS_DAWN)
        target_->Draw(first, vertices_.size() / 7 - first, keys, mode);
#else
        NxrDrawRange(
            handle_,
            first,
            vertices_.size() / 7 - first,
            keys[0],
            keys[1],
            keys[2],
            keys[3],
            static_cast<unsigned>(mode),
            0,
            0,
            0);
#endif
    }
#if defined(NXR_RENDER_HAS_DAWN)
    target_->Submit(
        size_,
        uniform,
        vertices_,
        angular_,
        clear,
        Bind(frame.environment_),
        Bind(frame.sky_),
        plan,
        redraw);
    const bool submitted = true;
#else
    const auto atlas     = plan ? plan->Extent() : PixelSize{1, 1};
    const auto submitted = NxrPresentCanvas(
        handle_,
        size_.width_,
        size_.height_,
        uniform.data(),
        vertices_.data(),
        vertices_.size() * sizeof(glm::vec4),
        angular_.data(),
        angular_.size() * sizeof(glm::vec4),
        &clear.x,
        Bind(frame.environment_),
        Bind(frame.sky_),
        plan ? &plan->uniforms_ : nullptr,
        atlas.width_,
        atlas.height_,
        redraw);
#endif
    /*
     * Commit cache residency only after the queue accepts both passes.
     */
    shadow_valid_ = submitted && plan;
    shadow_passes_ += submitted && redraw;
    if (closures_) {
        closures_->EndFrame();
    }
    textures_.swap(pending_);
    pending_.clear();
    return submitted ? FrameStatus::RENDERED : FrameStatus::SURFACE_LOST;
}

}
