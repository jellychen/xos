/**
 * @file execute.cc
 * @brief Build and enqueue resident graph batches through the OpenCL 1.2 C API.
 */

#include "execute.h"

#include "source.h"
#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"

#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>

#if defined(__APPLE__)
#define CL_SILENCE_DEPRECATION
#include <OpenCL/opencl.h>
#else
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#endif

namespace XOS::Parallix::OpenCl {
namespace {

/**
 * @brief Preserve the operation and numeric OpenCL error in diagnostics.
 * @param status Driver return code.
 * @param operation Failing API call or build log.
 * @throws std::runtime_error For any failed driver operation.
 */
void Check(cl_int status, std::string_view operation) {
    if (status != CL_SUCCESS) {
        throw std::runtime_error(
            std::string(operation) + " failed with OpenCL error " + std::to_string(status));
    }
}

/**
 * @brief Adopt a newly created OpenCL object using its matching release operation.
 * @param handle Owned reference or null on failure.
 * @param status Result returned by the creation call.
 * @param release OpenCL reference decrement function.
 * @param operation Diagnostic name of the creation call.
 * @return Shared ownership of one driver reference.
 * @throws std::runtime_error For creation failure.
 */
template <typename Handle, typename Release>
auto Own(Handle handle, cl_int status, Release release, std::string_view operation) {
    Check(status, operation);
    return std::shared_ptr<std::remove_pointer_t<Handle>>(handle, release);
}

/**
 * @brief Read one fixed-size property of an enumerated adapter.
 * @param device Borrowed root device.
 * @param field OpenCL property matching the requested scalar type.
 * @return Property value.
 * @throws std::runtime_error For an unavailable property.
 */
template <typename T>
T Property(cl_device_id device, cl_device_info field) {
    T value{};
    Check(clGetDeviceInfo(device, field, sizeof(T), &value, nullptr), "clGetDeviceInfo");
    return value;
}

/**
 * @brief Enumerate root adapters across all installed platforms in driver order.
 * @return Platform-owned devices with a compiler and sufficient group width.
 * @throws std::runtime_error For discovery failure.
 */
std::vector<cl_device_id> Adapters() {
    cl_uint count = 0;
    Check(clGetPlatformIDs(0, nullptr, &count), "clGetPlatformIDs");
    std::vector<cl_platform_id> platforms(count);
    if (count) {
        Check(clGetPlatformIDs(count, platforms.data(), nullptr), "clGetPlatformIDs");
    }
    std::vector<cl_device_id> result;
    for (auto platform : platforms) {
        /*
         * Platforms without devices are valid when several vendors install
         * loaders. Keep all other platforms visible in this case.
         */
        cl_uint    size   = 0;
        const auto status = clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 0, nullptr, &size);
        if (status == CL_DEVICE_NOT_FOUND || (status == CL_SUCCESS && !size)) {
            continue;
        }
        Check(status, "clGetDeviceIDs");
        std::vector<cl_device_id> devices(size);
        Check(
            clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, size, devices.data(), nullptr),
            "clGetDeviceIDs");
        for (auto device : devices) {
            if (Property<cl_bool>(device, CL_DEVICE_AVAILABLE) &&
                Property<cl_bool>(device, CL_DEVICE_COMPILER_AVAILABLE) &&
                Property<std::size_t>(device, CL_DEVICE_MAX_WORK_GROUP_SIZE) >= kGroupSize) {
                result.push_back(device);
            }
        }
    }
    return result;
}

/**
 * @brief Retain immutable programs in the device cache.
 */
using Program = std::shared_ptr<std::remove_pointer_t<cl_program>>;

/**
 * @brief Compile one specialization for the selected device and preserve its build log.
 * @param context Context owning the executable.
 * @param device Only adapter associated with this context.
 * @param kernel Validated graph after tail and view lowering.
 * @return Shared program usable from independent per-submission kernels.
 * @throws std::invalid_argument For unsupported nodes.
 * @throws std::runtime_error For compilation or API errors.
 */
Program Compile(cl_context context, cl_device_id device, const Kernel& kernel) {
    const auto  source  = Generate(kernel);
    const char* text    = source.c_str();
    cl_int      status  = CL_SUCCESS;
    auto        raw     = clCreateProgramWithSource(context, 1, &text, nullptr, &status);
    auto        program = Own(raw, status, clReleaseProgram, "clCreateProgramWithSource");

    /*
     * Request correctly rounded single precision when the compiler supports
     * that option. FP_CONTRACT is disabled separately in the kernel source.
     */
    const auto  flags   = Property<cl_device_fp_config>(device, CL_DEVICE_SINGLE_FP_CONFIG);
    const char* options = flags & CL_FP_CORRECTLY_ROUNDED_DIVIDE_SQRT
                              ? "-cl-std=CL1.2 -cl-fp32-correctly-rounded-divide-sqrt"
                              : "-cl-std=CL1.2";
    status              = clBuildProgram(raw, 1, &device, options, nullptr, nullptr);
    if (status != CL_SUCCESS) {
        std::size_t size = 0;
        Check(
            clGetProgramBuildInfo(raw, device, CL_PROGRAM_BUILD_LOG, 0, nullptr, &size),
            "clGetProgramBuildInfo");
        std::string log(size, '\0');
        if (size) {
            Check(
                clGetProgramBuildInfo(raw, device, CL_PROGRAM_BUILD_LOG, size, log.data(), nullptr),
                "clGetProgramBuildInfo");
        }
        throw std::runtime_error("clBuildProgram failed (" + std::to_string(status) + ") " + log);
    }
    return program;
}

}

