/**
 * @file execute.cc
 * @brief JIT and execute a one-dimensional CUDA kernel on the requested device.
 */

#include "execute.h"

#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include "nvrtc.h"

#include <limits>
#include <memory>
#include <stdexcept>

#include <cuda.h>

namespace XOS::Parallix::Cuda {

namespace {
/**
 * @brief Preserve CUDA driver diagnostics.
 * @param status Result of a driver call.
 * @throws std::runtime_error On a failed operation.
 */
void Check(CUresult status) {
    if (status != CUDA_SUCCESS) {
        const char* message = nullptr;
        cuGetErrorString(status, &message);
        throw std::runtime_error(message ? message : "CUDA driver failure");
    }
}

/**
 * @brief Own one synchronous dispatch and restore the caller’s CUDA context on all exits.
 */
struct Launch {
    /**
     * @brief Whether the primary context is current on this thread.
     */
    bool pushed_ = false;

    /**
     * @brief Array and metadata allocations in argument order.
     */
    std::vector<CUdeviceptr> allocations_;

    /**
     * @brief Release partially created resources in reverse dependency order.
     */
    ~Launch() {
        if (pushed_) {
            for (auto pointer : allocations_) {
                if (pointer) {
                    cuMemFree(pointer);
                }
            }
            CUcontext previous{};
            cuCtxPopCurrent(&previous);
        }
    }
};
}

/**
 * @brief List available CUDA adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
std::vector<std::string> DeviceNames() {
    Check(cuInit(0));
    int count = 0;
    Check(cuDeviceGetCount(&count));
    std::vector<std::string> names;
    for (int i = 0; i < count; ++i) {
        CUdevice device{};
        char     label[256]{};
        Check(cuDeviceGet(&device, i));
        Check(cuDeviceGetName(label, sizeof(label), device));
        names.emplace_back(label);
    }
    return names;
}

/**
 * @brief Initialize the selected Cuda adapter for repeated submissions.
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
 * @brief Open one device with native persistent array storage.
 * @param ordinal Adapter index.
 * @param resident Array context initialized for this computer.
 * @return Executor sharing the device used for resident transfers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident) {
    Check(cuInit(0));
    int count = 0;
    Check(cuDeviceGetCount(&count));
    if (ordinal >= static_cast<std::uint32_t>(count)) {
        throw std::invalid_argument("Invalid CUDA ordinal");
    }

    /*
     * Retain the primary context for all launches, even across host threads.
     */
    CUdevice  device{};
    CUcontext context{};
    Check(cuDeviceGet(&device, static_cast<int>(ordinal)));
    Check(cuDevicePrimaryCtxRetain(&context, device));
    std::shared_ptr<CUctx_st> owner(
        context, [device](CUcontext) { cuDevicePrimaryCtxRelease(device); });
    /*
     * Each computer owns one ordered stream for dependent launches.
     * Restore the calling thread's context after every host-side access.
     */
    Launch scope;
    Check(cuCtxPushCurrent(owner.get()));
    scope.pushed_ = true;
    CUstream raw  = nullptr;
    Check(cuStreamCreate(&raw, CU_STREAM_DEFAULT));
    auto stream = std::shared_ptr<CUstream_st>(raw, [owner](CUstream queue) {
        if (cuCtxPushCurrent(owner.get()) == CUDA_SUCCESS) {
            (void)cuStreamDestroy(queue);
            CUcontext previous{};
            (void)cuCtxPopCurrent(&previous);
        }
    });

