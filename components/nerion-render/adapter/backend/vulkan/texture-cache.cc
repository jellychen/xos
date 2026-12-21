/**
 * @file texture-cache.cc
 * @brief Caches Vulkan material images, stages new pixels and generates mipmaps on the GPU.
 */

#include "texture-cache.h"
#include "image-transfer.h"
#include "scene-target.h"
#include "../../shadow-draw.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Distinguish a frame target index from an uploaded image index in a descriptor tuple.
 */
constexpr auto cubeTargetBit = std::size_t{1} << (std::numeric_limits<std::size_t>::digits - 1);

/**
 * @brief Map the material's normalized addressing mode to Vulkan.
 * @param wrap Texture addressing mode used for sampling.
 * @return The native Vulkan sampler address mode.
 */
VkSamplerAddressMode Address(TextureSampling::Wrap wrap) noexcept {
    switch (wrap) {
    case TextureSampling::Wrap::REPEAT:          return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case TextureSampling::Wrap::MIRRORED_REPEAT: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case TextureSampling::Wrap::CLAMP:           return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
}

/**
 * @brief Translate texel filtering while preserving separate minification and magnification.
 * @param filter Optional exact name whose changes are relevant to the observer.
 * @return The native Vulkan texture filter.
 */
VkFilter Filter(TextureSampling::Filter filter) noexcept {
    return filter == TextureSampling::Filter::LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
}

}  // namespace

/**
 * @brief Release cached samplers after all frame-slot resources have been retired.
 */
VulkanTextureCache::~VulkanTextureCache() {
    for (const auto& [settings, sampler] : samplers_) {
        vkDestroySampler(context_.device_, sampler, nullptr);
    }
}

/**
 * @brief Return or allocate the immutable device-local image for a live texture.
 * @param texture Texture that owns the image and its metadata.
 * @return Borrowed cache entry retaining the texture's device-local image.
 */
const std::shared_ptr<VulkanMaterialTexture>& VulkanTextureCache::Get(
    const std::shared_ptr<const Texture>& texture) {
    if (const auto existing = images_.find(texture); existing != images_.end()) {
        return existing->second;
    }
    const auto           size     = texture->GetImage().size_;
    const auto&          settings = texture->Sampling();
    const auto           format   = texture->IsRgba16f() ? VK_FORMAT_R16G16B16A16_SFLOAT
                                    : texture->ColorSpace() == TextureColorSpace::SRGB
                                        ? VK_FORMAT_R8G8B8A8_SRGB
                                        : VK_FORMAT_R8G8B8A8_UNORM;
    const auto           authored = static_cast<std::uint32_t>(texture->MipImages().size());
    const auto           longest  = static_cast<std::uint32_t>(std::max(size.width_, size.height_));
    const auto           levels   = authored ? authored
                                    : settings.mipmap_ == TextureSampling::Mipmap::NONE
                                        ? 1u
                                        : std::bit_width(longest);
    VkImageUsageFlags    usage    = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VkFormatFeatureFlags required =
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    // Authored levels are copied directly. Only generated levels need transfer blits.
    if (!authored && levels > 1) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        required |= VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                    VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    }
    if (settings.minification_ == TextureSampling::Filter::LINEAR ||
        settings.magnification_ == TextureSampling::Filter::LINEAR) {
        required |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    }
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context_.physical_, format, &properties);
    if ((properties.optimalTilingFeatures & required) != required) {
        throw std::runtime_error(
            "Requested Vulkan texture format or filtering mode is unavailable");
    }
    VkImageFormatProperties limits{};
    CheckVulkan(
        vkGetPhysicalDeviceImageFormatProperties(
            context_.physical_,
            format,
            VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL,
            usage,
            0,
            &limits),
        "Checking Vulkan texture format");
    if (static_cast<std::uint32_t>(size.width_) > limits.maxExtent.width ||
        static_cast<std::uint32_t>(size.height_) > limits.maxExtent.height ||
        levels > limits.maxMipLevels) {
        throw std::length_error("Material texture exceeds Vulkan image limits");
    }
    auto image = std::make_shared<VulkanMaterialTexture>(
        context_, size, format, usage, levels, Sampler(settings));
    return images_.emplace(texture, std::move(image)).first->second;
}

