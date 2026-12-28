/**
 * @file execute.cc
 * @brief Compile and submit graph batches to an explicitly selected AMD HIP adapter.
 */

#include "execute.h"

#include "compile.h"
#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>

#include <hip/hip_runtime_api.h>

namespace XOS::Parallix::Hip {
namespace {

/**
 * @brief Convert HIP runtime errors to execution failures.
 * @param status Result from the driver.
 * @throws std::runtime_error For a failed HIP operation.
 */
void Check(hipError_t status) {
    if (status != hipSuccess) {
        throw std::runtime_error(std::string("HIP ") + hipGetErrorString(status));
    }
}

/**
 * @brief Restore the caller's device after a synchronous submission, including on failure.
 */
struct Launch {
    /**
     * @brief Device current on entry to the calling thread.
     */
    int previous_ = 0;

    /**
     * @brief Stream carrying copies and kernels in graph order.
     */
    hipStream_t stream_ = nullptr;

    /**
     * @brief One device allocation per distinct host range.
     */
    std::vector<void*> allocations_;

    /**
     * @brief Select a device without creating resources until selection succeeds.
     * @param ordinal Validated HIP adapter number.
     * @throws std::runtime_error On device selection failure.
     */
    explicit Launch(int ordinal) {
        Check(hipGetDevice(&previous_));
        Check(hipSetDevice(ordinal));
    }

    /**
     * @brief Finish outstanding transfers before releasing borrowed host pointers.
     */
    ~Launch() {
        if (stream_) {
            (void)hipStreamSynchronize(stream_);
            (void)hipStreamDestroy(stream_);
        }
        for (auto allocation : allocations_) {
            if (allocation) {
                (void)hipFree(allocation);
            }
        }
        (void)hipSetDevice(previous_);
    }