    /*
     * Store the CUDA address as a native integer. Host code never casts
     * a device pointer to a mapped CPU span. Retain the primary context
     * through the last array, including handles outliving the computer.
     */
    const auto allocate = [owner](std::size_t bytes) {
        Launch guard;
        Check(cuCtxPushCurrent(owner.get()));
        guard.pushed_ = true;
        auto buffer   = std::shared_ptr<CUdeviceptr>(new CUdeviceptr{}, [owner](CUdeviceptr* ptr) {
            if (*ptr && cuCtxPushCurrent(owner.get()) == CUDA_SUCCESS) {
                (void)cuMemFree(*ptr);
                CUcontext previous{};
                (void)cuCtxPopCurrent(&previous);
            }
            delete ptr;
        });
        Check(cuMemAlloc(buffer.get(), bytes));
        return buffer;
    };
    resident.allocate_ = [allocate](std::size_t count, std::span<float>&) {
        return allocate(count * sizeof(float));
    };
    resident.write_ = [owner](void* raw, std::span<const float> input) {
        Launch guard;
        Check(cuCtxPushCurrent(owner.get()));
        guard.pushed_ = true;
        Check(cuMemcpyHtoD(*static_cast<CUdeviceptr*>(raw), input.data(), input.size_bytes()));
    };
    resident.read_ = [owner](void* raw, std::span<float> output) {
        Launch guard;
        Check(cuCtxPushCurrent(owner.get()));
        guard.pushed_ = true;
        Check(cuMemcpyDtoH(output.data(), *static_cast<CUdeviceptr*>(raw), output.size_bytes()));
    };
    using Program = std::pair<std::shared_ptr<CUmod_st>, CUfunction>;
    auto cache    = std::make_shared<Detail::ProgramCache<Program>>();
    return [owner, device, cache, allocate, stream](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "CUDA")) {
            return;
        }

        /*
         * Balance the calling thread's context stack even if compilation fails.
         */
        Launch launch;
        Check(cuCtxPushCurrent(owner.get()));
        launch.pushed_ = true;
        /*
         * Finish compilation and synchronous uploads before issuing any kernels.
         * Keep modules alive even if a later step evicts them from the cache.
         */
        const Detail::TransferPlan plan(batch, std::numeric_limits<std::size_t>::max());
        const auto&                storage = plan.storage_;
        /*
         * Retain both native arrays and transient argument blocks until
         * this stream drains. Ordinary host submissions own their copies.
         */
        Detail::ResidentContext* context   = nullptr;
        std::size_t              direct    = 0;
        bool                     needsHost = false;
        for (const auto& slot : storage) {
            if (slot.memory_) {
                context = slot.memory_->owner_.get();
                ++direct;
            } else {
                needsHost |= slot.writable_;
            }
        }
        const bool                         deferred = context && !needsHost;
        const auto                         queue    = context ? stream.get() : nullptr;
        std::vector<std::shared_ptr<void>> retained;
        std::vector<CUdeviceptr>           addresses(storage.size());
        launch.allocations_.resize(storage.size());
        for (std::size_t i = 0; i < storage.size(); ++i) {
            const auto bytes   = storage[i].bytes_;
            auto&      pointer = addresses[i];
            if (storage[i].memory_ || deferred) {
                retained.push_back(
                    storage[i].memory_ ? storage[i].memory_->resource_ : allocate(bytes.size()));
                pointer = *static_cast<CUdeviceptr*>(retained.back().get());
            } else {
                Check(cuMemAlloc(&launch.allocations_[i], bytes.size()));
                pointer = launch.allocations_[i];
            }
            if (storage[i].upload_) {
                Check(cuMemcpyHtoD(pointer, bytes.data(), bytes.size()));
            }
        }
        std::vector<Program> programs;
        for (const auto& item : batch) {
            const auto& kernel   = item.kernel_;
            const auto& dispatch = item.dispatch_;
            const auto  program  = cache->Get(kernel, dispatch, [&](const Kernel& programKernel) {
                int major = 0, minor = 0;
                Check(cuDeviceGetAttribute(
                    &major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, device));
                Check(cuDeviceGetAttribute(
                    &minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, device));
                const auto ptx = CompilePtx(programKernel, major * 10 + minor);
                CUmodule   module{};
                Check(cuModuleLoadData(&module, ptx.c_str()));

                /*
                 * Final eviction may occur on a different thread. Keep the primary
                 * context alive and restore the caller's context after unloading.
                 */
                std::shared_ptr<CUmod_st> retained(module, [owner](CUmodule handle) {
                    if (cuCtxPushCurrent(owner.get()) == CUDA_SUCCESS) {
                        cuModuleUnload(handle);
                        CUcontext previous{};
                        cuCtxPopCurrent(&previous);
                    }
                });
                CUfunction                entry{};
                Check(cuModuleGetFunction(&entry, module, "compute_main"));
                int threads = 0;
                Check(cuFuncGetAttribute(&threads, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK, entry));
                if (static_cast<int>(programKernel.BlockSize()) > threads) {
                    throw std::length_error("CUDA block size exceeds kernel limit");
                }
                return Program{retained, entry};
            });

            programs.push_back(program);
        }

        /*
         * A single ordered stream carries all dependencies. Argument slots
         * reference the same device addresses across every kernel.
         */
        std::vector<std::vector<void*>> arguments;
        for (const auto& slots : plan.bindings_) {
            auto& args = arguments.emplace_back();
            for (const auto& slot : slots) {
                args.push_back(&addresses[slot.index_]);
            }
        }
        /*
         * Register ownership before the first launch. A later launch
         * error cannot release buffers still used by previous steps.
         */
        if (deferred) {
            context->pending_.emplace_back(
                [owner, stream, retained = std::move(retained), programs](bool wait) {
                    Launch guard;
                    Check(cuCtxPushCurrent(owner.get()));
                    guard.pushed_ = true;
                    const auto status =
                        wait ? cuStreamSynchronize(stream.get()) : cuStreamQuery(stream.get());
                    if (!wait && status == CUDA_ERROR_NOT_READY) {
                        return false;
                    }
                    Check(status);
                    return true;
                });
        }
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const auto& program  = programs[step];
                const auto& dispatch = batch[step].dispatch_;
                auto&       args     = arguments[step];
                Check(cuLaunchKernel(
                    program.second,
                    batch[step].kernel_.BlockCount(dispatch.count_),
                    1,
                    1,
                    batch[step].kernel_.BlockSize(),
                    1,
                    1,
                    0,
                    queue,
                    args.data(),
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
        Check(cuStreamSynchronize(queue));
        for (std::size_t i = 0; i < storage.size(); ++i) {
            if (storage[i].writable_ && !storage[i].memory_) {
                const auto bytes = storage[i].bytes_.size();
                Check(cuMemcpyDtoH(storage[i].bytes_.data(), launch.allocations_[i], bytes));
            }
        }
    };
}

/**
 * @brief JIT and execute a one-dimensional CUDA kernel on the requested device.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal CUDA device number, starting at zero.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error For driver or compiler errors.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::Cuda
