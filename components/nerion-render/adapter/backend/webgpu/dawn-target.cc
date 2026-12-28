/**
 * @file dawn-target.cc
 * @brief Submit native WebGPU draws and resolve sRGB pixels without a browser.
 */

#include "dawn-target.h"
#include "../../../svm/forward/closure-lookup.h"
#include "../../rect-area-tables.h"
#include "../../../scene/ibl/forward-ggx.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Build a fixed layout from the shared shader module.
 * @param pass Color blending or shadow depth operation.
 * @return Pipeline validated on the selected device.
 * @throws std::runtime_error On WebGPU validation failure.
 */
wgpu::RenderPipeline DawnTarget::CreatePipeline(Pass pass) const {
    std::array<wgpu::VertexAttribute, 7> attributes;
    for (unsigned i = 0; i < attributes.size(); ++i) {
        attributes[i].shaderLocation = i;
        attributes[i].format         = wgpu::VertexFormat::Float32x4;
        attributes[i].offset         = i * sizeof(glm::vec4);
    }
    wgpu::VertexBufferLayout stream;
    stream.attributeCount = attributes.size();
    stream.attributes     = attributes.data();
    stream.arrayStride    = attributes.size() * sizeof(glm::vec4);
    wgpu::BlendState blend;
    blend.color.srcFactor = blend.alpha.srcFactor = wgpu::BlendFactor::One;
    blend.color.dstFactor = blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    target.blend  = pass == Pass::MATTE ? nullptr : &blend;
    wgpu::FragmentState fragment;
    fragment.module      = shader_;
    fragment.entryPoint  = pass == Pass::MATTE ? "shadeMatte" : "shade";
    fragment.targetCount = 1;
    fragment.targets     = &target;
    wgpu::DepthStencilState depth;
    depth.format            = wgpu::TextureFormat::Depth24Plus;
    depth.depthWriteEnabled = pass != Pass::READ_ONLY;
    depth.depthCompare      = wgpu::CompareFunction::LessEqual;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.vertex.module      = shader_;
    descriptor.vertex.entryPoint  = "project";
    descriptor.vertex.bufferCount = 1;
    descriptor.vertex.buffers     = &stream;
    descriptor.fragment           = &fragment;
    descriptor.depthStencil       = &depth;
    descriptor.multisample.count  = samples_;

    /*
     * Source RGB contains transmittance. Filtering must leave coverage
     * and the original opaque depth available for subsequent volumes.
     */
    if (pass == Pass::ABSORPTION) {
        blend.color.srcFactor   = wgpu::BlendFactor::Zero;
        blend.color.dstFactor   = wgpu::BlendFactor::Src;
        blend.alpha.srcFactor   = wgpu::BlendFactor::Zero;
        blend.alpha.dstFactor   = wgpu::BlendFactor::One;
        depth.depthWriteEnabled = false;
    }
    /*
     * Depth reads position only. Material opacity is evaluated from
     * caster records and does not need the other six vertex attributes.
     */
    if (pass == Pass::SHADOW) {
        stream.attributeCount        = 1;
        descriptor.vertex.entryPoint = "projectCaster";
        descriptor.multisample.count = 1;
        fragment.entryPoint          = "cover";
        fragment.targetCount         = 0;
        fragment.targets             = nullptr;
        depth.format                 = wgpu::TextureFormat::Depth32Float;
        depth.depthCompare           = wgpu::CompareFunction::Less;
    }
    gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
    auto pipeline = gpu_.device_.CreateRenderPipeline(&descriptor);
    gpu_.Check();
    return pipeline;
}

/**
 * @brief Compile the forward pipeline once and retain immutable light tables.
 * @param source WebGPU shader source.
 * @param samples Fixed coverage sample count.
 * @throws std::invalid_argument For an unsupported sample count.
 * @throws std::runtime_error On device or pipeline validation failure.
 */
