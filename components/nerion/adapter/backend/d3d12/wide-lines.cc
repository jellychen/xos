/**
 * @file wide-lines.cc
 * @brief Record clipped wide-line instances and cache their native endpoint streams.
 */

#include "encoder.h"
#include "root-bindings.h"
#include "../../wide-line-endpoints.h"
#include "../../wide-line-uniforms.h"

#include <cstddef>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail::D3D {

/*
 * Match the raw loads in WideLineVertex and WideLineQuadVertex. The input
 * assembler never sees these streams, so it cannot validate the byte layout.
 */
static_assert(sizeof(WideLineEndpoints) == 24 && offsetof(WideLineEndpoints, end_) == 12);
static_assert(sizeof(LineSegment) == 96 && offsetof(LineSegment, end_) == 12);
static_assert(offsetof(LineSegment, start_color_) == 24 && offsetof(LineSegment, end_color_) == 40);
static_assert(offsetof(LineSegment, start_distance_) == 56);
static_assert(offsetof(LineSegment, previous_) == 64 && offsetof(LineSegment, next_) == 80);
static_assert(offsetof(LineSegment, has_previous_) == 76 && offsetof(LineSegment, has_next_) == 92);

/**
 * @brief Upload only the endpoints for the independent solid screen-space shader.
 * @param geometry Immutable geometry shared by the full and compact layouts.
 * @return Native buffer retained both in the cache and through the active frame.
 */
ID3D12Resource* Encoder::GetWideLineEndpoints(const std::shared_ptr<const Geometry>& geometry) {
    auto [entry, created] = wide_line_endpoints_.try_emplace(geometry);
    auto& buffer          = entry->second;
    if (created) {
        /*
         * Compact strokes carry only the endpoint positions. Upload them directly
         * into the leased staging page to avoid a second CPU copy or transient buffer.
         */
        const auto segments = geometry->WideLineSegments();
        const auto bytes    = segments.size() * sizeof(WideLineEndpoints);
        const auto upload   = slot_->Upload(device_, bytes, 16);
        WriteWideLineEndpoints(segments, {upload.data_, bytes});
        buffer = Allocate(
            device_,
            BufferDescription(bytes),
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_COMMON);
        auto* list = slot_->list_.Get();
        list->CopyBufferRegion(buffer.Get(), 0, upload.resource_, upload.offset_, bytes);
        Transition(
            list,
            buffer.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    slot_->references_.emplace_back(buffer);
    return buffer.Get();
}

/**
 * @brief Expand full strips or compact quads on the GPU, preserving their original instance order.
 * @param frame Camera and projected clipping equations.
 * @param pass Receiving View size, pixel ratio and sample offset.
 * @param draw Authored line options and the visible range from the scene culler.
 * @param target Rendered image shape, depth and sample count.
 */
void Encoder::DrawWideLines(
    const Frame&    frame,
    const DrawPass& pass,
    const Draw&     draw,
    const Target&   target) {
    const bool quad     = WideLineUsesIndependentQuad(draw);
    const auto stride   = quad ? sizeof(WideLineEndpoints) : sizeof(LineSegment);
    const auto segments = draw.geometry_->WideLineSegments();

    /*
     * HLSL raw buffers take 32-bit byte offsets, even when the device address
     * and the native allocation size can address a larger buffer.
     */
    if (segments.size() > UINT_MAX / stride) {
        throw std::length_error("D3D12 wide-line stream exceeds native byte addressing");
    }
    auto* buffer = quad ? GetWideLineEndpoints(draw.geometry_)
                        : UploadGeometry(draw.geometry_).resource_.Get();

    /*
     * Both programs reuse the same clipping and viewport rules. Upload one block
     * for the whole stroke so all surviving ranges share the same material and camera data.
     */
    const auto& material = draw.Material();
    const auto  blend    = BindMaterialBlend(material, target.format_);
    const bool  coverage = draw.AlphaToCoverage();
    const auto  style    = MakeWideLineUniforms(
        draw, pass, target.size_, frame.lighting_[pass.lighting_], target.samples_ == 1);
    const auto upload =
        slot_->Upload(device_, sizeof(style), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(upload.data_, &style, sizeof(style));
    auto* list = slot_->list_.Get();
    list->SetGraphicsRootConstantBufferView(4, upload.Address());
    list->SetGraphicsRootShaderResourceView(6, buffer->GetGPUVirtualAddress());
    BindRasterMaterial(
        frame,
        PackTextureUv({}, false),
        draw.raster_material_,
        blend.source_scale_ ? &*blend.source_scale_ : nullptr);
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    BindPipeline(
        {.program_            = quad ? Program::WIDE_LINE_QUAD : Program::WIDE_LINE,
         .format_             = target.format_,
         .samples_            = target.samples_,
         .blend_              = blend.key_,
         .compare_            = material.depth_func_,
         .depth_test_         = material.depth_test_,
         .depth_write_        = draw.DepthWrite(),
         .color_write_        = material.color_write_,
         .alpha_coverage_     = coverage,
         .scale_blend_source_ = bool(blend.source_scale_)},
        draw.DepthBias());

    /*
     * Culling can leave gaps in the immutable stream. Root constants select each
     * surviving run while all commands keep the same GPU resource and PSO.
     */
    const unsigned vertices = quad ? 4u : WideLineVertexCount(style);
    draw.ForEachVisibleInstanceRange([&](UINT first, UINT count) {
        list->SetGraphicsRoot32BitConstant(0, first, kCoverageWord);
        list->DrawInstanced(vertices, count, 0, 0);
    });
}

}  // namespace XOS::Nerion::Detail::D3D
