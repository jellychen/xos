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
    const auto                           shader = gpu_.Shader(source);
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
    blend.color.srcFactor = wgpu::BlendFactor::SrcAlpha;
    blend.color.dstFactor = blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    target.blend  = &blend;
    wgpu::FragmentState fragment;
    fragment.module      = shader;
    fragment.entryPoint  = "shade";
    fragment.targetCount = 1;
    fragment.targets     = &target;
    wgpu::DepthStencilState depth;
    depth.format            = wgpu::TextureFormat::Depth24Plus;
    depth.depthWriteEnabled = true;
    depth.depthCompare      = wgpu::CompareFunction::LessEqual;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.vertex.module      = shader;
    descriptor.vertex.entryPoint  = "project";
    descriptor.vertex.bufferCount = 1;
    descriptor.vertex.buffers     = &stream;
    descriptor.fragment           = &fragment;
    descriptor.depthStencil       = &depth;
    descriptor.multisample.count  = samples_;
    gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
    pipeline_ = gpu_.device_.CreateRenderPipeline(&descriptor);
    gpu_.Check();
    ++builds_;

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
    lookup.size   = {64, 64, 1};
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

/**
 * @brief Cache a bind group for each live combination of sampled textures.
 * @param first Starting vertex in the uploaded stream.
 * @param count Number of triangle vertices.
 * @param ids Pinned texture identities in shader slot order.
 * @throws std::out_of_range If a required texture was not registered.
 */
void DawnTarget::Draw(unsigned first, unsigned count, std::array<std::uintptr_t, 4> ids) {
    auto& [group, active] = groups_[ids];
    if (!group) {
        std::array<wgpu::BindGroupEntry, 8> entries;
        for (unsigned i = 0; i < ids.size(); ++i) {
            const auto& image          = images_.at(ids[i]);
            entries[2 * i].binding     = 2 * i;
            entries[2 * i].textureView = image.view_;
            entries[2 * i + 1].binding = 2 * i + 1;
            entries[2 * i + 1].sampler = image.sampler_;
        }
        wgpu::BindGroupDescriptor descriptor;
        descriptor.layout     = pipeline_.GetBindGroupLayout(1);
        descriptor.entryCount = entries.size();
        descriptor.entries    = entries.data();
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto created = gpu_.device_.CreateBindGroup(&descriptor);
        gpu_.Check();
        group = std::move(created);
    }
    active = epoch_;
    draws_.emplace_back(first, count, group);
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
 * @brief Reuse frame bindings across material edits and submit triangles.
 * @param size Requested resolution.
 * @param uniform Per-frame camera and lighting parameters.
 * @param vertices Interleaved triangle stream.
 * @param angular View-dependent material parameters.
 * @param clear Encoded background.
 * @param environment Lighting panorama identity.
 * @param sky Visible background texture identity.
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
    std::uintptr_t             sky) {
    Resize(size);
    std::erase_if(groups_, [&](const auto& item) { return item.second.second != epoch_; });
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
        frame_ = nullptr;
    }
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
    if (!frame_ || environment_.Get() != lightView.Get() || sky_.Get() != skyView.Get()) {
        std::array<wgpu::BindGroupEntry, 7> entries;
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
        wgpu::BindGroupDescriptor bindings;
        bindings.layout     = pipeline_.GetBindGroupLayout(0);
        bindings.entryCount = entries.size();
        bindings.entries    = entries.data();
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto created = gpu_.device_.CreateBindGroup(&bindings);
        gpu_.Check();
        frame_       = std::move(created);
        environment_ = lightView;
        sky_         = skyView;
    }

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
    auto pass                         = encoder.BeginRenderPass(&descriptor);
    pass.SetPipeline(pipeline_);
    pass.SetBindGroup(0, frame_);
    pass.SetVertexBuffer(0, vertices_);
    for (const auto& [first, count, group] : draws_) {
        pass.SetBindGroup(1, group);
        pass.Draw(count, 1, first);
    }
    pass.End();
    const auto commands = encoder.Finish();
    gpu_.queue_.Submit(1, &commands);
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