/**
 * @brief Allocate a filterable 3D image only on the table's first appearance.
 * @param lookup Shared table used as the cache key.
 * @return Resident image and upload state retained by the cache.
 */
const std::shared_ptr<VulkanMaterialTexture>& VulkanTextureCache::GetLookup(
    const std::shared_ptr<const ColorLut>& lookup) {
    if (const auto cached = lookups_.find(lookup); cached != lookups_.end()) {
        return cached->second;
    }
    const auto format =
        lookup->IsHalfFloat() ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    constexpr VkImageUsageFlags kUsage =
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr VkFormatFeatureFlags kFeatures = VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
                                               VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                               VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context_.physical_, format, &properties);
    if ((properties.optimalTilingFeatures & kFeatures) != kFeatures) {
        throw std::runtime_error("Vulkan device cannot filter the color LUT format");
    }
    VkImageFormatProperties limits{};
    CheckVulkan(
        vkGetPhysicalDeviceImageFormatProperties(
            context_.physical_,
            format,
            VK_IMAGE_TYPE_3D,
            VK_IMAGE_TILING_OPTIMAL,
            kUsage,
            0,
            &limits),
        "Checking the Vulkan color LUT volume format");
    const auto size = lookup->Size();
    if (size >
        std::min({limits.maxExtent.width, limits.maxExtent.height, limits.maxExtent.depth})) {
        throw std::length_error("Color LUT exceeds the Vulkan device's 3D texture limits");
    }
    const int extent = static_cast<int>(size);
    auto      volume = std::make_shared<VulkanMaterialTexture>(
        context_, PixelSize{extent, extent}, format, kUsage, 1, VK_NULL_HANDLE, size);
    return lookups_.emplace(lookup, std::move(volume)).first->second;
}

/**
 * @brief Reuse a Vulkan sampler for an identical filter and wrap description.
 * @param settings Filter and wrap settings for the sampler.
 * @return Borrowed sampler retained by the texture cache.
 */
VkSampler VulkanTextureCache::Sampler(const TextureSampling& settings) {
    const auto [entry, added] = samplers_.try_emplace(settings, VK_NULL_HANDLE);
    if (added) {
        const VkSamplerCreateInfo info{
            .sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter    = Filter(settings.magnification_),
            .minFilter    = Filter(settings.minification_),
            .mipmapMode   = settings.mipmap_ == TextureSampling::Mipmap::LINEAR
                                ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                : VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = Address(settings.wrap_u_),
            .addressModeV = Address(settings.wrap_v_),
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            // A fractional max LOD keeps level zero while allowing the minification filter.
            .maxLod = settings.mipmap_ == TextureSampling::Mipmap::NONE ? 0.25f : VK_LOD_CLAMP_NONE,
        };
        try {
            CheckVulkan(
                vkCreateSampler(context_.device_, &info, nullptr, &entry->second),
                "Creating Vulkan material sampler");
        } catch (...) {
            samplers_.erase(entry);
            throw;
        }
    }
    return entry->second;
}

/**
 * @brief Allocate or reuse the image descriptor pool for this frame slot.
 * @param frame Frame data for the current submission.
 * @param basic Layout for the basic texture descriptor bindings.
 * @param lit Lit material configuration or its descriptor layout.
 */
