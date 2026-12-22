/**
 * @file skia-allocator.h
 * @brief Vulkan 1.1 memory for Ganesh builds requiring a client-provided allocator.
 */

#ifndef NXR_ADAPTER_VULKAN_SKIA_ALLOCATOR_H
#define NXR_ADAPTER_VULKAN_SKIA_ALLOCATOR_H

#include "context.h"
#include "include/gpu/vk/VulkanMemoryAllocator.h"

#include <atomic>
#include <memory>
#include <new>

namespace XOS::Nerion::Detail {

/**
 * Ganesh owns and caches the buffers and images. It borrows the same device as
 * the scene, so no second loader, device, or implicit queue synchronization is needed.
 */
class VulkanSkiaAllocator final : public skgpu::VulkanMemoryAllocator {
    using Handle = skgpu::VulkanBackendMemory;

    struct Allocation {
        skgpu::VulkanAlloc info;
        void*              mapped{};
    };

public:
    explicit VulkanSkiaAllocator(const VulkanContext& context) : device_(context.device_) {
        vkGetPhysicalDeviceMemoryProperties(context.physical_, &memory_);
    }

    VkResult allocateImageMemory(VkImage image, uint32_t flags, Handle* out) override {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device_, image, &req);
        return Allocate(req, image, VK_NULL_HANDLE, BufferUsage::kGpuOnly, flags, out);
    }

    VkResult allocateBufferMemory(
        VkBuffer buffer, BufferUsage usage, uint32_t flags, Handle* out) override {
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device_, buffer, &req);
        return Allocate(req, VK_NULL_HANDLE, buffer, usage, flags, out);
    }

    void getAllocInfo(const Handle& handle, skgpu::VulkanAlloc* out) const override {
        *out = reinterpret_cast<const Allocation*>(handle)->info;
    }

    VkResult mapMemory(const Handle& handle, void** data) override {
        auto& allocation = *reinterpret_cast<Allocation*>(handle);
        if (allocation.mapped) {
            *data = allocation.mapped;
            return VK_SUCCESS;
        }
        return vkMapMemory(device_, allocation.info.fMemory, 0, VK_WHOLE_SIZE, 0, data);
    }

    void unmapMemory(const Handle& handle) override {
        auto& allocation = *reinterpret_cast<Allocation*>(handle);
        if (!allocation.mapped) {
            vkUnmapMemory(device_, allocation.info.fMemory);
        }
    }

    void freeMemory(const Handle& handle) override {
        std::unique_ptr<Allocation> allocation{reinterpret_cast<Allocation*>(handle)};
        if (allocation->mapped) {
            vkUnmapMemory(device_, allocation->info.fMemory);
        }
        vkFreeMemory(device_, allocation->info.fMemory, nullptr);
        bytes_.fetch_sub(allocation->info.fSize, std::memory_order_relaxed);
    }

    std::pair<uint64_t, uint64_t> totalAllocatedAndUsedMemory() const override {
        const auto bytes = bytes_.load(std::memory_order_relaxed);
        return {bytes, bytes};
    }

private:
    VkResult Allocate(const VkMemoryRequirements& req, VkImage image, VkBuffer buffer,
                      BufferUsage usage, uint32_t flags, Handle* out) {
        *out = 0;
        if (flags & kProtected_AllocationPropertyFlag) {
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        const bool cpu = usage != BufferUsage::kGpuOnly;
        // Host allocations are always coherent. Never map GPU-only or lazy storage.
        const VkMemoryPropertyFlags required = cpu
            ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
            : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        const bool lazy = image && (flags & kLazyAllocation_AllocationPropertyFlag);
        const VkMemoryPropertyFlags preferred = lazy ? VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT
            : usage == BufferUsage::kTransfersFromGpuToCpu ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT
            : usage == BufferUsage::kCpuWritesGpuReads ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
        uint32_t type = memory_.memoryTypeCount;
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
            const auto properties = memory_.memoryTypes[i].propertyFlags;
            if (!(req.memoryTypeBits & (uint32_t{1} << i)) || (properties & required) != required ||
                (properties & VK_MEMORY_PROPERTY_PROTECTED_BIT) ||
                (!lazy && (properties & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT))) {
                continue;
            }
            type = i;
            if ((properties & preferred) == preferred) {
                break;
            }
        }
        if (type == memory_.memoryTypeCount) {
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        std::unique_ptr<Allocation> allocation{new (std::nothrow) Allocation{}};
        if (!allocation) {
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        // Dedicated memory also satisfies resources that require a dedicated binding.
        const VkMemoryDedicatedAllocateInfo dedicated{
            VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, image, buffer};
        const VkMemoryAllocateInfo info{
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated, req.size, type};
        auto& alloc = allocation->info;
        auto result = vkAllocateMemory(device_, &info, nullptr, &alloc.fMemory);
        if (result != VK_SUCCESS) {
            return result;
        }
        alloc.fSize = req.size;
        if (cpu) {
            alloc.fFlags |= skgpu::VulkanAlloc::kMappable_Flag;
            if (flags & kPersistentlyMapped_AllocationPropertyFlag) {
                result = vkMapMemory(device_, alloc.fMemory, 0, VK_WHOLE_SIZE, 0, &allocation->mapped);
                if (result != VK_SUCCESS) {
                    vkFreeMemory(device_, alloc.fMemory, nullptr);
                    return result;
                }
            }
        }
        if (memory_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) {
            alloc.fFlags |= skgpu::VulkanAlloc::kLazilyAllocated_Flag;
        }
        bytes_.fetch_add(req.size, std::memory_order_relaxed);
        alloc.fBackendMemory = reinterpret_cast<Handle>(allocation.get());
        *out = reinterpret_cast<Handle>(allocation.release());
        return VK_SUCCESS;
    }

    VkDevice                         device_;
    VkPhysicalDeviceMemoryProperties memory_{};
    std::atomic<uint64_t>            bytes_{};
};

}  // namespace XOS::Nerion::Detail
#endif
