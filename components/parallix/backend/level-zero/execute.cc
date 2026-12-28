/**
 * @file execute.cc
 * @brief Discover Intel GPUs and submit resident batches with oneAPI Level Zero.
 */

#include "execute.h"

#include "compile.h"
#include "submission.h"
#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace XOS::Parallix::LevelZero {
namespace {

/**
 * @brief Preserve a failing Level Zero operation and its result code.
 * @param result Driver status.
 * @param operation Diagnostic operation name.
 * @throws std::runtime_error On a failed driver call.
 */
void Check(ze_result_t result, std::string_view operation) {
    if (result != ZE_RESULT_SUCCESS) {
        throw std::runtime_error(
            std::string(operation) + " failed with Level Zero status " +
            std::to_string(static_cast<std::uint32_t>(result)));
    }
}

/**
 * @brief Keep a driver, root device and compute queue family together.
 */
struct Adapter {
    /**
     * @brief Driver-owned handles valid until process shutdown.
     */
    ze_driver_handle_t driver_;
    ze_device_handle_t device_;

    /**
     * @brief Compute-capable queue group on this adapter.
     */
    std::uint32_t group_;

    /**
     * @brief Name, PCI identifier and maximum allocation size.
     */
    ze_device_properties_t properties_;

    /**
     * @brief Maximum group count along the dispatch axis.
     */
    std::uint32_t max_groups_;

