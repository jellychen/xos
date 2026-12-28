/**
 * @file execute.cc
 * @brief Execute a generated WebGPU module through native Dawn with synchronous readback.
 */

#include "execute.h"

#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include "wgsl.h"

#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

#include <webgpu/webgpu_cpp.h>
#if defined(PARALLIX_DAWN_COMBINED)
#include <dawn/dawn_proc.h>
#include <dawn/native/DawnNative.h>
#endif

namespace XOS::Parallix::WebGpu {

namespace {
/**
 * @brief Retain adapter references and their owning instance for stable ordinal selection.
 */
struct Inventory {
#if defined(PARALLIX_DAWN_COMBINED)
    /**
     * @brief Own native enumeration until the final adapter is released.
     */
    std::unique_ptr<dawn::native::Instance> native_;
#endif
    /**
     * @brief Instance used for synchronous future completion.
     */
    wgpu::Instance instance_;

    /**
     * @brief Usable adapters in discovery order.
     */
    std::vector<wgpu::Adapter> adapters_;

    /**
     * @brief Reuse each adapter's single device for subsequent launches.
     */
    mutable std::vector<wgpu::Device> devices_;

    /**
     * @brief Serialize queue readback and validation scopes per adapter.
     */
    std::vector<std::unique_ptr<std::mutex>> locks_;

    /**
     * @brief Parallel display names indexed by public ordinal.
     */
    std::vector<std::string> names_;

    /**
     * @brief Discover adapters using native Dawn or the packaged WebGPU API.
     * @throws std::runtime_error When instance creation or waiting fails.
     */
    Inventory() {
        /*
         * A native build exposes every adapter, including devices on different
         * underlying graphics APIs. WebGPU-only packages expose a preferred device.
         */
        constexpr auto           kTimed = wgpu::InstanceFeatureName::TimedWaitAny;
        wgpu::InstanceDescriptor descriptor;
        descriptor.requiredFeatureCount = 1;
        descriptor.requiredFeatures     = &kTimed;
#if defined(PARALLIX_DAWN_COMBINED)
        dawnProcSetProcs(&dawn::native::GetProcs());
        native_   = std::make_unique<dawn::native::Instance>(&descriptor);
        instance_ = wgpu::Instance(native_->Get());
        if (!instance_) {
            throw std::runtime_error("Dawn instance unavailable");
        }
        for (const auto& item : native_->EnumerateAdapters()) {
            Add(wgpu::Adapter(item.Get()));
        }
#else
        instance_ = wgpu::CreateInstance(&descriptor);
        if (!instance_) {
            throw std::runtime_error("Dawn instance unavailable");
        }
        const auto future = instance_.RequestAdapter(
            nullptr,
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView) {
                if (status == wgpu::RequestAdapterStatus::Success) {
                    Add(adapter);
                }
            });
        if (instance_.WaitAny(future, std::numeric_limits<std::uint64_t>::max()) !=
            wgpu::WaitStatus::Success) {
            throw std::runtime_error("Dawn discovery failed");
        }
#endif
    }

    /**
     * @brief Keep a real adapter and its descriptive hardware name.
     * @param adapter Borrowed candidate retained on success.
     */
    void Add(const wgpu::Adapter& adapter) {
        wgpu::AdapterInfo info;
        if (!adapter || !adapter.GetInfo(&info) || info.backendType == wgpu::BackendType::Null) {
            return;
        }
        std::string name(std::string_view{info.device});
        if (name.empty()) {
            name = std::string_view{info.description};
        }
        if (name.empty()) {
            name = "WebGPU adapter";
        }
        if (info.adapterType == wgpu::AdapterType::CPU) {
            name += " (software)";
        }
        names_.push_back(std::move(name));
        adapters_.push_back(adapter);
        devices_.emplace_back();
        locks_.push_back(std::make_unique<std::mutex>());
    }
};

/**
 * @brief Share the same enumeration between discovery and execution.
 * @return Process-local adapter list.
 * @throws std::runtime_error For a failed discovery.
 */
const Inventory& Adapters() {
    static const Inventory kInventory;
    return kInventory;
}

}