DawnTarget::DawnTarget(std::string_view source, unsigned samples)
    : gpu_(RasterDawnDevice()), samples_(samples) {
    if (samples != 1 && samples != 4) {
        throw std::invalid_argument("WebGPU supports one or four raster samples");
    }
    shader_               = gpu_.Shader(source);
    forward_[0].pipeline_ = CreatePipeline(Pass::BLEND);
    ++builds_;
    shadow_pipeline_ = CreatePipeline(Pass::SHADOW);
    shadow_uniform_  = gpu_.Buffer(
        wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, sizeof(ShadowUniforms));

    /*
     * The first section holds both area-light tables. GGX follows at byte 32768.
     */
    static_assert(sizeof(RectAreaTables().front()) * 2 == 32768);
    static_assert(sizeof(ForwardGgx()) == 14336);
    optical_ = gpu_.Buffer(wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst, 47104);
    gpu_.queue_.WriteBuffer(optical_, 0, RectAreaTables().data(), 32768);
    gpu_.queue_.WriteBuffer(optical_, 32768, ForwardGgx().data(), 14336);

    /*
     * Keep both rank and split-sum data in a single immutable half-float image.
     * Its view retains the allocation across material edits and framebuffer resizes.
     */
    const auto              texels = ClosureLookup()->PixelBytes();
    wgpu::TextureDescriptor lookup;
    lookup.format = wgpu::TextureFormat::RGBA16Float;
    lookup.size   = {kClosureLookupSize.width_, kClosureLookupSize.height_, 1};
    lookup.usage  = wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding;
    wgpu::TexelCopyTextureInfo destination;
    destination.texture = gpu_.device_.CreateTexture(&lookup);
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = lookup.size.width * 8u;
    gpu_.queue_.WriteTexture(
        &destination, texels.data(), texels.size_bytes(), &layout, &lookup.size);
    closure_lookup_ = destination.texture.CreateView();
    wgpu::SamplerDescriptor sampler;
    sampler.minFilter = sampler.magFilter = wgpu::FilterMode::Linear;
    linear_                               = gpu_.device_.CreateSampler(&sampler);
}

/**
 * @brief Reset the draw list and retain a white texture for unused slots.
 */
void DawnTarget::Begin() {
    ++epoch_;
    draws_.clear();
    casters_.clear();
    constexpr std::uint32_t kWhite = 0xffffffffu;
    Bind(0, &kWhite, {1, 1}, 0, 0);
}

/**
 * @brief Upload each immutable texture once while it remains in use.
 * @param id Pinned texture owner identity.
 * @param data Borrowed source bytes.
 * @param size Physical image dimensions.
 * @param format Encoding index in the WebGPU image contract.
 * @param flags Packed address and filter modes.
 * @throws std::length_error For unsupported dimensions.
 */
void DawnTarget::Bind(
    std::uintptr_t id,
    const void*    data,
    PixelSize      size,
    unsigned       format,
    unsigned       flags) {
    const auto [it, fresh] = images_.try_emplace(id);
    auto& image            = it->second;
    image.epoch_           = epoch_;
    if (!fresh) {
        return;
    }
    constexpr std::array kFormats{
        wgpu::TextureFormat::RGBA8Unorm,
        wgpu::TextureFormat::RGBA8UnormSrgb,
        wgpu::TextureFormat::RGBA16Float};
    constexpr std::array kWrap{
        wgpu::AddressMode::ClampToEdge, wgpu::AddressMode::Repeat, wgpu::AddressMode::MirrorRepeat};
    wgpu::TextureDescriptor descriptor;
    descriptor.size = {static_cast<unsigned>(size.width_), static_cast<unsigned>(size.height_), 1};
    if (std::max(descriptor.size.width, descriptor.size.height) >
        gpu_.limits_.maxTextureDimension2D) {
        images_.erase(it);
        throw std::length_error("Dawn texture dimensions exceed device limits");
    }
    descriptor.format = kFormats.at(format);
    descriptor.usage  = wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding;
    image.texture_    = gpu_.device_.CreateTexture(&descriptor);
    image.view_       = image.texture_.CreateView();
    wgpu::TexelCopyTextureInfo target;
    target.texture = image.texture_;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = size.width_ * (format == 2 ? 8u : 4u);
    gpu_.queue_.WriteTexture(
        &target, data, std::size_t(layout.bytesPerRow) * size.height_, &layout, &descriptor.size);
    wgpu::SamplerDescriptor sampler;
    sampler.addressModeU = kWrap.at(flags & 3u);
    sampler.addressModeV = kWrap.at((flags >> 2u) & 3u);
    sampler.minFilter    = flags & 16u ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
    sampler.magFilter    = flags & 32u ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
    image.sampler_       = gpu_.device_.CreateSampler(&sampler);
}