    /**
     * @brief Maximum legal thread count for a one-dimensional group.
     */
    std::uint32_t max_width_;
};

/**
 * @brief Enumerate Intel root GPUs exposing a usable compute queue and group size.
 * @return Owned selections in driver and device order.
 * @throws std::runtime_error On runtime discovery failure.
 */
std::vector<Adapter> Adapters() {
    Check(zeInit(ZE_INIT_FLAG_GPU_ONLY), "zeInit");
    std::uint32_t count = 0;
    Check(zeDriverGet(&count, nullptr), "zeDriverGet");
    std::vector<ze_driver_handle_t> drivers(count);
    if (count) {
        Check(zeDriverGet(&count, drivers.data()), "zeDriverGet");
    }
    std::vector<Adapter> result;
    for (auto driver : drivers) {
        Check(zeDeviceGet(driver, &count, nullptr), "zeDeviceGet");
        if (!count) {
            continue;
        }
        std::vector<ze_device_handle_t> devices(count);
        Check(zeDeviceGet(driver, &count, devices.data()), "zeDeviceGet");
        for (auto device : devices) {
            ze_device_properties_t info{};
            info.stype = ZE_STRUCTURE_TYPE_DEVICE_PROPERTIES;
            Check(zeDeviceGetProperties(device, &info), "zeDeviceGetProperties");
            if (info.type != ZE_DEVICE_TYPE_GPU || info.vendorId != 0x8086) {
                continue;
            }
            ze_device_compute_properties_t compute{};
            compute.stype = ZE_STRUCTURE_TYPE_DEVICE_COMPUTE_PROPERTIES;
            Check(zeDeviceGetComputeProperties(device, &compute), "zeDeviceGetComputeProperties");
            if (compute.maxTotalGroupSize < kGroupSize || compute.maxGroupSizeX < kGroupSize) {
                continue;
            }

            /*
             * A copy-only family cannot execute the graph. Keep one
             * ordinal per physical device even if several groups qualify.
             */
            Check(
                zeDeviceGetCommandQueueGroupProperties(device, &count, nullptr),
                "zeDeviceGetCommandQueueGroupProperties");
            if (!count) {
                continue;
            }
            std::vector<ze_command_queue_group_properties_t> groups(count);
            for (auto& group : groups) {
                group.stype = ZE_STRUCTURE_TYPE_COMMAND_QUEUE_GROUP_PROPERTIES;
            }
            Check(
                zeDeviceGetCommandQueueGroupProperties(device, &count, groups.data()),
                "zeDeviceGetCommandQueueGroupProperties");
            for (std::uint32_t i = 0; i < count; ++i) {
                if (groups[i].numQueues &&
                    (groups[i].flags & ZE_COMMAND_QUEUE_GROUP_PROPERTY_FLAG_COMPUTE)) {
                    result.push_back(
                        {driver,
                         device,
                         i,
                         info,
                         compute.maxGroupCountX,
                         std::min(compute.maxTotalGroupSize, compute.maxGroupSizeX)});
                    break;
                }
            }
        }
    }
    return result;
}

/**
 * @brief Compile and load an OpenCL Kernel-model SPIR-V module for one device.
 * @param context Shared context retained until module destruction.
 * @param adapter Selected Intel GPU and properties.
 * @param graph Physical program.
 * @return Immutable module, reusable with independent kernel argument sets.
 * @throws std::invalid_argument For unsupported graph nodes.
 * @throws std::runtime_error For compiler, linker or module errors.
 */
Owner<ze_module_handle_t>
Load(const Owner<ze_context_handle_t>& context, const Adapter& adapter, const Kernel& graph) {
    std::ostringstream target;
    target << "0x" << std::hex << adapter.properties_.deviceId;
    const auto       code = Compile(graph, target.str());
    ze_module_desc_t descriptor{};
    descriptor.stype                    = ZE_STRUCTURE_TYPE_MODULE_DESC;
    descriptor.format                   = ZE_MODULE_FORMAT_IL_SPIRV;
    descriptor.inputSize                = code.size() * sizeof(std::uint32_t);
    descriptor.pInputModule             = reinterpret_cast<const std::uint8_t*>(code.data());
    ze_module_handle_t           module = nullptr;
    ze_module_build_log_handle_t log    = nullptr;
    const auto result = zeModuleCreate(context.get(), adapter.device_, &descriptor, &module, &log);
    if (log) {
        const Owner<ze_module_build_log_handle_t> guard(log, zeModuleBuildLogDestroy);
        if (result != ZE_RESULT_SUCCESS) {
            std::size_t size = 0;
            Check(zeModuleBuildLogGetString(log, &size, nullptr), "zeModuleBuildLogGetString");
            std::string text(size, '\0');
            if (size) {
                Check(
                    zeModuleBuildLogGetString(log, &size, text.data()),
                    "zeModuleBuildLogGetString");
            }
            Check(result, "zeModuleCreate " + text);
        }
    }
    Check(result, "zeModuleCreate");
    return {module, [context](ze_module_handle_t handle) { zeModuleDestroy(handle); }};
}

/**
 * @brief Allocate a native range shared by command lists and resident handles.
 * @param context Context used to release the allocation.
 * @param adapter Selected Intel device and allocation limit.
 * @param bytes Number of device bytes to reserve.
 * @return Owned native pointer.
 * @throws std::length_error Above the adapter limit.
 * @throws std::runtime_error On driver failure.
 */
Owner<void*>
Allocate(const Owner<ze_context_handle_t>& context, const Adapter& adapter, std::size_t bytes) {
    if (bytes > adapter.properties_.maxMemAllocSize) {
        throw std::length_error("Level Zero allocation exceeds device limit");
    }
    ze_device_mem_alloc_desc_t memory{};
    memory.stype  = ZE_STRUCTURE_TYPE_DEVICE_MEM_ALLOC_DESC;
    void* address = nullptr;
    Check(
        zeMemAllocDevice(context.get(), &memory, bytes, 0, adapter.device_, &address),
        "zeMemAllocDevice");
    return {address, [context](void* p) { zeMemFree(context.get(), p); }};
}

/**
 * @brief Copy one explicit host transfer after any earlier uses of this array have retired.
 * @param context Device context shared by both queue types.
 * @param adapter Selected Intel queue group.
 * @param target Destination valid through synchronous completion.
 * @param source Source valid through synchronous completion.
 * @param bytes Number of bytes requested by the caller.
 * @throws std::runtime_error On command creation or transfer failure.
 */
void Transfer(
    const Owner<ze_context_handle_t>& context,
    const Adapter&                    adapter,
    void*                             target,
    const void*                       source,
    std::size_t                       bytes) {
    /*
     * A synchronous immediate list lets Upload release its host pointer
     * on return. A new upload has no dependencies on unrelated arrays.
     */
    ze_command_queue_desc_t descriptor{};
    descriptor.stype              = ZE_STRUCTURE_TYPE_COMMAND_QUEUE_DESC;
    descriptor.ordinal            = adapter.group_;
    descriptor.mode               = ZE_COMMAND_QUEUE_MODE_SYNCHRONOUS;
    ze_command_list_handle_t list = nullptr;
    Check(
        zeCommandListCreateImmediate(context.get(), adapter.device_, &descriptor, &list),
        "zeCommandListCreateImmediate");
    const Owner<ze_command_list_handle_t> commands(list, zeCommandListDestroy);
    Check(
        zeCommandListAppendMemoryCopy(list, target, source, bytes, nullptr, 0, nullptr),
        "zeCommandListAppendMemoryCopy");
}

/**
 * @brief Submit a batch, deferring completion when no host result is required.
 * @param adapter Selected compute queue family.
 * @param context Retained owner for all device allocations.
 * @param queue Ordered queue shared across submissions on this computer.
 * @param plan Validated deduplicated byte ranges and binding order.
 * @param batch Dispatch dimensions borrowed until the queue completes.
 * @param modules Cached programs retained until every kernel is destroyed.
 * @param repeats Iteration count for the complete graph.
 * @throws std::length_error For an oversized dispatch.
 * @throws std::runtime_error On resource, recording or execution errors.
 */
void Submit(
    const Adapter&                             adapter,
    const Owner<ze_context_handle_t>&          context,
    const Owner<ze_command_queue_handle_t>&    queue,
    const Detail::TransferPlan&                plan,
    std::span<const Detail::Invocation>        batch,
    std::span<const Owner<ze_module_handle_t>> modules,
    std::uint32_t                              repeats) {
    /*
     * Keep the native queue alive without capturing the array context in
     * its own pending list. Host outputs still require a blocking fence.
     */
    auto state    = std::make_shared<Submission>();
    state->queue_ = queue;
    state->modules_.assign(modules.begin(), modules.end());
    auto&                    buffers   = state->buffers_;
    auto&                    entries   = state->entries_;
    Detail::ResidentContext* owner     = nullptr;
    std::size_t              direct    = 0;
    bool                     needsHost = false;
    for (const auto& range : plan.storage_) {
        if (range.memory_) {
            if (owner && owner != range.memory_->owner_.get()) {
                throw std::invalid_argument("Mixed Level Zero device contexts");
            }
            owner = range.memory_->owner_.get();
            ++direct;
        } else {
            needsHost |= range.writable_;
        }
    }
    const bool             deferred = owner && !needsHost;
    ze_command_list_desc_t listDescriptor{};
    listDescriptor.stype                    = ZE_STRUCTURE_TYPE_COMMAND_LIST_DESC;
    listDescriptor.commandQueueGroupOrdinal = adapter.group_;
    ze_command_list_handle_t list           = nullptr;
    Check(
        zeCommandListCreate(context.get(), adapter.device_, &listDescriptor, &list),
        "zeCommandListCreate");
    state->commands_.reset(list, zeCommandListDestroy);
    const auto copy = [&](void* to, const void* from, std::size_t size) {
        Check(
            zeCommandListAppendMemoryCopy(list, to, from, size, nullptr, 0, nullptr),
            "zeCommandListAppendMemoryCopy");
    };
    const auto barrier = [&] {
        Check(zeCommandListAppendBarrier(list, nullptr, 0, nullptr), "zeCommandListAppendBarrier");
    };
    buffers.reserve(plan.storage_.size());
    for (const auto& range : plan.storage_) {
        if (range.memory_) {
            buffers.push_back(range.memory_->resource_);
            continue;
        }
        auto& target = buffers.emplace_back(Allocate(context, adapter, range.Size()));
        if (range.upload_) {
            if (deferred) {
                const auto& bytes =
                    state->uploads_.emplace_back(range.bytes_.begin(), range.bytes_.end());
                copy(target.get(), bytes.data(), bytes.size());
            } else {
                copy(target.get(), range.bytes_.data(), range.Size());
            }
        }
    }
    barrier();

    /*
     * Each entry has mutable argument slots. Never share entries between
     * concurrent submissions, even when they use identical program text.
     */
    entries.reserve(batch.size());
    for (std::size_t i = 0; i < batch.size(); ++i) {
        ze_kernel_desc_t descriptor{};
        descriptor.stype          = ZE_STRUCTURE_TYPE_KERNEL_DESC;
        descriptor.pKernelName    = "compute_main";
        ze_kernel_handle_t kernel = nullptr;
        Check(zeKernelCreate(modules[i].get(), &descriptor, &kernel), "zeKernelCreate");
        entries.emplace_back(kernel, zeKernelDestroy);
        Check(
            zeKernelSetGroupSize(kernel, batch[i].kernel_.BlockSize(), 1, 1),
            "zeKernelSetGroupSize");
        std::uint32_t index = 0;
        for (const auto& slot : plan.bindings_[i]) {
            const auto address = buffers[slot.index_].get();
            Check(
                zeKernelSetArgumentValue(kernel, index++, sizeof(address), &address),
                "zeKernelSetArgumentValue");
        }
    }
    for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
        for (std::size_t i = 0; i < batch.size(); ++i) {
            const auto groups = batch[i].kernel_.BlockCount(batch[i].dispatch_.count_);
            if (groups > adapter.max_groups_) {
                throw std::length_error("Level Zero dispatch exceeds the device group limit");
            }
            const ze_group_count_t grid{groups, 1, 1};
            Check(
                zeCommandListAppendLaunchKernel(list, entries[i].get(), &grid, nullptr, 0, nullptr),
                "zeCommandListAppendLaunchKernel");
            barrier();
        }
    }
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        const auto& range = plan.storage_[i];
        if (range.writable_ && !range.memory_) {
            copy(range.bytes_.data(), buffers[i].get(), range.bytes_.size());
        }
    }
    Check(zeCommandListClose(list), "zeCommandListClose");
    /*
     * Arm the lifetime guard before submission so a host allocation
     * failure can never free resources already in use by the GPU.
     */
    ze_fence_desc_t descriptor{};
    descriptor.stype        = ZE_STRUCTURE_TYPE_FENCE_DESC;
    ze_fence_handle_t fence = nullptr;
    Check(zeFenceCreate(queue.get(), &descriptor, &fence), "zeFenceCreate");
    state->fence_.reset(fence, zeFenceDestroy);
    if (deferred) {
        owner->pending_.emplace_back([state](bool wait) {
            const auto handle = state->fence_.get();
            const auto status =
                wait ? zeFenceHostSynchronize(handle, UINT64_MAX) : zeFenceQueryStatus(handle);
            if (!wait && status == ZE_RESULT_NOT_READY) {
                return false;
            }
            Check(status, wait ? "zeFenceHostSynchronize" : "zeFenceQueryStatus");
            return true;
        });
    }
    const auto status = zeCommandQueueExecuteCommandLists(queue.get(), 1, &list, fence);
    if (status != ZE_RESULT_SUCCESS && deferred) {
        owner->pending_.pop_back();
    }
    Check(status, "zeCommandQueueExecuteCommandLists");
    if (owner) {
        ++owner->traffic_.submissions_;
        owner->traffic_.device_bindings_ += direct;
    }
    if (!deferred) {
        Check(zeFenceHostSynchronize(fence, UINT64_MAX), "zeFenceHostSynchronize");
    }
}

}