/**
 * @brief List available WebGPU adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
std::vector<std::string> DeviceNames() {
    return Adapters().names_;
}

/**
 * @brief Initialize the selected WebGpu adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext resident;
    return Open(ordinal, resident);
}

/**
 * @brief Open one device and install its persistent array operations.
 * @param ordinal Adapter index.
 * @param resident Array context initialized for this computer.
 * @return Executor using the same native device for all buffers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident) {
    const auto& inventory = Adapters();
    if (ordinal >= inventory.adapters_.size()) {
        throw std::invalid_argument("Invalid WebGPU ordinal");
    }

    /*
     * Dawn adapters allow one device request. All computers on this adapter
     * share the native device and serialize error scopes and readback.
     */
    std::lock_guard lock(*inventory.locks_[ordinal]);
    auto&           device = inventory.devices_[ordinal];
    if (!device) {
        constexpr auto         kOptions = wgpu::FeatureName::ShaderModuleCompilationOptions;
        wgpu::DeviceDescriptor descriptor;
        const auto&            adapter = inventory.adapters_[ordinal];
        if (adapter.HasFeature(kOptions)) {
            descriptor.requiredFeatureCount = 1;
            descriptor.requiredFeatures     = &kOptions;
        }

        /*
         * A forward pass with three inputs, a seed and four outputs needs
         * nine storage bindings including dispatch metadata. Request the
         * adapter's actual limit on the sole device creation call. Leave
         * unrelated limits unspecified and validate each launch below.
         */
        wgpu::Limits available, required;
        if (!adapter.GetLimits(&available)) {
            throw std::runtime_error("Dawn adapter limits unavailable");
        }
        required.maxStorageBuffersPerShaderStage = available.maxStorageBuffersPerShaderStage;
        descriptor.requiredLimits                = &required;
        device                                   = adapter.CreateDevice(&descriptor);
    }
    if (!device) {
        throw std::runtime_error("Dawn device unavailable");
    }
    /*
     * GPU-only storage needs no host shadow. WebGPU provides zeroed
     * initial contents, and only an explicit Get allocates staging space.
     */
    resident.zero_initialized_ = true;
    resident.allocate_         = [ordinal](std::size_t count, std::span<float>&) {
        const auto&           inventory = Adapters();
        const std::lock_guard lock(*inventory.locks_[ordinal]);
        const auto&           device = inventory.devices_[ordinal];
        wgpu::Limits          limits;
        if (!device.GetLimits(&limits) ||
            count > limits.maxStorageBufferBindingSize / sizeof(float) ||
            count > limits.maxBufferSize / sizeof(float)) {
            throw std::invalid_argument("Resident array exceeds Dawn storage limit");
        }
        wgpu::BufferDescriptor desc;
        desc.size = count * sizeof(float);
        desc.usage =
            wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
        auto buffer = std::make_shared<wgpu::Buffer>(device.CreateBuffer(&desc));
        if (!*buffer) {
            throw std::runtime_error("Cannot allocate resident Dawn buffer");
        }
        return buffer;
    };
    resident.write_ = [ordinal](void* raw, std::span<const float> source) {
        const auto&           inventory = Adapters();
        const std::lock_guard lock(*inventory.locks_[ordinal]);
        const auto            queue = inventory.devices_[ordinal].GetQueue();
        queue.WriteBuffer(*static_cast<wgpu::Buffer*>(raw), 0, source.data(), source.size_bytes());
    };
    resident.read_ = [ordinal](void* raw, std::span<float> target) {
        const auto&            inventory = Adapters();
        const std::lock_guard  lock(*inventory.locks_[ordinal]);
        const auto&            device = inventory.devices_[ordinal];
        wgpu::BufferDescriptor desc;
        desc.usage   = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
        desc.size    = target.size_bytes();
        auto stage   = device.CreateBuffer(&desc);
        auto encoder = device.CreateCommandEncoder();
        encoder.CopyBufferToBuffer(*static_cast<wgpu::Buffer*>(raw), 0, stage, 0, desc.size);
        const auto commands = encoder.Finish();
        device.GetQueue().Submit(1, &commands);

        /*
         * The map completes after the copy. No other array is staged.
         */
        const auto mapped = std::make_shared<bool>(false);
        const auto future = stage.MapAsync(
            wgpu::MapMode::Read,
            0,
            desc.size,
            wgpu::CallbackMode::WaitAnyOnly,
            [mapped](wgpu::MapAsyncStatus status, wgpu::StringView) {
                *mapped = status == wgpu::MapAsyncStatus::Success;
            });
        if (inventory.instance_.WaitAny(future, UINT64_MAX) != wgpu::WaitStatus::Success ||
            !*mapped) {
            throw std::runtime_error("Dawn resident readback failed");
        }
        const auto* data = stage.GetConstMappedRange(0, desc.size);
        if (!data) {
            throw std::runtime_error("Dawn readback mapping unavailable");
        }
        std::memcpy(target.data(), data, target.size_bytes());
        stage.Unmap();
    };
    using Program = std::pair<wgpu::BindGroupLayout, wgpu::ComputePipeline>;
    auto cache    = std::make_shared<Detail::ProgramCache<Program>>();
    return [ordinal, cache](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "Dawn")) {
            return;
        }
        const auto& inventory = Adapters();

        const auto& instance = inventory.instance_;

        const auto wait = [&](wgpu::Future future) {
            if (instance.WaitAny(future, std::numeric_limits<std::uint64_t>::max()) !=
                wgpu::WaitStatus::Success) {
                throw std::runtime_error("Dawn future failed");
            }
        };
        constexpr auto kMode = wgpu::CallbackMode::WaitAnyOnly;

        /*
         * Dawn consumes the adapter on first device creation. Keep that device
         * and its validation scope isolated from concurrent dispatches.
         */
        std::lock_guard lock(*inventory.locks_[ordinal]);
        auto&           device = inventory.devices_[ordinal];
        wgpu::Limits    limits;
        if (!device || !device.GetLimits(&limits)) {
            throw std::runtime_error("Dawn device unavailable");
        }

        const Detail::TransferPlan plan(batch, limits.maxStorageBufferBindingSize);
        const auto&                storage = plan.storage_;
        auto                       queue   = device.GetQueue();
        const auto                 check   = [&] {
            std::string error;
            wait(device.PopErrorScope(
                kMode,
                [&](wgpu::PopErrorScopeStatus status,
                    wgpu::ErrorType           type,
                    wgpu::StringView          message) {
                    if (status != wgpu::PopErrorScopeStatus::Success ||
                        type != wgpu::ErrorType::NoError) {
                        error = "Dawn validation: ";
                        error += std::string_view(message);
                    }
                }));
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        };
        device.PushErrorScope(wgpu::ErrorFilter::Validation);
        std::vector<wgpu::Buffer> arrays;
        Detail::ResidentContext*  owner           = nullptr;
        std::size_t               direct          = 0;
        bool                      needsHostResult = false;
        for (const auto& slot : storage) {
            if (slot.memory_) {
                owner = slot.memory_->owner_.get();
                arrays.push_back(*static_cast<wgpu::Buffer*>(slot.memory_->resource_.get()));
                ++direct;
                continue;
            }
            needsHostResult |= slot.writable_;
            wgpu::BufferDescriptor desc;
            desc.size          = slot.bytes_.size();
            desc.usage         = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst |
                                 wgpu::BufferUsage::CopySrc;
            const auto& buffer = arrays.emplace_back(device.CreateBuffer(&desc));
            if (slot.upload_) {
                queue.WriteBuffer(buffer, 0, slot.bytes_.data(), slot.bytes_.size());
            }
        }
        auto encoder = device.CreateCommandEncoder();
        check();

        /*
         * Record one pass per launch. Dawn tracks transitions from writable
         * storage to read-only bindings across these pass boundaries.
         */
        std::vector<std::pair<wgpu::ComputePipeline, wgpu::BindGroup>> programs;
        for (std::size_t step = 0; step < batch.size(); ++step) {
            const auto& kernel   = batch[step].kernel_;
            const auto& dispatch = batch[step].dispatch_;
            const auto& slots    = plan.bindings_[step];
            const auto  groups   = kernel.BlockCount(dispatch.count_);
            if (groups > limits.maxComputeWorkgroupsPerDimension ||
                kernel.BlockSize() > limits.maxComputeWorkgroupSizeX ||
                kernel.BlockSize() > limits.maxComputeInvocationsPerWorkgroup) {
                throw std::length_error("Dawn workgroup size or count exceeds device limits");
            }
            if (slots.size() > limits.maxStorageBuffersPerShaderStage) {
                throw std::length_error(
                    "Dawn needs " + std::to_string(slots.size()) +
                    " storage buffers, device supports " +
                    std::to_string(limits.maxStorageBuffersPerShaderStage));
            }
            std::vector<wgpu::BindGroupLayoutEntry> layoutEntries(slots.size());
            std::vector<wgpu::BindGroupEntry>       entries(slots.size());
            for (std::size_t i = 0; i < slots.size(); ++i) {
                auto& layout       = layoutEntries[i];
                layout.binding     = static_cast<std::uint32_t>(i);
                layout.visibility  = wgpu::ShaderStage::Compute;
                layout.buffer.type = slots[i].writable_ ? wgpu::BufferBindingType::Storage
                                                        : wgpu::BufferBindingType::ReadOnlyStorage;
                auto& entry        = entries[i];
                entry.binding      = layout.binding;
                entry.buffer       = arrays[slots[i].index_];
                entry.size         = storage[slots[i].index_].Size();
            }

            /*
             * Compile with the same layout used for bind group creation. Propagate
             * shader validation diagnostics before submitting a command buffer.
             */
            const auto program = cache->Get(kernel, dispatch, [&](const Kernel& programKernel) {
                const auto source = Generate(programKernel);
                device.PushErrorScope(wgpu::ErrorFilter::Validation);
                wgpu::BindGroupLayoutDescriptor layout;
                layout.entryCount                          = layoutEntries.size();
                layout.entries                             = layoutEntries.data();
                auto                           groupLayout = device.CreateBindGroupLayout(&layout);
                wgpu::PipelineLayoutDescriptor pipelineLayout;
                pipelineLayout.bindGroupLayoutCount = 1;
                pipelineLayout.bindGroupLayouts     = &groupLayout;
                wgpu::ShaderSourceWGSL code;
                code.code = std::string_view{source};
                wgpu::ShaderModuleCompilationOptions options;
                if (device.HasFeature(wgpu::FeatureName::ShaderModuleCompilationOptions)) {
                    options.strictMath = true;
                    code.nextInChain   = &options;
                }
                wgpu::ShaderModuleDescriptor shader;
                shader.nextInChain = &code;
                wgpu::ComputePipelineDescriptor compute;
                compute.layout             = device.CreatePipelineLayout(&pipelineLayout);
                compute.compute.module     = device.CreateShaderModule(&shader);
                compute.compute.entryPoint = "compute_main";
                auto pipeline              = device.CreateComputePipeline(&compute);
                check();
                return Program{groupLayout, pipeline};
            });

            device.PushErrorScope(wgpu::ErrorFilter::Validation);
            wgpu::BindGroupDescriptor group;
            group.layout     = program.first;
            group.entryCount = entries.size();
            group.entries    = entries.data();
            programs.emplace_back(program.second, device.CreateBindGroup(&group));
            check();
        }
        device.PushErrorScope(wgpu::ErrorFilter::Validation);
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const auto groups = batch[step].kernel_.BlockCount(batch[step].dispatch_.count_);
                auto       pass   = encoder.BeginComputePass();
                pass.SetPipeline(programs[step].first);
                pass.SetBindGroup(0, programs[step].second);
                pass.DispatchWorkgroups(groups);
                pass.End();
            }
        }

        /*
         * Collect only externally visible results after the last writer.
         */
        const auto                size = storage.size();
        std::vector<wgpu::Buffer> readback(size);
        for (std::size_t i = 0; i < size; ++i) {
            if (storage[i].writable_ && !storage[i].memory_) {
                const auto             bytes = storage[i].bytes_.size();
                wgpu::BufferDescriptor stage;
                stage.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
                stage.size  = bytes;
                readback[i] = device.CreateBuffer(&stage);
                encoder.CopyBufferToBuffer(arrays[i], 0, readback[i], 0, bytes);
            }
        }
        const auto commands = encoder.Finish();
        queue.Submit(1, &commands);
        check();
        if (owner) {
            ++owner->traffic_.submissions_;
            owner->traffic_.device_bindings_ += direct;
        }
        if (owner && !needsHostResult) {
            /*
             * Keep completion separate from validation. Future callbacks
             * own their status even when the last user handle is dropped.
             */
            const auto done   = std::make_shared<bool>(false);
            const auto future = queue.OnSubmittedWorkDone(
                kMode, [done](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
                    *done = status == wgpu::QueueWorkDoneStatus::Success;
                });
            owner->pending_.emplace_back([ordinal, done, future](bool block) {
                const auto&           inventory = Adapters();
                const std::lock_guard lock(*inventory.locks_[ordinal]);
                const auto status = inventory.instance_.WaitAny(future, block ? UINT64_MAX : 0);
                if (!block && status == wgpu::WaitStatus::TimedOut) {
                    return false;
                }
                if (status != wgpu::WaitStatus::Success || !*done) {
                    throw std::runtime_error("Dawn resident submission failed");
                }
                return true;
            });
            return;
        }
        if (std::ranges::none_of(storage, &Detail::Storage::writable_)) {
            bool complete = false;
            wait(queue.OnSubmittedWorkDone(
                kMode, [&](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
                    complete = status == wgpu::QueueWorkDoneStatus::Success;
                }));
            if (!complete) {
                throw std::runtime_error("Dawn submission failed");
            }
        }
        for (std::size_t i = 0; i < size; ++i) {
            if (!readback[i]) {
                continue;
            }
            const auto bytes  = storage[i].bytes_.size();
            bool       mapped = false;
            wait(
                readback[i].MapAsync(
                    wgpu::MapMode::Read,
                    0,
                    bytes,
                    kMode,
                    [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
                        mapped = status == wgpu::MapAsyncStatus::Success;
                    }));
            const auto* data = mapped ? readback[i].GetConstMappedRange(0, bytes) : nullptr;
            if (!data) {
                throw std::runtime_error("Dawn readback failed");
            }
            std::memcpy(storage[i].bytes_.data(), data, bytes);
            readback[i].Unmap();
        }
    };
}

/**
 * @brief Execute a generated WebGPU module through native Dawn with synchronous readback.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based WebGPU adapter index.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::length_error For unsupported dispatch sizes.
 * @throws std::runtime_error For device, shader or readback failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::WebGpu