namespace {

/**
 * @brief Cache an immutable set of sampled images under its owning pipeline layout.
 * @param gpu Device and queue exclusively used by this renderer.
 * @param pipeline Pipeline whose automatic layout owns group one.
 * @param images Uploaded owner identities, including zero for white.
 * @param groups Per-layout cache retained while its textures remain live.
 * @param ids Ordered texture identities for this range.
 * @param epoch Current frame number.
 * @return Retained material bindings for a camera or shadow draw.
 * @throws std::out_of_range For images missing from this submission.
 * @throws std::runtime_error For invalid resource bindings.
 */
template <std::size_t Size>
wgpu::BindGroup ImageGroup(
    const DawnContext&                      gpu,
    const wgpu::RenderPipeline&             pipeline,
    const auto&                             images,
    auto&                                   groups,
    const std::array<std::uintptr_t, Size>& ids,
    std::uint64_t                           epoch) {
    auto& [group, active] = groups[ids];
    if (!group) {
        /*
         * Each image occupies a view and a sampler in adjacent slots.
         */
        std::array<wgpu::BindGroupEntry, 2 * Size> entries;
        for (unsigned i = 0; i < ids.size(); ++i) {
            const auto& image          = images.at(ids[i]);
            entries[2 * i].binding     = 2 * i;
            entries[2 * i].textureView = image.view_;
            entries[2 * i + 1].binding = 2 * i + 1;
            entries[2 * i + 1].sampler = image.sampler_;
        }
        wgpu::BindGroupDescriptor descriptor;
        descriptor.layout     = pipeline.GetBindGroupLayout(1);
        descriptor.entryCount = entries.size();
        descriptor.entries    = entries.data();
        gpu.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto created = gpu.device_.CreateBindGroup(&descriptor);
        gpu.Check();
        group = std::move(created);
    }
    active = epoch;
    return group;
}

}

/**
 * @brief Record a camera range with a reusable texture group.
 * @param first Starting vertex in the uploaded stream.
 * @param count Number of triangle vertices.
 * @param ids Pinned texture identities in shader slot order.
 * @param mode Cached camera blend state.
 * @throws std::out_of_range If a required texture was not registered.
 * @throws std::runtime_error For invalid resource bindings.
 */
void DawnTarget::Draw(
    unsigned                      first,
    unsigned                      count,
    std::array<std::uintptr_t, 4> ids,
    ForwardPass                   mode) {
    /*
     * Allocate a blend layout once, independent of node parameters and graph topology.
     */
    const auto slot    = static_cast<unsigned>(mode);
    auto&      forward = forward_[slot];
    if (!forward.pipeline_) {
        constexpr std::array kPasses{Pass::BLEND, Pass::MATTE, Pass::ABSORPTION, Pass::READ_ONLY};
        forward.pipeline_ = CreatePipeline(kPasses[slot]);
        ++builds_;
    }
    draws_.emplace_back(
        first,
        count,
        slot,
        ImageGroup(gpu_, forward.pipeline_, images_, forward.groups_, ids, epoch_));
}

/**
 * @brief Reuse contiguous caster vertices with identical tile and coverage rules.
 * @param first First camera stream vertex.
 * @param count Caster vertex count.
 * @param command Face, side and optional coverage index passed as firstInstance.
 * @param tile Atlas viewport and scissor.
 * @param ids Color and independent coverage texture keys.
 * @throws std::runtime_error For invalid resource bindings.
 */
void DawnTarget::Cast(
    unsigned                      first,
    unsigned                      count,
    unsigned                      command,
    PixelRect                     tile,
    std::array<std::uintptr_t, 2> ids) {
    auto mask = ImageGroup(gpu_, shadow_pipeline_, images_, masks_, ids, epoch_);
    if (!casters_.empty()) {
        auto& [start, length, prior, viewport, group] = casters_.back();
        if (prior == command && start + length == first && group.Get() == mask.Get()) {
            length += count;
            return;
        }
    }
    casters_.emplace_back(first, count, command, tile, std::move(mask));
}

/**
 * @brief Replace attachments only when the target dimensions change.
 * @param size Positive output pixel dimensions.
 * @throws std::length_error If the extent exceeds the adapter limit.
 */
