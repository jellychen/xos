/**
 * @file vulkan.cc
 * @brief Verifies a host-owned Vulkan queue, image and layout across renderer submissions.
 */

#include "../../../common/functional/scope-exit.h"
#include "../../../components/nerion/adapter/backend/vulkan/buffer.h"
#include "../../../components/nerion/adapter/backend/vulkan/image-transfer.h"
#include "../../../components/nerion/isolated.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/mesh.h"
#include "../../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Nerion;
using namespace XOS::Nerion::Detail;
using XOS::Common::ScopeExit;

/**
 * @brief Submit a test-only consumer copy on the host queue and return the center pixel.
 * @param context Host-owned Vulkan device and graphics queue.
 * @param image Completed image whose layout is SHADER_READ_ONLY_OPTIMAL.
 * @return Center pixel tightly packed in RGBA order.
 */
std::array<std::uint8_t, 4> ReadCenter(const VulkanContext& context, const VulkanImage& image) {
    VulkanBuffer                  buffer{context, 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkCommandPool                 pool{};
    const VkCommandPoolCreateInfo create{
        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .queueFamilyIndex = context.graphics_family_,
    };
    CheckVulkan(::vkCreateCommandPool(context.device_, &create, nullptr, &pool), "Host command pool");
    const ScopeExit destroy(
        [&]() noexcept { ::vkDestroyCommandPool(context.device_, pool, nullptr); });

    VkCommandBuffer                   commands{};
    const VkCommandBufferAllocateInfo allocate{
        .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool        = pool,
        .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    CheckVulkan(
        ::vkAllocateCommandBuffers(context.device_, &allocate, &commands), "Host command buffer");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CheckVulkan(::vkBeginCommandBuffer(commands, &begin), "Begin host consumer");

    /*
     * Extend the test dependency to the transfer stage and restore the published sampling layout.
     */
    TransitionColorMips(
        commands,
        image.image_,
        0,
        1,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_MEMORY_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT);
    const VkBufferImageCopy copy{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageOffset      = {image.size_.width_ / 2, image.size_.height_ / 2, 0},
        .imageExtent      = {1, 1, 1},
    };
    ::vkCmdCopyImageToBuffer(
        commands, image.image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer.buffer_, 1, &copy);
    TransitionColorMips(
        commands,
        image.image_,
        0,
        1,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_SHADER_READ_BIT);
    const VkMemoryBarrier visible{
        .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
    };
    ::vkCmdPipelineBarrier(
        commands,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_HOST_BIT,
        0,
        1,
        &visible,
        0,
        nullptr,
        0,
        nullptr);
    CheckVulkan(::vkEndCommandBuffer(commands), "End host consumer");
    const VkSubmitInfo submit{
        .sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers    = &commands,
    };
    CheckVulkan(
        ::vkQueueSubmit(context.graphics_queue_, 1, &submit, VK_NULL_HANDLE), "Submit host consumer");
    CheckVulkan(::vkQueueWaitIdle(context.graphics_queue_), "Read host consumer pixels");
    std::array<std::uint8_t, 4> pixel{};
    std::ranges::copy(buffer.Bytes(), pixel.begin());
    return pixel;
}

}

/**
 * @brief Validate scene color, native blending, a replacement render and host device lifetime.
 * @return Zero when the host pixels match after each submission.
 */
int main() {
    try {
        VulkanContext context;
        context.OpenDevice();
        constexpr PixelSize extent{31, 29};
        const VulkanImage   image{
            context,
            extent,
            VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT};
        const auto        target = HostTexture::Vulkan(image.image_, extent);
        Scene             scene;
        PerspectiveCamera camera;
        camera.position_.z_ = 4;
        const auto cube = scene.CreateChild<Mesh>(
            Geometry::Box(), MeshBasicMaterial{{1, 0, 0, 1}});
        {
            Isolated renderer{IsolatedOptions{
                .transparent_background_ = true,
                .host_                   = HostGraphics::Vulkan(
                    context.instance_, context.physical_, context.device_, context.graphics_queue_,
                    context.graphics_family_, context.SupportsConstantAlphaColorBlend())}};
            renderer.RenderToTexture(scene, camera, target);
            if (ReadCenter(context, image) != std::array<std::uint8_t, 4>{255, 0, 0, 255}) {
                throw std::runtime_error("Host Vulkan texture did not contain the red scene");
            }

            /*
             * Render a draw whose RGB terms read different parts of the same blend
             * constant. The host-owned texture also verifies that a borrowed
             * portability device keeps the feature it enabled during setup.
             */
            if (context.SupportsConstantAlphaColorBlend()) {
                using enum MaterialBlendFactor;
                using enum MaterialBlendEquation;
                cube->SetMaterial(MeshBasicMaterial{{0, 0.5f, 1, 1}});
                const auto overlay = scene.CreateChild<Mesh>(
                    Geometry::Plane(), MeshBasicMaterial{{1, 1, 1, 1}, {}, 0.5f, true});
                overlay->position_.z_            = 1;
                overlay->material_.blending_     = MaterialBlendMode::CUSTOM;
                overlay->material_.custom_blend_ = {
                    CONSTANT_COLOR, ONE_MINUS_CONSTANT_ALPHA, ADD, ZERO, ONE, ADD,
                    {0.25f, 0.5f, 0.75f, 0.75f}};
                renderer.RenderToTexture(scene, camera, target);
                const auto pixel = ReadCenter(context, image);
                constexpr std::array<std::uint8_t, 4> kBlended{32, 96, 159, 255};
                for (std::size_t channel = 0; channel < pixel.size(); ++channel) {
                    if (std::abs(int(pixel[channel]) - int(kBlended[channel])) > 1) {
                        std::cerr << "Host Vulkan blend output RGBA " << int(pixel[0]) << ' '
                                  << int(pixel[1]) << ' ' << int(pixel[2]) << ' ' << int(pixel[3])
                                  << '\n';
                        throw std::runtime_error("Host Vulkan did not preserve separate blend constants");
                    }
                }
            }

            /*
             * Repeat the overwrite with the same descriptor used for the fresh image.
             */
            const View empty;
            renderer.RenderToTexture(empty, target);
        }
        if (ReadCenter(context, image) != std::array<std::uint8_t, 4>{0, 0, 0, 0}) {
            throw std::runtime_error("Host Vulkan device did not retain its transparent texture");
        }
        std::cout << "NERION_HOST_VULKAN_PASSED\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
