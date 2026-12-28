/**
 * @file execute.cc
 * @brief Execute SPIR-V on a selected Vulkan compute queue with synchronous readback.
 */

#include "execute.h"

#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include "spirv.h"
#include "submission.h"

#include <algorithm>
#include <array>
#include <bit>

#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Vulkan {

namespace {
/**
 * @brief Select a queue family able to execute compute commands.
 * @param device Borrowed physical device.
 * @return Queue family index or the ignored sentinel.
 */
std::uint32_t ComputeQueue(const vk::raii::PhysicalDevice& device) {
    const auto families = device.getQueueFamilyProperties();
    for (std::uint32_t i = 0; i < families.size(); ++i) {
        if (families[i].queueFlags & vk::QueueFlagBits::eCompute) {
            return i;
        }
    }
    return VK_QUEUE_FAMILY_IGNORED;
}

/**
 * @brief Check for an exact Vulkan extension name.
 * @param extensions Properties returned by the loader.
 * @param name Null-terminated extension name.
 * @return True if the requested extension is present.
 */
bool HasExtension(const std::vector<vk::ExtensionProperties>& extensions, const char* name) {
    for (const auto& extension : extensions) {
        if (std::strcmp(extension.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Keep the Vulkan instance alive for the lifetime of its enumerated adapters.
 */
struct Inventory {
    /**
     * @brief Dispatch table from the linked Vulkan loader.
     */
    vk::raii::Context context_{vkGetInstanceProcAddr};

    /**
     * @brief Instance owning all enumerated physical device handles.
     */
    vk::raii::Instance instance_{nullptr};

    /**
     * @brief Only Vulkan 1.1 or newer adapters with compute queues.
     */
    std::vector<vk::raii::PhysicalDevice> adapters_;

    /**
     * @brief Enable portability enumeration when the loader advertises it.
     * @throws vk::SystemError If the loader cannot initialize Vulkan.
     */
    Inventory() {
        const vk::ApplicationInfo  app("Parallix", 1, nullptr, 0, VK_API_VERSION_1_1);
        vk::InstanceCreateInfo     config({}, &app);
        const auto                 extensions = context_.enumerateInstanceExtensionProperties();
        std::array<const char*, 2> enabled{};
        constexpr auto             kPortability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        if (HasExtension(extensions, kPortability)) {
            config.flags = vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR;
            enabled[config.enabledExtensionCount++] = kPortability;
        }
#if defined(__APPLE__) && defined(VK_EXT_layer_settings)
        constexpr std::int32_t  kDisabled = 0;
        const VkLayerSettingEXT precise{
            "MoltenVK",
            "MVK_CONFIG_FAST_MATH_ENABLED",
            VK_LAYER_SETTING_TYPE_INT32_EXT,
            1,
            &kDisabled};
        const VkLayerSettingsCreateInfoEXT settings{
            VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT, nullptr, 1, &precise};
        if (HasExtension(extensions, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)) {
            enabled[config.enabledExtensionCount++] = VK_EXT_LAYER_SETTINGS_EXTENSION_NAME;
            config.pNext                            = &settings;
        }
#endif
        config.ppEnabledExtensionNames = enabled.data();
        instance_                      = vk::raii::Instance(context_, config);
        for (auto& item : instance_.enumeratePhysicalDevices()) {
            if (item.getProperties().apiVersion >= VK_API_VERSION_1_1 &&
                ComputeQueue(item) != VK_QUEUE_FAMILY_IGNORED) {
                adapters_.push_back(std::move(item));
            }
        }
    }
};

/**
 * @brief Preserve adapter ordering between discovery and dispatch.
 * @return Process-local adapter inventory.
 * @throws vk::SystemError On loader initialization failure.
 */
const Inventory& Adapters() {
    static const Inventory kInventory;
    return kInventory;
}

}

/**
 * @brief List Vulkan compute adapters.
 * @return Device labels ordered by launch ordinal.
 * @throws std::runtime_error On driver failure.
 */
std::vector<std::string> DeviceNames() {
    std::vector<std::string> names;
    for (const auto& device : Adapters().adapters_) {
        const auto  properties = device.getProperties();
        std::string name(properties.deviceName.data());
#if defined(PARALLIX_MOLTENVK)
        name += " (MoltenVK)";
#endif
        if (properties.deviceType == vk::PhysicalDeviceType::eCpu) {
            name += " (software)";
        }
        names.push_back(std::move(name));
    }
    return names;
}

/**
 * @brief Initialize the selected Vulkan adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext context;
    return Open(ordinal, context);
}

/**
 * @brief Open one device and install its persistent array allocator.
 * @param ordinal Adapter index.
 * @param context Array context initialized for this computer.
 * @return Executor using the same native device for all buffers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& context) {
    const auto& adapters = Adapters().adapters_;
    if (ordinal >= adapters.size()) {
        throw std::invalid_argument("Invalid Vulkan ordinal");
    }
    const auto& adapter = adapters[ordinal];

    /*
     * Portability drivers require enabling their advertised subset extension.
     */
    const auto                      family    = ComputeQueue(adapter);
    constexpr float                 kPriority = 1.0f;
    const vk::DeviceQueueCreateInfo queueInfo({}, family, 1, &kPriority);
    vk::DeviceCreateInfo            deviceInfo({}, 1, &queueInfo);
    const char*                     subset = "VK_KHR_portability_subset";
    if (HasExtension(adapter.enumerateDeviceExtensionProperties(), subset)) {
        deviceInfo.enabledExtensionCount   = 1;
        deviceInfo.ppEnabledExtensionNames = &subset;
    }

    auto owner = std::make_shared<vk::raii::Device>(adapter, deviceInfo);
    /*
     * Bind persistent allocations to this exact logical device. The
     * mapped coherent address serves only explicit reads and writes.
     */
    context.allocate_ = [owner, ordinal](std::size_t count, std::span<float>& elements) {
        const auto& selected = Adapters().adapters_[ordinal];
        if (!count ||
            count > selected.getProperties().limits.maxStorageBufferRange / sizeof(float)) {
            throw std::invalid_argument("Resident array exceeds Vulkan storage limit");
        }
        auto storage =
            std::make_shared<Storage>(owner, selected.getMemoryProperties(), count * sizeof(float));
        elements = {reinterpret_cast<float*>(storage->data_), count};
        return storage;
    };
    auto mutex = std::make_shared<std::mutex>();
    auto cache = std::make_shared<Detail::ProgramCache<std::shared_ptr<Program>>>();
    auto arena = std::make_shared<std::optional<Storage>>();
    return [owner, mutex, family, ordinal, cache, arena](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "Vulkan")) {
            return;
        }

        const auto&                adapter = Adapters().adapters_[ordinal];
        const auto                 limits  = adapter.getProperties().limits;
        const Detail::TransferPlan plan(batch, limits.maxStorageBufferRange);
        const auto&                storage = plan.storage_;
        /*
         * Queue submission requires external synchronization on a shared device.
         */
        std::lock_guard lock(*mutex);
        const auto&     device = *owner;
        const auto      queue  = device.getQueue(family, 0);

        /*
         * Retain native allocations independently of public handles. Only
         * synchronous submissions may reuse the shared argument arena.
         */
        auto state                                            = std::make_shared<Submission>();
        state->owner_                                         = owner;
        Detail::ResidentContext*              resident        = nullptr;
        bool                                  needsHostResult = false;
        std::size_t                           direct          = 0;
        constexpr vk::DeviceSize              kCapacity       = 64ull << 20;
        const auto                            alignment  = limits.minStorageBufferOffsetAlignment;
        const auto                            properties = adapter.getMemoryProperties();
        std::vector<vk::DescriptorBufferInfo> resources;
        auto&                                 dedicated = state->storage_;
        std::vector<std::byte*>               pointers;
        resources.reserve(storage.size());
        pointers.reserve(storage.size());
        vk::DeviceSize required = 0;
        for (const auto& range : storage) {
            const auto length = range.bytes_.size();
            if (range.memory_) {
                const auto block   = std::static_pointer_cast<Storage>(range.memory_->resource_);
                auto*      context = range.memory_->owner_.get();
                if ((resident && resident != context) || block->owner_ != owner ||
                    block->data_ != range.bytes_.data() || block->capacity_ != length) {
                    throw std::invalid_argument("Invalid resident Vulkan binding");
                }
                resident = context;
                ++direct;
                dedicated.push_back(block);
                resources.emplace_back(*block->buffer_, 0, length);
                pointers.push_back(block->data_);
                continue;
            }
            needsHostResult |= range.writable_;
            const auto offset = (required + alignment - 1) & ~(alignment - 1);
            if (length <= kCapacity - offset) {
                resources.emplace_back(vk::Buffer{}, offset, length);
                pointers.push_back(nullptr);
                required = offset + length;
            } else {
                const auto& block =
                    dedicated.emplace_back(std::make_shared<Storage>(owner, properties, length));
                resources.emplace_back(*block->buffer_, 0, length);
                pointers.push_back(block->data_);
            }
        }
        const bool deferred = resident && !needsHostResult;
        auto&      scratch  = deferred ? state->arguments_ : *arena;
        if (required && (!scratch || scratch->capacity_ < required)) {
            const auto capacity = std::max<vk::DeviceSize>(4096, std::bit_ceil(required));
            scratch.emplace(owner, properties, capacity);
        }
        for (std::size_t i = 0; i < storage.size(); ++i) {
            if (!pointers[i]) {
                resources[i].buffer = *scratch->buffer_;
                pointers[i]         = scratch->data_ + resources[i].offset;
            }
            if (storage[i].upload_) {
                const auto bytes = storage[i].bytes_;
                std::memcpy(pointers[i], bytes.data(), bytes.size());
            }
        }

        /*
         * A single descriptor pool covers the whole batch, including every
         * sorting stride. Per-stage sets have different parameter offsets.
         */
        constexpr auto kStorage        = vk::DescriptorType::eStorageBuffer;
        std::uint64_t  descriptorCount = 0;
        for (const auto& slots : plan.bindings_) {
            descriptorCount += slots.size();
        }
        if (descriptorCount > UINT32_MAX) {
            throw std::length_error("Vulkan descriptor count exceeds 32-bit limits");
        }
        const vk::DescriptorPoolSize poolSize(
            kStorage, static_cast<std::uint32_t>(descriptorCount));
        auto& programs = state->programs_;
        programs.reserve(batch.size());
        auto& pool = state->pool_;
        pool       = vk::raii::DescriptorPool(
            device,
            vk::DescriptorPoolCreateInfo(
                vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
                static_cast<std::uint32_t>(batch.size()),
                poolSize));
        auto& ownedSets = state->sets_;
        ownedSets.reserve(batch.size());
        std::vector<vk::WriteDescriptorSet> writes;
        writes.reserve(descriptorCount);
        state->commands_ = vk::raii::CommandPool(device, vk::CommandPoolCreateInfo({}, family));
        state->list_     = device.allocateCommandBuffers(
            vk::CommandBufferAllocateInfo(*state->commands_, vk::CommandBufferLevel::ePrimary, 1));
        const auto& command = state->list_.front();
        command.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        for (std::size_t step = 0; step < batch.size(); ++step) {
            const auto& kernel   = batch[step].kernel_;
            const auto& dispatch = batch[step].dispatch_;
            const auto& bindings = plan.bindings_[step];
            const auto  groups   = kernel.BlockCount(dispatch.count_);
            if (groups > limits.maxComputeWorkGroupCount[0] ||
                kernel.BlockSize() > limits.maxComputeWorkGroupSize[0] ||
                kernel.BlockSize() > limits.maxComputeWorkGroupInvocations ||
                bindings.size() > limits.maxPerStageDescriptorStorageBuffers ||
                bindings.size() > limits.maxDescriptorSetStorageBuffers) {
                throw std::length_error("Vulkan dispatch exceeds adapter limits");
            }
            const auto slots   = static_cast<std::uint32_t>(bindings.size());
            const auto program = cache->Get(kernel, dispatch, [&](const Kernel& programKernel) {
                std::vector<vk::DescriptorSetLayoutBinding> layoutBindings;
                layoutBindings.reserve(slots);
                for (std::uint32_t i = 0; i < slots; ++i) {
                    layoutBindings.emplace_back(i, kStorage, 1, vk::ShaderStageFlagBits::eCompute);
                }
                auto result     = std::make_shared<Program>();
                result->owner_  = owner;
                result->layout_ = vk::raii::DescriptorSetLayout(
                    device, vk::DescriptorSetLayoutCreateInfo({}, layoutBindings));
                result->pipeline_layout_ = vk::raii::PipelineLayout(
                    device, vk::PipelineLayoutCreateInfo({}, *result->layout_));
                const auto                   spirv = Generate(programKernel);
                const vk::raii::ShaderModule shader(device, vk::ShaderModuleCreateInfo({}, spirv));
                const vk::PipelineShaderStageCreateInfo stage(
                    {}, vk::ShaderStageFlagBits::eCompute, *shader, "main");
                result->pipeline_ = vk::raii::Pipeline(
                    device,
                    nullptr,
                    vk::ComputePipelineCreateInfo({}, stage, *result->pipeline_layout_));
                return result;
            });
            programs.push_back(program);
            const auto& sets = ownedSets.emplace_back(device.allocateDescriptorSets(
                vk::DescriptorSetAllocateInfo(*pool, *program->layout_)));
            for (std::uint32_t i = 0; i < slots; ++i) {
                writes.emplace_back(
                    *sets.front(), i, 0, 1, kStorage, nullptr, &resources[bindings[i].index_]);
            }
        }
        device.updateDescriptorSets(writes, {});
        const Program* active = nullptr;
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const auto& program = programs[step];
                const auto& sets    = ownedSets[step];
                const auto  groups  = batch[step].kernel_.BlockCount(batch[step].dispatch_.count_);

                /*
                 * Order storage reads and writes even when the next descriptor set
                 * binds the same allocation at a different slot.
                 */
                if (iteration || step || resident) {
                    const vk::MemoryBarrier dependency(
                        vk::AccessFlagBits::eShaderWrite,
                        vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite);
                    command.pipelineBarrier(
                        vk::PipelineStageFlagBits::eComputeShader,
                        vk::PipelineStageFlagBits::eComputeShader,
                        {},
                        dependency,
                        {},
                        {});
                }
                if (active != program.get()) {
                    command.bindPipeline(vk::PipelineBindPoint::eCompute, *program->pipeline_);
                    active = program.get();
                }
                command.bindDescriptorSets(
                    vk::PipelineBindPoint::eCompute,
                    *program->pipeline_layout_,
                    0,
                    *sets.front(),
                    {});
                command.dispatch(groups, 1, 1);
            }
        }