void DawnTarget::Resize(PixelSize size) {
    if (size_.width_ == size.width_ && size_.height_ == size.height_) {
        return;
    }
    wgpu::TextureDescriptor descriptor;
    descriptor.size = {static_cast<unsigned>(size.width_), static_cast<unsigned>(size.height_), 1};
    if (std::max(descriptor.size.width, descriptor.size.height) >
        gpu_.limits_.maxTextureDimension2D) {
        throw std::length_error("Dawn framebuffer exceeds device limits");
    }
    descriptor.usage       = wgpu::TextureUsage::RenderAttachment;
    descriptor.format      = wgpu::TextureFormat::Depth24Plus;
    descriptor.sampleCount = samples_;
    depth_                 = gpu_.device_.CreateTexture(&descriptor);
    depth_view_            = depth_.CreateView();
    descriptor.format      = wgpu::TextureFormat::RGBA8Unorm;
    if (samples_ > 1) {
        color_      = gpu_.device_.CreateTexture(&descriptor);
        color_view_ = color_.CreateView();
    }
    descriptor.sampleCount = 1;
    descriptor.usage |= wgpu::TextureUsage::CopySrc;
    output_      = gpu_.device_.CreateTexture(&descriptor);
    output_view_ = output_.CreateView();
    size_        = size;
}

/**
 * @brief Keep shadow storage independent of the camera attachments.
 * @param plan Active projections or null when no receiver uses shadows.
 * @param redraw Whether this frame replaces the previous face depths.
 * @throws std::length_error For an atlas exceeding device limits.
 * @throws std::runtime_error When the depth group cannot be created.
 */
void DawnTarget::PrepareShadows(const ShadowPlan* plan, bool redraw) {
    /*
     * A fallback view keeps the forward layout valid with no active lights.
     * Only a changed atlas extent invalidates the forward bind group.
     */
    const auto size   = plan ? plan->Extent() : PixelSize{1, 1};
    const auto width  = static_cast<unsigned>(size.width_);
    const auto height = static_cast<unsigned>(size.height_);
    if (std::max(width, height) > gpu_.limits_.maxTextureDimension2D) {
        throw std::length_error("Dawn shadow atlas exceeds device limits");
    }
    if (!shadow_atlas_ || shadow_atlas_.GetWidth() != width ||
        shadow_atlas_.GetHeight() != height) {
        wgpu::TextureDescriptor texture;
        texture.format = wgpu::TextureFormat::Depth32Float;
        texture.size   = {width, height, 1};
        texture.usage  = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        shadow_atlas_  = gpu_.device_.CreateTexture(&texture);
        shadow_view_   = shadow_atlas_.CreateView();
        for (auto& forward : forward_) {
            forward.frame_ = nullptr;
        }
    }
    if (plan) {
        /*
         * Bias, intensity and filter settings can change on a depth cache hit.
         */
        gpu_.queue_.WriteBuffer(shadow_uniform_, 0, &plan->uniforms_, sizeof(ShadowUniforms));
    }
    if (redraw && !shadow_frame_) {
        /*
         * Binding the depth image itself during its write pass would alias
         * the attachment. Only the two read-only buffers belong here.
         */
        std::array<wgpu::BindGroupEntry, 2> entries;
        entries[0].binding = 4;
        entries[0].buffer  = angular_;
        entries[1].binding = 7;
        entries[1].buffer  = shadow_uniform_;
        wgpu::BindGroupDescriptor bindings;
        bindings.layout     = shadow_pipeline_.GetBindGroupLayout(0);
        bindings.entryCount = entries.size();
        bindings.entries    = entries.data();
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto group = gpu_.device_.CreateBindGroup(&bindings);
        gpu_.Check();
        shadow_frame_ = std::move(group);
    }
}

/**
 * @brief Render the culled tiles and keep depth available for the following color pass.
 * @param encoder Command stream shared with the camera pass.
 */