/**
 * @brief List usable Intel Level Zero GPUs.
 * @return Owned names in driver order.
 * @throws std::runtime_error On driver errors.
 */
std::vector<std::string> DeviceNames() {
    std::vector<std::string> result;
    for (const auto& adapter : Adapters()) {
        result.emplace_back(adapter.properties_.name);
    }
    return result;
}

/**
 * @brief Retain one Level Zero context and module cache across repeated launches.
 * @param ordinal Zero-based GPU index from discovery.
 * @return Shared executor with per-call command resources.
 * @throws std::invalid_argument For an unknown adapter.
 * @throws std::runtime_error For driver initialization errors.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext resident;
    return Open(ordinal, resident);
}

/**
 * @brief Open a shared Level Zero queue and native device array allocator.
 * @param ordinal Zero-based device index.
 * @param resident Array context initialized for the selected device.
 * @return Executor sharing the native context used for explicit transfers.
 * @throws std::invalid_argument For an unknown adapter.
 * @throws std::runtime_error On driver initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident) {
    const auto devices = Adapters();
    if (ordinal >= devices.size()) {
        throw std::invalid_argument("Invalid Level Zero ordinal");
    }
    const auto        adapter = devices[ordinal];
    ze_context_desc_t descriptor{};
    descriptor.stype        = ZE_STRUCTURE_TYPE_CONTEXT_DESC;
    ze_context_handle_t raw = nullptr;
    Check(zeContextCreate(adapter.driver_, &descriptor, &raw), "zeContextCreate");
    const Owner<ze_context_handle_t> context(raw, zeContextDestroy);
    /*
     * One ordered queue carries all resident dispatches. The native
     * context must outlive the queue, device pointers and modules.
     */
    ze_command_queue_desc_t queueDescriptor{};
    queueDescriptor.stype            = ZE_STRUCTURE_TYPE_COMMAND_QUEUE_DESC;
    queueDescriptor.ordinal          = adapter.group_;
    queueDescriptor.mode             = ZE_COMMAND_QUEUE_MODE_ASYNCHRONOUS;
    ze_command_queue_handle_t handle = nullptr;
    Check(
        zeCommandQueueCreate(raw, adapter.device_, &queueDescriptor, &handle),
        "zeCommandQueueCreate");
    const Owner<ze_command_queue_handle_t> queue(
        handle, [context](ze_command_queue_handle_t q) { zeCommandQueueDestroy(q); });
    resident.allocate_ = [context, adapter](std::size_t count, std::span<float>&) {
        return Allocate(context, adapter, count * sizeof(float));
    };
    resident.write_ = [context, adapter](void* target, std::span<const float> values) {
        Transfer(context, adapter, target, values.data(), values.size_bytes());
    };
    resident.read_ = [context, adapter](void* source, std::span<float> values) {
        Transfer(context, adapter, values.data(), source, values.size_bytes());
    };
    auto cache = std::make_shared<Detail::ProgramCache<Owner<ze_module_handle_t>>>();
    return [adapter, context, queue, cache](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "Level Zero") || !repeats) {
            return;
        }
        const Detail::TransferPlan             plan(batch, adapter.properties_.maxMemAllocSize);
        std::vector<Owner<ze_module_handle_t>> modules;
        for (const auto& item : batch) {
            if (item.kernel_.BlockSize() > adapter.max_width_) {
                throw std::length_error("Level Zero block width exceeds device limit");
            }
            modules.push_back(cache->Get(item.kernel_, item.dispatch_, [&](const Kernel& graph) {
                return Load(context, adapter, graph);
            }));
        }
        Submit(adapter, context, queue, plan, batch, modules, repeats);
    };
}

/**
 * @brief Execute one kernel in a temporary Level Zero context.
 * @param kernel Frozen graph.
 * @param dispatch Borrowed synchronous arguments.
 * @param ordinal Selected GPU.
 * @throws std::invalid_argument For invalid adapter or bindings.
 * @throws std::runtime_error On driver or compiler failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::LevelZero