        /*
         * Queue completion and the host barrier make coherent shader writes
         * visible before copying any results to borrowed host arrays.
         */
        const vk::MemoryBarrier barrier(
            vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eHostRead);
        command.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eHost,
            {},
            barrier,
            {},
            {});
        command.end();
        vk::SubmitInfo submit;
        submit.setCommandBuffers(*command);
        /*
         * Register before submission so allocation failure cannot release
         * active resources. The first shader barrier also orders previous
         * submissions on this queue. No host copy is needed for native slots.
         */
        if (deferred) {
            state->fence_ = vk::raii::Fence(device, vk::FenceCreateInfo{});
            resident->pending_.emplace_back([state](bool wait) { return state->Finish(wait); });
            queue.submit(submit, *state->fence_);
            state->pending_ = true;
        } else {
            queue.submit(submit);
        }
        if (resident) {
            ++resident->traffic_.submissions_;
            resident->traffic_.device_bindings_ += direct;
        }
        if (deferred) {
            return;
        }
        queue.waitIdle();
        for (std::size_t i = 0; i < storage.size(); ++i) {
            if (storage[i].writable_ && !storage[i].memory_) {
                const auto bytes = storage[i].bytes_;
                std::memcpy(bytes.data(), pointers[i], bytes.size());
            }
        }
    };
}

/**
 * @brief Execute SPIR-V on a selected Vulkan compute queue with synchronous readback.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based Vulkan adapter index.
 * @throws std::invalid_argument For invalid arguments.
 * @throws std::length_error For device limit violations.
 * @throws std::runtime_error On device or submission failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::Vulkan