void DawnTarget::DrawShadows(const wgpu::CommandEncoder& encoder) {
    /*
     * A clear is necessary even when all previous casters were culled.
     */
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view            = shadow_view_;
    depth.depthLoadOp     = wgpu::LoadOp::Clear;
    depth.depthStoreOp    = wgpu::StoreOp::Store;
    depth.depthClearValue = 1;
    wgpu::RenderPassDescriptor descriptor;
    descriptor.colorAttachmentCount   = 0;
    descriptor.colorAttachments       = nullptr;
    descriptor.depthStencilAttachment = &depth;
    auto pass                         = encoder.BeginRenderPass(&descriptor);
    pass.SetPipeline(shadow_pipeline_);
    pass.SetBindGroup(0, shadow_frame_);
    pass.SetVertexBuffer(0, vertices_);
    for (const auto& [first, count, command, tile, mask] : casters_) {
        /*
         * Clip the light projection to its inset, keeping adjacent faces
         * intact even when a primitive extends beyond the tile.
         */
        pass.SetViewport(tile.x_, tile.y_, tile.width_, tile.height_, 0, 1);
        pass.SetScissorRect(tile.x_, tile.y_, tile.width_, tile.height_);
        pass.SetBindGroup(1, mask);
        pass.Draw(count, 1, first, command);
    }
    pass.End();
}

/**
 * @brief Reuse frame bindings across material edits and submit triangles.
 * @param size Requested resolution.
 * @param uniform Per-frame camera and lighting parameters.
 * @param vertices Interleaved triangle stream.
 * @param angular View-dependent material parameters.
 * @param clear Encoded background.
 * @param environment Lighting panorama identity.
 * @param sky Visible background texture identity.
 * @param plan Active shadow atlas or null when disabled.
 * @param redraw Whether to clear and draw the atlas before sampling.
 * @throws std::length_error On oversized frame resources.
 * @throws std::runtime_error If Dawn rejects frame bindings.
 */
void DawnTarget::Submit(
    PixelSize                  size,
    std::span<const glm::vec4> uniform,
    std::span<const glm::vec4> vertices,
    std::span<const glm::vec4> angular,
    glm::vec4                  clear,
    std::uintptr_t             environment,
    std::uintptr_t             sky,
    const ShadowPlan*          plan,
    bool                       redraw) {
    Resize(size);
    for (auto& forward : forward_) {
        std::erase_if(
            forward.groups_, [&](const auto& item) { return item.second.second != epoch_; });
    }
    std::erase_if(masks_, [&](const auto& item) { return item.second.second != epoch_; });
    std::erase_if(images_, [&](const auto& item) { return item.second.epoch_ != epoch_; });
    if (!uniform_) {
        uniform_ = gpu_.Buffer(
            wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, uniform.size_bytes());
    }
    if (!vertices_ || vertices_.GetSize() < vertices.size_bytes()) {
        vertices_ = gpu_.Buffer(
            wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst,
            std::max<std::size_t>(4096, vertices.size_bytes()));
    }
    if (!angular_ || angular_.GetSize() < angular.size_bytes()) {
        angular_ = gpu_.Buffer(
            wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst,
            std::max<std::size_t>(4096, angular.size_bytes()));
        for (auto& forward : forward_) {
            forward.frame_ = nullptr;
        }
        shadow_frame_ = nullptr;
    }
    PrepareShadows(plan, redraw);
    gpu_.queue_.WriteBuffer(uniform_, 0, uniform.data(), uniform.size_bytes());
    if (!vertices.empty()) {
        gpu_.queue_.WriteBuffer(vertices_, 0, vertices.data(), vertices.size_bytes());
    }
    if (!angular.empty()) {
        gpu_.queue_.WriteBuffer(angular_, 0, angular.data(), angular.size_bytes());
    }

    /*
     * A resize replaces only attachments. Bindings depend on buffer and view identities.
     */
    const auto& lightView = images_.at(environment).view_;
    const auto& skyView   = images_.at(sky).view_;
    const bool  changed   = environment_.Get() != lightView.Get() || sky_.Get() != skyView.Get();
    for (auto& forward : forward_) {
        if (!forward.pipeline_ || (!changed && forward.frame_)) {
            continue;
        }
        std::array<wgpu::BindGroupEntry, 9> entries;
        for (unsigned i = 0; i < entries.size(); ++i) {
            entries[i].binding = i;
        }
        entries[0].buffer      = uniform_;
        entries[1].textureView = lightView;
        entries[2].textureView = skyView;
        entries[3].sampler     = linear_;
        entries[4].buffer      = angular_;
        entries[5].buffer      = optical_;
        entries[6].textureView = closure_lookup_;
        entries[7].buffer      = shadow_uniform_;
        entries[8].textureView = shadow_view_;
        wgpu::BindGroupDescriptor bindings;
        bindings.layout     = forward.pipeline_.GetBindGroupLayout(0);
        bindings.entryCount = entries.size();
        bindings.entries    = entries.data();
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto created = gpu_.device_.CreateBindGroup(&bindings);
        gpu_.Check();
        forward.frame_ = std::move(created);
    }
    environment_ = lightView;
    sky_         = skyView;

    wgpu::RenderPassColorAttachment color;
    color.view = samples_ > 1 ? color_view_ : output_view_;
    if (samples_ > 1) {
        color.resolveTarget = output_view_;
    }
    color.clearValue = {clear.r, clear.g, clear.b, clear.a};
    color.loadOp     = wgpu::LoadOp::Clear;
    color.storeOp    = samples_ > 1 ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view            = depth_view_;
    depth.depthLoadOp     = wgpu::LoadOp::Clear;
    depth.depthStoreOp    = wgpu::StoreOp::Discard;
    depth.depthClearValue = 1;
    wgpu::RenderPassDescriptor descriptor;
    descriptor.colorAttachmentCount   = 1;
    descriptor.colorAttachments       = &color;
    descriptor.depthStencilAttachment = &depth;
    auto encoder                      = gpu_.device_.CreateCommandEncoder();
    if (redraw) {
        /*
         * Reject a failed depth writer before marking the atlas resident.
         * Unchanged frames avoid the error-scope round trip.
         */
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        DrawShadows(encoder);
    }
    auto pass = encoder.BeginRenderPass(&descriptor);
    pass.SetVertexBuffer(0, vertices_);

    /*
     * Preserve draw order and rebind the frame only when changing automatic layouts.
     */
    const Forward* bound = nullptr;
    for (const auto& [first, count, slot, group] : draws_) {
        const auto& forward = forward_[slot];
        if (bound != &forward) {
            pass.SetPipeline(forward.pipeline_);
            pass.SetBindGroup(0, forward.frame_);
            bound = &forward;
        }
        pass.SetBindGroup(1, group);
        pass.Draw(count, 1, first);
    }
    pass.End();
    const auto commands = encoder.Finish();
    gpu_.queue_.Submit(1, &commands);
    if (redraw) {
        gpu_.Check();
    }
}