/**
 * @brief Discover names through the same ordered device list used by Create.
 * @return Owned OpenCL adapter labels.
 * @throws std::runtime_error On driver errors.
 */
std::vector<std::string> DeviceNames() {
    std::vector<std::string> result;
    for (auto device : Adapters()) {
        std::size_t size = 0;
        Check(clGetDeviceInfo(device, CL_DEVICE_NAME, 0, nullptr, &size), "clGetDeviceInfo");
        std::string name(size, '\0');
        Check(
            clGetDeviceInfo(device, CL_DEVICE_NAME, size, name.data(), nullptr), "clGetDeviceInfo");
        result.emplace_back(name.c_str());
    }
    return result;
}

/**
 * @brief Bind a device context and an immutable program cache to the computer.
 * @param ordinal Zero-based index across all enumerated platforms.
 * @return Synchronous executor with independent queues and arguments for concurrent calls.
 * @throws std::invalid_argument If the ordinal does not select an adapter.
 * @throws std::runtime_error For driver errors.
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
    const auto devices = Adapters();
    if (ordinal >= devices.size()) {
        throw std::invalid_argument("Invalid OpenCL ordinal");
    }
    const auto                  device       = devices[ordinal];
    const auto                  platform     = Property<cl_platform_id>(device, CL_DEVICE_PLATFORM);
    const cl_context_properties properties[] = {
        CL_CONTEXT_PLATFORM, reinterpret_cast<cl_context_properties>(platform), 0};
    cl_int     result  = CL_SUCCESS;
    auto       raw     = clCreateContext(properties, 1, &device, nullptr, nullptr, &result);
    auto       context = Own(raw, result, clReleaseContext, "clCreateContext");
    const auto limit   = Property<cl_ulong>(device, CL_DEVICE_MAX_MEM_ALLOC_SIZE);
    auto       cache   = std::make_shared<Detail::ProgramCache<Program>>();
    /*
     * Device-only allocations share one in-order queue with their explicit
     * transfers. Ordinary borrowed-array calls keep their independent queues.
     */
    auto rawQueue      = clCreateCommandQueue(context.get(), device, 0, &result);
    auto ordered       = Own(rawQueue, result, clReleaseCommandQueue, "clCreateCommandQueue");
    resident.allocate_ = [context, limit](std::size_t count, std::span<float>&) {
        if (count > limit / sizeof(float)) {
            throw std::invalid_argument("Resident array exceeds OpenCL storage limit");
        }
        cl_int status = CL_SUCCESS;
        auto   raw    = clCreateBuffer(
            context.get(), CL_MEM_READ_WRITE, count * sizeof(float), nullptr, &status);
        return Own(raw, status, clReleaseMemObject, "clCreateBuffer");
    };
    resident.write_ = [ordered](void* raw, std::span<const float> values) {
        Check(
            clEnqueueWriteBuffer(
                ordered.get(),
                static_cast<cl_mem>(raw),
                CL_TRUE,
                0,
                values.size_bytes(),
                values.data(),
                0,
                nullptr,
                nullptr),
            "clEnqueueWriteBuffer");
    };
    resident.read_ = [ordered](void* raw, std::span<float> values) {
        Check(
            clEnqueueReadBuffer(
                ordered.get(),
                static_cast<cl_mem>(raw),
                CL_TRUE,
                0,
                values.size_bytes(),
                values.data(),
                0,
                nullptr,
                nullptr),
            "clEnqueueReadBuffer");
    };
    return [device, context, cache, limit, ordered](
               std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
        if (!Detail::HasWork(batch, "OpenCL") || !repeats) {
            return;
        }

        /*
         * A cl_kernel stores mutable argument slots. Allocate one per step
         * even when two graph nodes share one cached executable.
         */
        const Detail::TransferPlan                                     plan(batch, limit);
        cl_int                                                         status = CL_SUCCESS;
        std::vector<std::shared_ptr<std::remove_pointer_t<cl_kernel>>> entries;
        for (const auto& item : batch) {
            const auto program = cache->Get(item.kernel_, item.dispatch_, [&](const Kernel& graph) {
                return Compile(context.get(), device, graph);
            });
            auto       entry   = clCreateKernel(program.get(), "compute_main", &status);
            entries.push_back(Own(entry, status, clReleaseKernel, "clCreateKernel"));
            std::size_t maxThreads = 0;
            Check(
                clGetKernelWorkGroupInfo(
                    entry,
                    device,
                    CL_KERNEL_WORK_GROUP_SIZE,
                    sizeof(maxThreads),
                    &maxThreads,
                    nullptr),
                "clGetKernelWorkGroupInfo");
            if (item.kernel_.BlockSize() > maxThreads) {
                throw std::length_error("OpenCL block width exceeds kernel limit");
            }
        }

        /*
         * Preserve every shared range across iterations. Scratch data may
         * still be written by a kernel even without host-visible readback.
         */
        std::vector<std::shared_ptr<std::remove_pointer_t<cl_mem>>> buffers;
        Detail::ResidentContext*                                    owner           = nullptr;
        std::size_t                                                 direct          = 0;
        bool                                                        needsHostResult = false;
        for (const auto& range : plan.storage_) {
            if (range.memory_) {
                owner = range.memory_->owner_.get();
                buffers.push_back(
                    std::static_pointer_cast<std::remove_pointer_t<cl_mem>>(
                        range.memory_->resource_));
                ++direct;
                continue;
            }
            needsHostResult |= range.writable_;
            const cl_mem_flags flags =
                CL_MEM_READ_WRITE | (range.upload_ ? CL_MEM_COPY_HOST_PTR : 0);
            auto memory = clCreateBuffer(
                context.get(),
                flags,
                range.bytes_.size(),
                range.upload_ ? range.bytes_.data() : nullptr,
                &status);
            buffers.push_back(Own(memory, status, clReleaseMemObject, "clCreateBuffer"));
        }
        for (std::size_t step = 0; step < batch.size(); ++step) {
            cl_uint index = 0;
            for (const auto& slot : plan.bindings_[step]) {
                const auto pointer = buffers[slot.index_].get();
                Check(
                    clSetKernelArg(entries[step].get(), index++, sizeof(pointer), &pointer),
                    "clSetKernelArg");
            }
        }

        /*
         * In-order execution carries all dependencies without host barriers.
         * Drain outstanding downloads before releasing borrowed host spans,
         * including when enqueueing a later download fails.
         */
        bool       completed = false;
        const auto drain     = [&completed](cl_command_queue queue) {
            if (!completed) {
                clFinish(queue);
            }
            clReleaseCommandQueue(queue);
        };
        auto commands = ordered.get();
        if (owner) {
            status = clRetainCommandQueue(commands);
        } else {
            commands = clCreateCommandQueue(context.get(), device, 0, &status);
        }
        auto queue = Own(commands, status, drain, "clCreateCommandQueue");

        /*
         * The final event covers every step on this ordered queue. Keep
         * its reference until the owning computer retires this submission.
         */
        const bool deferred = owner && !needsHostResult;
        cl_event   last     = nullptr;
        for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
            for (std::size_t step = 0; step < batch.size(); ++step) {
                const std::size_t local  = batch[step].kernel_.BlockSize();
                const std::size_t length = batch[step].dispatch_.count_;
                if (length > std::numeric_limits<std::size_t>::max() - (local - 1)) {
                    throw std::length_error("OpenCL padded dispatch exceeds size_t");
                }
                const std::size_t global = (length + local - 1) / local * local;
                Check(
                    clEnqueueNDRangeKernel(
                        queue.get(),
                        entries[step].get(),
                        1,
                        nullptr,
                        &global,
                        &local,
                        0,
                        nullptr,
                        deferred && iteration + 1 == repeats && step + 1 == batch.size() ? &last
                                                                                         : nullptr),
                    "clEnqueueNDRangeKernel");
            }
        }
        if (owner) {
            ++owner->traffic_.submissions_;
            owner->traffic_.device_bindings_ += direct;
        }
        if (deferred) {
            auto event = Own(last, CL_SUCCESS, clReleaseEvent, "OpenCL completion");
            Check(clFlush(queue.get()), "clFlush");
            owner->pending_.emplace_back([event](bool wait) {
                const auto raw = event.get();
                if (wait) {
                    Check(clWaitForEvents(1, &raw), "clWaitForEvents");
                }
                cl_int state = 0;
                Check(
                    clGetEventInfo(
                        raw, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof(state), &state, nullptr),
                    "clGetEventInfo");
                if (state < 0) {
                    Check(state, "OpenCL submission");
                }
                return state == CL_COMPLETE;
            });
            completed = true;
            return;
        }
        for (std::size_t i = 0; i < buffers.size(); ++i) {
            const auto& range = plan.storage_[i];
            if (range.writable_ && !range.memory_) {
                Check(
                    clEnqueueReadBuffer(
                        queue.get(),
                        buffers[i].get(),
                        CL_FALSE,
                        0,
                        range.bytes_.size(),
                        range.bytes_.data(),
                        0,
                        nullptr,
                        nullptr),
                    "clEnqueueReadBuffer");
            }
        }
        Check(clFinish(queue.get()), "clFinish");
        completed = true;
    };
}

/**
 * @brief Submit one validated program to the selected OpenCL device.
 * @param kernel Borrowed program.
 * @param dispatch Bindings borrowed until completion.
 * @param ordinal Backend-local device index.
 * @throws std::invalid_argument For an invalid adapter or arguments.
 * @throws std::runtime_error For build or execution errors.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::OpenCl