void VulkanTextureCache::PrepareDescriptors(
    VulkanTextureFrame&   frame,
    VkDescriptorSetLayout basic,
    VkDescriptorSetLayout lit) const {
    const auto     setCount   = frame.basic_count_ + frame.lit_maps_.size();
    const auto     imageCount = frame.basic_count_ + frame.lit_maps_.size() * vulkanLitMapCount;
    constexpr auto limit      = std::numeric_limits<std::uint32_t>::max();
    if (imageCount > limit) {
        throw std::length_error("Too many Vulkan material image bindings");
    }
    frame.descriptors_.resize(setCount);
    if (setCount == 0) {
        return;
    }
    if (setCount > frame.capacity_ || imageCount > frame.image_capacity_) {
        const auto grow = [](std::uint64_t count) {
            return static_cast<std::uint32_t>(std::min(std::bit_ceil(count), std::uint64_t{limit}));
        };
        const auto                       sets   = grow(setCount);
        const auto                       images = grow(imageCount);
        const VkDescriptorPoolSize       size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, images};
        const VkDescriptorPoolCreateInfo info{
            .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets       = sets,
            .poolSizeCount = 1,
            .pPoolSizes    = &size};
        VkDescriptorPool pool{};
        CheckVulkan(
            vkCreateDescriptorPool(context_.device_, &info, nullptr, &pool),
            "Creating Vulkan material descriptor pool");
        vkDestroyDescriptorPool(context_.device_, frame.pool_, nullptr);
        frame.pool_           = pool;
        frame.capacity_       = sets;
        frame.image_capacity_ = images;
    } else {
        CheckVulkan(
            vkResetDescriptorPool(context_.device_, frame.pool_, 0),
            "Resetting Vulkan material descriptor pool");
    }
    std::vector<VkDescriptorSetLayout> layouts(setCount, lit);
    std::fill_n(layouts.begin(), frame.basic_count_, basic);
    const VkDescriptorSetAllocateInfo info{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool     = frame.pool_,
        .descriptorSetCount = static_cast<std::uint32_t>(setCount),
        .pSetLayouts        = layouts.data()};
    CheckVulkan(
        vkAllocateDescriptorSets(context_.device_, &info, frame.descriptors_.data()),
        "Allocating Vulkan material descriptors");
    std::vector<VkDescriptorImageInfo> images;
    std::vector<VkWriteDescriptorSet>  writes;
    images.reserve(imageCount);
    writes.reserve(imageCount);
    const auto write = [&](std::size_t set, std::uint32_t binding, std::size_t image) {
        if (image & cubeTargetBit) {
            const auto target = static_cast<unsigned>(image ^ cubeTargetBit);
            images.push_back(
                {frame.cube_sampler_,
                 frame.cube_images_.at(target)->color_.view_,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        } else {
            const auto& texture = *frame.images_[image];
            images.push_back(
                {texture.sampler_, texture.image_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        writes.push_back(
            {.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet          = frame.descriptors_[set],
             .dstBinding      = binding,
             .descriptorCount = 1,
             .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             .pImageInfo      = &images.back()});
    };
    for (std::size_t i = 0; i < frame.basic_count_; ++i) {
        write(i, 0, i);
    }
    for (std::size_t i = 0; i < frame.lit_maps_.size(); ++i) {
        for (std::uint32_t binding = 0; binding < vulkanLitMapCount; ++binding) {
            write(frame.basic_count_ + i, binding, frame.lit_maps_[i][binding]);
        }
    }
    vkUpdateDescriptorSets(
        context_.device_, static_cast<std::uint32_t>(imageCount), writes.data(), 0, nullptr);
}

/**
 * @brief Pack new pixels and retain descriptors for distinct basic and lit material bindings.
 * @param plan Recorded data used to prepare the current pass or submission.
 * @param frame Frame data for the current submission.
 * @param targets Frame-slot attachments borrowed for rendered material cubes.
 * @param basic Layout for the basic texture descriptor bindings.
 * @param lit Lit material configuration or its descriptor layout.
 * @param postTexture Optional extra texture uploaded by the same transfer path.
 * @return Resident image view of the extra texture, or VK_NULL_HANDLE.
 */
VkImageView VulkanTextureCache::Prepare(
    const Frame&                                        plan,
    VulkanTextureFrame&                                 frame,
    std::span<const std::shared_ptr<VulkanSceneTarget>> targets,
    VkDescriptorSetLayout                               basic,
    VkDescriptorSetLayout                               lit,
    const std::shared_ptr<const Texture>&               postTexture) {
    material_data_.Collect();
    std::erase_if(images_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(lookups_, [](const auto& entry) { return entry.first.expired(); });
    auto& next = frame.next_images_;
    next.clear();
    frame.next_lit_maps_.clear();
    frame.uploads_.clear();
    frame.draws_.assign(plan.draws_.size(), 0);
    frame.point_alpha_.clear();
    frame.indices_.clear();
    frame.lookup_indices_.clear();
    frame.lookup_views_.clear();
    std::size_t                             stagingSize = 0;
    std::vector<std::span<const std::byte>> pixels;
    const auto                              stage =
        [&](std::size_t index, std::span<const std::byte> bytes, unsigned level = 0) {
            if (next[index]->uploaded_) {
                return;
            }
            // RGBA16F volume copies need eight-byte texel-block alignment even after byte textures.
            constexpr std::size_t kAlignment = 8;
            const auto            padding    = (kAlignment - stagingSize % kAlignment) % kAlignment;
            const auto            remaining = std::numeric_limits<std::size_t>::max() - stagingSize;
            if (padding > remaining || bytes.size() > remaining - padding) {
                throw std::length_error("Vulkan texture staging exceeds host address limits");
            }
            stagingSize += padding;
            frame.uploads_.push_back({index, stagingSize, level});
            stagingSize += bytes.size();
            pixels.emplace_back(bytes);
        };
    const auto retain = [&](const std::shared_ptr<const Texture>& binding) {
        const auto& source        = Texture::ImageSource(binding);
        const auto [entry, added] = frame.indices_.try_emplace(source.get(), next.size());
        const auto image          = entry->second;
        if (!added) {
            return image;
        }
        const auto& texture = Get(source);
        next.push_back(texture);
        // Keep all copies of one new image contiguous. The submission can publish them together.
        const auto mipImages = source->MipImages();
        if (mipImages.empty()) {
            stage(image, source->PixelBytes());
        } else {
            for (unsigned level = 0; level < mipImages.size(); ++level) {
                stage(image, std::as_bytes(std::span{mipImages[level].pixels_}), level);
            }
        }
        return image;
    };

    // Place basic maps first, so their image and single-map descriptor indices are identical.
    for (std::size_t i = 0; i < plan.draws_.size(); ++i) {
        const auto& draw     = plan.draws_[i];
        const auto& material = draw.Material();
        const auto* point =
            draw.geometry_->PointVertices().empty() ? nullptr : &draw.PointSettings();
        if (point && (material.map_ || point->alpha_map_)) {
            if (frame.point_alpha_.empty()) {
                frame.point_alpha_.resize(plan.draws_.size());
            }
            frame.draws_[i] = retain(material.map_ ? material.map_ : VulkanWhiteTexture()) + 1;
            frame.point_alpha_[i] =
                retain(point->alpha_map_ ? point->alpha_map_ : VulkanWhiteTexture()) + 1;
        } else if (!material.UsesSurfaceShader() && material.map_) {
            frame.draws_[i] = retain(material.map_) + 1;
        }
    }
    const auto                                                        basicCount = next.size();
    std::map<std::array<std::size_t, vulkanLitMapCount>, std::size_t> sets;
    std::unordered_map<unsigned, std::shared_ptr<VulkanSceneTarget>>  cubeImages;
    // View and shadow commands can share a descriptor for the same stored draw packet.
    const auto prepareLit = [&](std::size_t                           index,
                                const std::shared_ptr<const Texture>& environment,
                                const DrawPass*                       pass) {
        const auto& draw     = plan.draws_[index];
        const auto& material = draw.Material();
        const auto& data     = material_data_.Get(MaterialDataLayout{material.Standard()});
        const auto maps = VulkanLitMaps(material, environment, data, draw.cube_target_.has_value());
        const auto captured =
            pass ? pass->SampledEnvironment(draw.cube_target_, bool(material.EnvironmentAtlas()))
                 : std::nullopt;
        std::array<std::size_t, vulkanLitMapCount> key;
        for (std::size_t binding = 0; binding < maps.size(); ++binding) {
            if (binding == vulkanEnvironmentMap && captured) {
                const auto target = *captured;
                key[binding]      = cubeTargetBit | target;
                cubeImages.try_emplace(target, targets[target]);
            } else {
                key[binding] = retain(*maps[binding]);
            }
        }
        const auto [entry, added] = sets.try_emplace(key, frame.next_lit_maps_.size());
        if (added) {
            frame.next_lit_maps_.push_back(key);
        }
        frame.draws_[index] = basicCount + entry->second + 1;
    };
    for (const auto& operation : plan.passes_) {
        const auto* pass = std::get_if<DrawPass>(&operation);
        if (!pass) {
            continue;
        }
        const auto end = pass->first_ + pass->count_;
        for (auto i = pass->first_; i < end;) {
            // Jittered samples and the rear-glass capture reuse this draw and its environment.
            const auto& draw = plan.draws_[i];
            if (frame.draws_[i] > basicCount || !draw.Material().UsesSurfaceShader()) {
                ++i;
                continue;
            }
            prepareLit(i, pass->environment_, pass);
            const auto binding = frame.draws_[i++];
            // Placements of one material share all sampled images in this view. Preserve any
            // binding already assigned when a different pass prepared part of this range.
            while (i < end && frame.draws_[i] <= basicCount &&
                   plan.draws_[i].cube_target_ == draw.cube_target_ &&
                   plan.draws_[i].material_.Shares(draw.material_)) {
                frame.draws_[i++] = binding;
            }
        }
    }
    for (const auto& shadow : plan.shadow_plans_) {
        // Standalone casters can sample alpha or displacement. Their depth shaders need no IBL.
        const auto end = shadow->standalone_first_ + shadow->standalone_count_;
        for (auto index = shadow->standalone_first_; index < end; ++index) {
            const auto& draw = plan.draws_[index];
            if (ShadowDraw{draw}.NeedsSurfaceShader(draw)) {
                prepareLit(index, {}, nullptr);
            }
        }
    }
    // Keep standalone post inputs beyond the material prefix so changing grades can reuse
    // previously prepared material descriptors even while lookup volumes change.
    const auto materialCount = next.size();
    const auto postView = postTexture ? next[retain(postTexture)]->image_.view_ : VK_NULL_HANDLE;
    for (const auto& operation : plan.passes_) {
        if (const auto* pass = std::get_if<LutPass>(&operation)) {
            const auto [entry, fresh] =
                frame.lookup_indices_.try_emplace(pass->lookup_.get(), next.size());
            if (fresh) {
                next.push_back(GetLookup(pass->lookup_));
                stage(entry->second, pass->lookup_->Texels());
            }
            frame.lookup_views_.push_back(next[entry->second]->image_.view_);
        } else if (const auto* pass = std::get_if<PostProcessPass>(&operation);
                   pass && pass->EffectTexture()) {
            // Post-process images share residency and uploads with existing material maps.
            static_cast<void>(retain(pass->EffectTexture()));
        } else if (const auto* shader = std::get_if<ShaderPass>(&operation)) {
            for (const auto& texture : shader->options_->textures_) {
                if (texture) {
                    static_cast<void>(retain(texture));
                }
            }
        } else if (const auto* mix = std::get_if<TransitionPass>(&operation); mix && mix->mask_) {
            static_cast<void>(retain(mix->mask_));
        } else if (const auto* ao = std::get_if<OcclusionPass>(&operation);
                   ao && ao->external_depth_) {
            static_cast<void>(retain(ao->external_depth_));
            static_cast<void>(retain(ao->external_normals_));
        } else if (const auto* outline = std::get_if<OutlinePass>(&operation);
                   outline && outline->pattern_) {
            static_cast<void>(retain(outline->pattern_));
        }
    }
    if (stagingSize != 0) {
        if (!frame.staging_ || frame.staging_->Bytes().size() < stagingSize) {
            frame.staging_ = std::make_unique<VulkanBuffer>(
                context_, stagingSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        }
        auto* destination = frame.staging_->Bytes().data();
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            std::memcpy(
                destination + frame.uploads_[i].offset_, pixels[i].data(), pixels[i].size());
        }
    }
    if (frame.material_image_count_ != materialCount || frame.basic_count_ != basicCount ||
        frame.lit_maps_ != frame.next_lit_maps_ || frame.cube_images_ != cubeImages ||
        !std::ranges::equal(
            std::span{frame.images_}.first(materialCount), std::span{next}.first(materialCount))) {
        frame.descriptors_.clear();
    }
    frame.images_.swap(next);
    frame.lit_maps_.swap(frame.next_lit_maps_);
    frame.basic_count_          = basicCount;
    frame.material_image_count_ = materialCount;
    frame.cube_images_          = std::move(cubeImages);
    if (!frame.cube_images_.empty()) {
        frame.cube_sampler_ = Sampler(TextureSampling{});
    }
    next.clear();
    frame.next_lit_maps_.clear();
    if (frame.descriptors_.size() != basicCount + frame.lit_maps_.size()) {
        try {
            PrepareDescriptors(frame, basic, lit);
        } catch (...) {
            frame.descriptors_.clear();
            throw;
        }
    }
    return postView;
}

/**
 * @brief Record copies and mip generation ahead of scene rendering on the graphics queue.
 * @param commands Recording command buffer that receives the GPU work.
 * @param frame Frame data for the current submission.
 */
void VulkanTextureCache::EncodeUploads(VkCommandBuffer commands, const VulkanTextureFrame& frame)
    const {
    // Displacement maps and ordinary surface maps can be sampled in different stages.
    constexpr auto sampled =
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    for (std::size_t i = 0; i < frame.uploads_.size(); ++i) {
        const auto& [index, offset, level] = frame.uploads_[i];
        const auto& texture                = frame.images_[index]->image_;
        // Transition the entire chain once, before its first copy or mip generation.
        if (level == 0) {
            TransitionColorMips(
                commands,
                texture.image_,
                0,
                texture.mip_levels_,
                VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                VK_ACCESS_TRANSFER_WRITE_BIT);
        }
        const VkBufferImageCopy copy{
            .bufferOffset     = offset,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
            .imageExtent =
                {static_cast<std::uint32_t>(std::max(1, texture.size_.width_ >> level)),
                                 static_cast<std::uint32_t>(std::max(1, texture.size_.height_ >> level)),
                                 texture.depth_},
        };
        vkCmdCopyBufferToImage(
            commands,
            frame.staging_->buffer_,
            texture.image_,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &copy);
        // Publish all copied levels together. When only the base was staged, fill missing levels.
        if (i + 1 < frame.uploads_.size() && frame.uploads_[i + 1].image_index_ == index) {
            continue;
        }
        if (level + 1 == texture.mip_levels_) {
            TransitionColorMips(
                commands,
                texture.image_,
                0,
                texture.mip_levels_,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                sampled,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT);
        } else {
            GenerateColorMipmaps(commands, texture, sampled);
        }
    }
}

/**
 * @brief Publish uploaded images after command submission succeeds.
 * @param frame Frame data for the current submission.
 */
void VulkanTextureCache::CommitUploads(VulkanTextureFrame& frame) const noexcept {
    // Mark uploads only after successful queue submission. Earlier publication would hide a
    // required retry.
    for (const auto& upload : frame.uploads_) {
        frame.images_[upload.image_index_]->uploaded_ = true;
    }
    frame.uploads_.clear();
}

}  // namespace XOS::Nerion::Detail