/**
 * @brief Copy the latest single-sample attachment and unpack rows for the caller.
 * @return Owned top-down RGBA8 frame in the WebGPU display encoding.
 * @throws std::runtime_error When the readback allocation cannot be mapped.
 */
Image DawnTarget::Read() {
    const auto        width  = static_cast<unsigned>(size_.width_);
    const auto        height = static_cast<unsigned>(size_.height_);
    const auto        stride = (width * 4u + 255u) & ~255u;
    const std::size_t bytes  = std::size_t(stride) * height;
    if (!staging_ || staging_.GetSize() < bytes) {
        staging_ = gpu_.Buffer(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, bytes);
    }
    wgpu::TexelCopyTextureInfo source;
    source.texture = output_;
    wgpu::TexelCopyBufferInfo destination;
    destination.buffer             = staging_;
    destination.layout.bytesPerRow = stride;
    const wgpu::Extent3D extent{width, height, 1};
    auto                 encoder = gpu_.device_.CreateCommandEncoder();
    encoder.CopyTextureToBuffer(&source, &destination, &extent);
    const auto commands = encoder.Finish();
    gpu_.queue_.Submit(1, &commands);

    /*
     * Common resolutions have aligned rows and can bypass the CPU staging copy.
     */
    Image image{size_, std::vector<std::uint8_t>(std::size_t(width) * height * 4)};
    if (stride == width * 4u) {
        gpu_.Read(staging_, std::as_writable_bytes(std::span{image.pixels_}));
    } else {
        padded_.resize(bytes);
        gpu_.Read(staging_, padded_);
        for (unsigned y = 0; y < height; ++y) {
            std::memcpy(
                image.pixels_.data() + y * width * 4, padded_.data() + y * stride, width * 4);
        }
    }
    return image;
}

}