    /**
     * @brief Keep unique ownership of the calling thread's device scope.
     */
    Launch(const Launch&) = delete;
    /**
     * @brief Prevent replacing an active stream and its allocations.
     * @return Assignment is disabled.
     */
    Launch& operator=(const Launch&) = delete;
};

/**
 * @brief Keep a module alive for the entire lifetime of its executable entry.
 */
using Program = std::pair<std::shared_ptr<std::remove_pointer_t<hipModule_t>>, hipFunction_t>;

/**
 * @brief Create an immutable entry in the current adapter's program cache.
 * @param graph Specialization with physical view and collective addressing.
 * @param device Adapter owning the module, also used on final eviction.
 * @param architecture Driver-reported target identifier.
 * @return Retained module and its unmangled entry.
 * @throws std::invalid_argument For an unsupported graph.
 * @throws std::runtime_error On compilation or loading failure.
 */
Program Load(const Kernel& graph, int device, std::string_view architecture) {
    const auto  binary = Compile(graph, architecture);
    hipModule_t raw    = nullptr;
    Check(hipModuleLoadData(&raw, binary.data()));

    /*
     * The last computer copy may be released on another thread. Unload
     * only in the module's own device context, then restore the caller.
     */
    const auto release = [device](hipModule_t module) {
        int previous = 0;
        if (hipGetDevice(&previous) == hipSuccess && hipSetDevice(device) == hipSuccess) {
            (void)hipModuleUnload(module);
            (void)hipSetDevice(previous);
        }
    };
    Program result{std::shared_ptr<std::remove_pointer_t<hipModule_t>>(raw, release), nullptr};
    Check(hipModuleGetFunction(&result.second, raw, "compute_main"));
    return result;
}

}

/**
 * @brief List AMD adapters in HIP ordinal order.
 * @return Owned names and GPU architectures.
 * @throws std::runtime_error On driver failure.
 */
std::vector<std::string> DeviceNames() {
    int count = 0;
    Check(hipGetDeviceCount(&count));
    std::vector<std::string> names;
    for (int ordinal = 0; ordinal < count; ++ordinal) {
        hipDeviceProp_t info{};
        Check(hipGetDeviceProperties(&info, ordinal));
        names.emplace_back(std::string(info.name) + " (" + info.gcnArchName + ")");
    }
    return names;
}

/**
 * @brief Bind one AMD architecture and program cache to the selected device.
 * @param ordinal Zero-based HIP adapter number.
 * @return Synchronous executor using independent streams for concurrent submissions.
 * @throws std::invalid_argument If the ordinal is invalid.
 * @throws std::runtime_error On runtime failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext resident;
    return Open(ordinal, resident);
}

/**
 * @brief Open one device with native persistent array storage.
 * @param ordinal Adapter index.
 * @param resident Array context initialized for this computer.
 * @return Executor sharing the device used for resident transfers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident) {
    int count = 0;
    Check(hipGetDeviceCount(&count));
    if (ordinal >= static_cast<std::uint32_t>(count)) {
        throw std::invalid_argument("Invalid HIP ordinal");
    }
    const auto      device = static_cast<int>(ordinal);
    hipDeviceProp_t info{};
    Check(hipGetDeviceProperties(&info, device));
    const std::string architecture(info.gcnArchName);
    auto              cache = std::make_shared<Detail::ProgramCache<Program>>();
    /*
     * Keep one ordered stream for native submissions. Host-only calls
     * still create a private stream with a synchronous lifetime.
     */
    Launch      scope(device);
    hipStream_t raw = nullptr;
    Check(hipStreamCreateWithFlags(&raw, hipStreamDefault));
    auto stream =
        std::shared_ptr<std::remove_pointer_t<hipStream_t>>(raw, [device](hipStream_t queue) {
            int previous = 0;
            if (hipGetDevice(&previous) == hipSuccess && hipSetDevice(device) == hipSuccess) {
                (void)hipStreamDestroy(queue);
                (void)hipSetDevice(previous);
            }
        });
    const auto allocate = [device](std::size_t bytes) {
        Launch guard(device);
        void*  pointer = nullptr;
        Check(hipMalloc(&pointer, bytes));
        return std::shared_ptr<void>(pointer, [device](void* storage) {
            int previous = 0;
            if (hipGetDevice(&previous) == hipSuccess && hipSetDevice(device) == hipSuccess) {
                (void)hipFree(storage);
                (void)hipSetDevice(previous);
            }
        });
    };
    resident.allocate_ = [allocate](std::size_t count, std::span<float>&) {
        return allocate(count * sizeof(float));
    };
    resident.write_ = [device](void* pointer, std::span<const float> input) {
        Launch guard(device);
        Check(hipMemcpy(pointer, input.data(), input.size_bytes(), hipMemcpyHostToDevice));
    };
    resident.read_ = [device](void* pointer, std::span<float> output) {
        Launch guard(device);
        Check(hipMemcpy(output.data(), pointer, output.size_bytes(), hipMemcpyDeviceToHost));
    };
    return [device, architecture, cache, stream, allocate](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "HIP") || !repeats) {
            return;
        }

        /*
         * Retain every module until after the launch guard drains the stream.
         * Refuse a padded extent that would reach HIP's 2^32 work-item limit.
         */
        const Detail::TransferPlan plan(batch, std::numeric_limits<std::size_t>::max());
        std::vector<Program>       programs;
        Launch                     launch(device);
        for (const auto& item : batch) {
            if (std::uint64_t(item.kernel_.BlockCount(item.dispatch_.count_)) *
                    item.kernel_.BlockSize() >
                std::numeric_limits<std::uint32_t>::max()) {
                throw std::length_error("HIP padded dispatch exceeds 32-bit addressing");
            }
            programs.push_back(cache->Get(item.kernel_, item.dispatch_, [&](const Kernel& graph) {
                return Load(graph, device, architecture);
            }));
        }

        /*
         * Complete all allocations before enqueuing transfers. Arguments
         * refer to stable pointer slots shared by all steps and iterations.
         */
        Detail::ResidentContext* context   = nullptr;
        std::size_t              direct    = 0;
        bool                     needsHost = false;
        for (const auto& slot : plan.storage_) {
            if (slot.memory_) {
                context = slot.memory_->owner_.get();
                ++direct;
            } else {
                needsHost |= slot.writable_;
            }
        }
        const bool deferred = context && !needsHost;
        if (context && needsHost) {
            /*
             * A diagnostic launch needs its own synchronous staging stream.
             * Finish the producer stream before consuming resident operands.
             */
            Check(hipStreamSynchronize(stream.get()));
        }
        if (!deferred) {
            Check(hipStreamCreateWithFlags(&launch.stream_, hipStreamNonBlocking));
        }
        const auto                         queue = deferred ? stream.get() : launch.stream_;
        std::vector<std::shared_ptr<void>> retained;
        std::vector<void*>                 addresses(plan.storage_.size());
        launch.allocations_.resize(plan.storage_.size());
        for (std::size_t i = 0; i < plan.storage_.size(); ++i) {
            const auto& range = plan.storage_[i];
            if (range.memory_ || deferred) {
                retained.push_back(
                    range.memory_ ? range.memory_->resource_ : allocate(range.Size()));
                addresses[i] = retained.back().get();
            } else {
                Check(hipMalloc(&launch.allocations_[i], range.Size()));
                addresses[i] = launch.allocations_[i];
            }
        }
        std::vector<std::vector<void*>> arguments;
        for (const auto& slots : plan.bindings_) {
            auto& args = arguments.emplace_back();
            for (const auto& slot : slots) {
                args.push_back(&addresses[slot.index_]);
            }
        }
        for (std::size_t i = 0; i < plan.storage_.size(); ++i) {
            const auto& range = plan.storage_[i];
            if (range.upload_ && deferred) {
                /*
                 * Packed parameters are borrowed only until submission returns.
                 */
                Check(hipMemcpy(
                    addresses[i], range.bytes_.data(), range.Size(), hipMemcpyHostToDevice));
            } else if (range.upload_) {
                Check(hipMemcpyAsync(
                    launch.allocations_[i],
                    range.bytes_.data(),
                    range.bytes_.size(),
                    hipMemcpyHostToDevice,
                    launch.stream_));
            }
        }
        /*
         * Preserve program and allocation ownership until the native queue
         * has consumed every submitted reference, even on a partial launch.
         */
        if (deferred) {
            context->pending_.emplace_back(
                [device, stream, retained = std::move(retained), programs](bool wait) {
                    Launch     guard(device);
                    const auto status =
                        wait ? hipStreamSynchronize(stream.get()) : hipStreamQuery(stream.get());
                    if (!wait && status == hipErrorNotReady) {
                        return false;
                    }
                    Check(status);
                    return true;
                });
        }
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const auto groups = batch[step].kernel_.BlockCount(batch[step].dispatch_.count_);
                Check(hipModuleLaunchKernel(
                    programs[step].second,
                    groups,
                    1,
                    1,
                    batch[step].kernel_.BlockSize(),
                    1,
                    1,
                    0,
                    queue,
                    arguments[step].data(),
                    nullptr));
            }
        }
        if (context) {
            ++context->traffic_.submissions_;
            context->traffic_.device_bindings_ += direct;
        }
        if (deferred) {
            return;
        }
        for (std::size_t i = 0; i < plan.storage_.size(); ++i) {
            const auto& range = plan.storage_[i];
            if (range.writable_ && !range.memory_) {
                Check(hipMemcpyAsync(
                    range.bytes_.data(),
                    launch.allocations_[i],
                    range.bytes_.size(),
                    hipMemcpyDeviceToHost,
                    launch.stream_));
            }
        }
        Check(hipStreamSynchronize(launch.stream_));
        Check(hipStreamDestroy(launch.stream_));
        launch.stream_ = nullptr;
    };
}

/**
 * @brief Submit one graph and wait for host-visible outputs.
 * @param kernel Frozen program.
 * @param dispatch Borrowed host bindings.
 * @param ordinal Selected HIP device.
 * @throws std::invalid_argument For a bad adapter, program or dispatch.
 * @throws std::runtime_error For HIPRTC or runtime errors.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::Hip
