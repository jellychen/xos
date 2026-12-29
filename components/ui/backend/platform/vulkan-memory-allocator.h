/**
 * @file vulkan-memory-allocator.h
 * @brief Device memory for Ganesh versions that require a client allocator.
 */

#ifndef NXR_UI_VULKAN_MEMORY_ALLOCATOR_H
#define NXR_UI_VULKAN_MEMORY_ALLOCATOR_H

#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/vk/VulkanMemoryAllocator.h"

#include <atomic>
#include <memory>
#include <new>

namespace XOS::UI::Detail {

/**
 * @brief Use the swap chain's Vulkan 1.1 device and loader. Ganesh caches the resources.
 */
class VulkanMemoryAllocator final : public skgpu::VulkanMemoryAllocator {
    using Handle = skgpu::VulkanBackendMemory;

    /**
     * @brief Vulkan allocation metadata retained until memory is unmapped and freed.
     */
    struct Allocation {
        /**
         * @brief Allocation metadata shared with Skia.
         */
        skgpu::VulkanAlloc info_{};

        /**
         * @brief Persistent used by the vulkan memory allocator.
         */
        void* persistent_ = nullptr;
    };

public:

    /**
     * @brief Create an allocator for the selected Vulkan device.
     * @param context Context for the current operation.
     * @return Shared allocator for the selected device.
     */
    static sk_sp<VulkanMemoryAllocator> Make(const skgpu::VulkanBackendContext& context) {
        auto allocator     = sk_make_sp<VulkanMemoryAllocator>();
        allocator->device_ = context.fDevice;
        const auto properties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(context.fGetProc(
                "vkGetPhysicalDeviceMemoryProperties", context.fInstance, VK_NULL_HANDLE));
        if (!properties) {
            return nullptr;
        }
        properties(context.fPhysicalDevice, &allocator->memory_);
#define NXR_LOAD_MEMORY_PROC(member, name)                              \
    allocator->member = reinterpret_cast<PFN_vk##name>(                 \
        context.fGetProc("vk" #name, VK_NULL_HANDLE, context.fDevice)); \
    if (!allocator->member) {                                           \
        return nullptr;                                                 \
    }
        NXR_LOAD_MEMORY_PROC(image_requirements_, GetImageMemoryRequirements)
        NXR_LOAD_MEMORY_PROC(buffer_requirements_, GetBufferMemoryRequirements)
        NXR_LOAD_MEMORY_PROC(allocate_, AllocateMemory)
        NXR_LOAD_MEMORY_PROC(free_, FreeMemory)
        NXR_LOAD_MEMORY_PROC(map_, MapMemory)
        NXR_LOAD_MEMORY_PROC(unmap_, UnmapMemory)
#undef NXR_LOAD_MEMORY_PROC
        return allocator;
    }

    VkResult allocateImageMemory(VkImage image, uint32_t flags, Handle* out) override {
        VkMemoryRequirements requirements{};
        image_requirements_(device_, image, &requirements);
        return Allocate(requirements, image, VK_NULL_HANDLE, BufferUsage::kGpuOnly, flags, out);
    }

    VkResult allocateBufferMemory(VkBuffer buffer, BufferUsage usage, uint32_t flags, Handle* out)
        override {
        VkMemoryRequirements requirements{};
        buffer_requirements_(device_, buffer, &requirements);
        return Allocate(requirements, VK_NULL_HANDLE, buffer, usage, flags, out);
    }

    void getAllocInfo(const Handle& handle, skgpu::VulkanAlloc* out) const override {
        *out = reinterpret_cast<const Allocation*>(handle)->info_;
    }

    VkResult mapMemory(const Handle& handle, void** data) override {
        const auto& allocation = *reinterpret_cast<const Allocation*>(handle);
        if (allocation.persistent_) {
            *data = allocation.persistent_;
            return VK_SUCCESS;
        }
        return map_(device_, allocation.info_.fMemory, 0, VK_WHOLE_SIZE, 0, data);
    }

    void unmapMemory(const Handle& handle) override {
        const auto& allocation = *reinterpret_cast<const Allocation*>(handle);
        if (!allocation.persistent_) {
            unmap_(device_, allocation.info_.fMemory);
        }
    }

    void freeMemory(const Handle& handle) override {
        std::unique_ptr<Allocation> allocation{reinterpret_cast<Allocation*>(handle)};
        if (allocation->persistent_) {
            unmap_(device_, allocation->info_.fMemory);
        }
        free_(device_, allocation->info_.fMemory, nullptr);
        bytes_.fetch_sub(allocation->info_.fSize, std::memory_order_relaxed);
    }

    std::pair<uint64_t, uint64_t> totalAllocatedAndUsedMemory() const override {
        const auto bytes = bytes_.load(std::memory_order_relaxed);
        return {bytes, bytes};
    }

private:

    /**
     * @brief Reserve device memory compatible with the Vulkan requirements.
     * @param requirements Requirements.
     * @param image Image available to the renderer.
     * @param buffer Buffer.
     * @param usage Usage.
     * @param flags Options combined as a bit mask.
     * @param out Receives the requested result on success.
     * @return Vulkan allocation status.
     */
    VkResult Allocate(
        const VkMemoryRequirements& requirements,
        VkImage                     image,
        VkBuffer                    buffer,
        BufferUsage                 usage,
        uint32_t                    flags,
        Handle*                     out) {
        *out = 0;
        if (flags & kProtected_AllocationPropertyFlag) {
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }

        /*
         * Coherent host storage needs no explicit flush or invalidation.
         */
        const bool                  host = usage != BufferUsage::kGpuOnly;
        const VkMemoryPropertyFlags required =
            host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                 : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        const bool            lazy      = image && (flags & kLazyAllocation_AllocationPropertyFlag);
        VkMemoryPropertyFlags preferred = 0;
        if (lazy) {
            preferred = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
        } else if (usage == BufferUsage::kTransfersFromGpuToCpu) {
            preferred = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        } else if (usage == BufferUsage::kCpuWritesGpuReads) {
            preferred = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
        uint32_t type = memory_.memoryTypeCount;
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
            const auto properties = memory_.memoryTypes[i].propertyFlags;
            if (!(requirements.memoryTypeBits & (uint32_t{1} << i)) ||
                (properties & required) != required ||
                (properties & VK_MEMORY_PROPERTY_PROTECTED_BIT) ||
                (!lazy && (properties & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT))) {
                continue;
            }
            if ((properties & preferred) == preferred) {
                type = i;
                break;
            }
            if (type == memory_.memoryTypeCount) {
                type = i;
            }
        }
        if (type == memory_.memoryTypeCount) {
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        std::unique_ptr<Allocation> allocation{new (std::nothrow) Allocation{}};
        if (!allocation) {
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        const VkMemoryDedicatedAllocateInfo dedicated{
            VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, image, buffer};
        const VkMemoryAllocateInfo request{
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated, requirements.size, type};
        auto& info   = allocation->info_;
        auto  result = allocate_(device_, &request, nullptr, &info.fMemory);
        if (result != VK_SUCCESS) {
            return result;
        }
        info.fSize = requirements.size;
        if (host) {
            info.fFlags |= skgpu::VulkanAlloc::kMappable_Flag;
            if (flags & kPersistentlyMapped_AllocationPropertyFlag) {
                result = map_(device_, info.fMemory, 0, VK_WHOLE_SIZE, 0, &allocation->persistent_);
                if (result != VK_SUCCESS) {
                    free_(device_, info.fMemory, nullptr);
                    return result;
                }
            }
        }
        if (memory_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) {
            info.fFlags |= skgpu::VulkanAlloc::kLazilyAllocated_Flag;
        }
        bytes_.fetch_add(info.fSize, std::memory_order_relaxed);
        info.fBackendMemory = reinterpret_cast<Handle>(allocation.get());
        *out                = reinterpret_cast<Handle>(allocation.release());
        return VK_SUCCESS;
    }

    /**
     * @brief Logical device associated with the native resources.
     */
    VkDevice device_{};

    /**
     * @brief Vulkan memory handle or device memory properties for allocation.
     */
    VkPhysicalDeviceMemoryProperties memory_{};

    /**
     * @brief Device query for image alignment and memory types.
     */
    PFN_vkGetImageMemoryRequirements image_requirements_{};

    /**
     * @brief Device query for buffer alignment and memory types.
     */
    PFN_vkGetBufferMemoryRequirements buffer_requirements_{};

    /**
     * @brief Vulkan device memory allocation function.
     */
    PFN_vkAllocateMemory allocate_{};

    /**
     * @brief Vulkan device memory release function.
     */
    PFN_vkFreeMemory free_{};

    /**
     * @brief Function exposing host-visible device memory.
     */
    PFN_vkMapMemory map_{};

    /**
     * @brief Function ending host access to mapped device memory.
     */
    PFN_vkUnmapMemory unmap_{};

    /**
     * @brief Size of the allocation in bytes.
     */
    std::atomic<uint64_t> bytes_{};
};

}  // namespace XOS::UI::Detail

#endif
