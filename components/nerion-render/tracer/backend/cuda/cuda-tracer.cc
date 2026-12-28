/**
 * @file cuda-tracer.cc
 * @brief Execute software BVH queries through a CUDA device kernel.
 */

#include "cuda-nvrtc.h"
#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include "../../trace-scene-update.h"
#include <cuda/shader/trace-sources.h>

#include <cuda.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Driver functions are loaded only when CUDA is selected, so hosts can run without a driver.
 */
#define NXR_RENDER_CUDA_DRIVER_FUNCTIONS(Apply)                                          \
    Apply(cuInit) Apply(cuDeviceGetCount) Apply(cuDeviceGet) Apply(cuDeviceGetAttribute) \
        Apply(cuDeviceGetName) Apply(cuDeviceGetUuid) Apply(cuDeviceTotalMem)            \
            Apply(cuDevicePrimaryCtxRetain) Apply(cuDevicePrimaryCtxRelease)             \
                Apply(cuCtxPushCurrent) Apply(cuCtxPopCurrent) Apply(cuModuleLoadData)   \
                    Apply(cuModuleGetFunction) Apply(cuModuleUnload) Apply(cuMemAlloc)   \
                        Apply(cuMemFree) Apply(cuMemcpyHtoD) Apply(cuMemcpyDtoH)         \
                            Apply(cuLaunchKernel) Apply(cuStreamSynchronize)

/**
 * @brief Report a CUDA driver status as a recoverable backend error.
 * @param status CUDA driver operation result.
 * @param operation Name of the failing call.
 * @throws std::runtime_error If the driver reports a failure.
 */
void RequireCuda(CUresult status, const char* operation) {
    if (status != CUDA_SUCCESS) {
        auto code = TraceError::DEVICE_FAILURE;
        switch (status) {
        case CUDA_ERROR_OUT_OF_MEMORY:          code = TraceError::OUT_OF_MEMORY; break;
        case CUDA_ERROR_DEVICE_UNAVAILABLE:     code = TraceError::DEVICE_UNAVAILABLE; break;
        case CUDA_ERROR_CONTEXT_IS_DESTROYED:
        case CUDA_ERROR_LAUNCH_TIMEOUT:         code = TraceError::DEVICE_LOST; break;
        case CUDA_ERROR_NO_DEVICE:
        case CUDA_ERROR_SYSTEM_DRIVER_MISMATCH: code = TraceError::BACKEND_UNAVAILABLE; break;
        default:                                break;
        }
        throw TraceException{
            code,
            std::string{operation} + " failed with CUDA status " +
                std::to_string(static_cast<int>(status))};
    }
}

/**
 * @brief Throw an adapter error with the NVRTC diagnostic.
 * @param status CUDA runtime compilation result.
 * @param operation Name of the failing call.
 * @throws std::runtime_error If compilation infrastructure reports a failure.
 */
void RequireNvrtc(nvrtcResult status, const char* operation) {
    if (status != NVRTC_SUCCESS) {
        const auto code = status == NVRTC_ERROR_OUT_OF_MEMORY ? TraceError::OUT_OF_MEMORY
                                                              : TraceError::DEVICE_FAILURE;
        throw TraceException{
            code, std::string{operation} + ": " + GetCudaNvrtcApi().error_string_(status)};
    }
}

/**
 * @brief Read the installed compiler's supported compute targets once.
 * @return Sorted, nonempty list of supported CUDA architectures.
 */
const std::vector<int>& CudaArchitectures() {
    static const auto architectures = [] {
        const auto& nvrtc = GetCudaNvrtcApi();
        int         count{};
        RequireNvrtc(nvrtc.architecture_count_(&count), "nvrtcGetNumSupportedArchs");
        if (count <= 0) {
            throw TraceException{TraceError::BACKEND_UNAVAILABLE, "NVRTC returned no targets"};
        }
        std::vector<int> result(count);
        RequireNvrtc(nvrtc.architectures_(result.data()), "nvrtcGetSupportedArchs");
        std::ranges::sort(result);
        return result;
    }();
    return architectures;
}

/**
 * @brief Compile and retain native code for known GPUs, or portable PTX for newer GPUs.
 * @param capability Device compute capability encoded as major * 10 + minor.
 * @param path Whether to include the device path kernel.
 * @return Cached executable CUDA module bytes.
 */
const std::string& CompileCudaTrace(int capability, bool path) {
    const auto& architectures = CudaArchitectures();
    const auto  upper         = std::ranges::upper_bound(architectures, capability);
    if (upper == architectures.begin()) {
        throw TraceException{
            TraceError::DEVICE_UNAVAILABLE,
            "The configured CUDA compiler does not support this GPU"};
    }
    const auto        target = *std::prev(upper);
    const auto&       nvrtc  = GetCudaNvrtcApi();
    const bool        cubin  = target == capability && nvrtc.cubin_size_ && nvrtc.cubin_;
    static std::mutex mutex;
    static std::map<std::tuple<int, bool, bool>, std::string> programs;
    const auto                                                key = std::tuple{target, cubin, path};
    const std::scoped_lock                                    lock{mutex};
    if (const auto cached = programs.find(key); cached != programs.end()) {
        return cached->second;
    }
    const auto architecture =
        std::string{cubin ? "--gpu-architecture=sm_" : "--gpu-architecture=compute_"} +
        std::to_string(target);
    const char* options[]{architecture.c_str(), "--fmad=false", "--std=c++11"};
    std::string source{kCudaTraceSource};
    if (path) {
        source.append(kCudaPathSource);
    }
    nvrtcProgram program{};
    RequireNvrtc(
        nvrtc.create_(&program, source.c_str(), "nerion-trace.cu", 0, nullptr, nullptr),
        "nvrtcCreateProgram");
    const auto release = [&](nvrtcProgram* handle) { (void)nvrtc.destroy_(handle); };
    const std::unique_ptr<nvrtcProgram, decltype(release)> cleanup{&program, release};
    const auto status = nvrtc.compile_(program, static_cast<int>(std::size(options)), options);
    if (status != NVRTC_SUCCESS) {
        std::size_t bytes{};
        (void)nvrtc.log_size_(program, &bytes);
        std::string log(bytes, '\0');
        if (bytes) {
            (void)nvrtc.log_(program, log.data());
            log.resize(bytes - 1);
        }
        const auto code = status == NVRTC_ERROR_OUT_OF_MEMORY ? TraceError::OUT_OF_MEMORY
                                                              : TraceError::DEVICE_FAILURE;
        throw TraceException{code, "CUDA trace shader compilation failed: " + log};
    }
    std::size_t bytes{};
    const auto  getSize  = cubin ? nvrtc.cubin_size_ : nvrtc.ptx_size_;
    const auto  getBytes = cubin ? nvrtc.cubin_ : nvrtc.ptx_;
    RequireNvrtc(getSize(program, &bytes), "Get CUDA module size");
    if (bytes == 0) {
        throw TraceException{TraceError::DEVICE_FAILURE, "NVRTC returned an empty CUDA module"};
    }
    std::string module(bytes, '\0');
    RequireNvrtc(getBytes(program, module.data()), "Read CUDA module");
    return programs.emplace(key, std::move(module)).first->second;
}

/**
 * @brief Restore the caller's CUDA context after each operation, including failed uploads.
 * @details The retained primary context belongs to the device. Its thread-local stack
 * entry must end before another renderer copy can borrow the same idle worker.
 */
struct CudaContextBinding final {
    /**
     * @brief Bind the retained primary context to this thread for a single operation.
     * @param context Device context retained for the worker lifetime.
     * @param push Runtime entry point for pushing a context on the current thread.
     * @param pop Runtime entry point for restoring the previous binding.
     * @throws TraceException If the driver cannot make this context current.
     */
    CudaContextBinding(
        CUcontext                     context,
        decltype(&::cuCtxPushCurrent) push,
        decltype(&::cuCtxPopCurrent)  pop)
        : pop_(pop) {
        RequireCuda(push(context), "cuCtxPushCurrent");
    }

    /**
     * @brief Leave the calling thread with its previous primary or application context.
     */
    ~CudaContextBinding() {
        CUcontext previous{};
        (void)pop_(&previous);
    }

    /**
     * @brief Keep the thread-local stack entry owned by its original binding.
     */
    CudaContextBinding(const CudaContextBinding&) = delete;

    /**
     * @brief Disallow replacing the pop operation for a live binding.
     */
    CudaContextBinding& operator=(const CudaContextBinding&) = delete;

private:

    /**
     * @brief Versioned driver entry point valid while the owner is alive.
     */
    decltype(&::cuCtxPopCurrent) pop_;
};

/**
 * @brief Retain a primary CUDA context and reusable GPU storage across compatible frames.
 */
class CudaTraceDevice final {
public:

    /**
     * @brief Release context-bound resources even when the cache owner changed threads.
     */
    ~CudaTraceDevice() {
        if (context_ && cuCtxPushCurrent_(context_) == CUDA_SUCCESS) {
            for (const auto buffer : {rays_, hits_, primitives_, nodes_, path_data_}) {
                if (buffer) {
                    (void)cuMemFree_(buffer);
                }
            }
            if (module_) {
                (void)cuModuleUnload_(module_);
            }
            CUcontext previous{};
            (void)cuCtxPopCurrent_(&previous);
        }
        if (context_) {
            (void)cuDevicePrimaryCtxRelease_(device_);
        }
        if (driver_) {
#ifdef _WIN32
            FreeLibrary(driver_);
#else
            dlclose(driver_);
#endif
        }
    }

    /**
     * @brief Choose a GPU and upload static geometry buffers.
     * @param primitives Source triangles.
     * @param nodes Source software BVH.
     * @param index Runtime CUDA device ordinal.
     * @param pathScene Optional packed inputs for the GPU integrator.
     */
    void Initialize(
        std::span<const TracePrimitive> primitives,
        std::span<const TraceNode>      nodes,
        unsigned                        index,
        const TraceDeviceScene*         pathScene = nullptr) {
        LoadDriver();
        RequireCuda(cuInit_(0), "cuInit");
        RequireCuda(cuDeviceGet_(&device_, static_cast<int>(index)), "cuDeviceGet");
        if (primitives.empty() && !pathScene) {
            return;
        }
        RequireCuda(cuDevicePrimaryCtxRetain_(&context_, device_), "cuDevicePrimaryCtxRetain");
        const CudaContextBinding binding{context_, cuCtxPushCurrent_, cuCtxPopCurrent_};
        int                      major{}, minor{};
        RequireCuda(
            cuDeviceGetAttribute_(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, device_),
            "cuDeviceGetAttribute");
        RequireCuda(
            cuDeviceGetAttribute_(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, device_),
            "cuDeviceGetAttribute");
        const auto& code = CompileCudaTrace(major * 10 + minor, pathScene != nullptr);
        RequireCuda(cuModuleLoadData_(&module_, code.data()), "cuModuleLoadData");
        RequireCuda(
            cuModuleGetFunction_(&kernel_, module_, pathScene ? "IntegratePaths" : "TraceRays"),
            "cuModuleGetFunction");
        if (occupancy_) {
            int grid{}, block{};
            if (occupancy_(&grid, &block, kernel_, nullptr, 0, 256) == CUDA_SUCCESS && block > 0 &&
                block <= 256) {
                block_size_ = static_cast<unsigned>(block);
            }
        }
        Upload(primitives_, std::as_bytes(primitives));
        Upload(nodes_, std::as_bytes(nodes));
        if (pathScene) {
            std::vector<std::byte> storage(PackTraceDeviceStorage(*pathScene));
            PackTraceDeviceStorage(*pathScene, storage);
            Upload(path_data_, storage);
        }
        node_count_ = static_cast<unsigned>(nodes.size());
    }

    /**
     * @brief Enumerate the CUDA driver and read device properties without creating contexts.
     * @return CUDA-compatible devices with their driver ordinals.
     */
    std::vector<TraceDeviceInfo> List() {
        LoadDriver();
        RequireCuda(cuInit_(0), "cuInit");
        int count{};
        RequireCuda(cuDeviceGetCount_(&count), "cuDeviceGetCount");
        if (count <= 0) {
            return {};
        }
        const auto                   minimumArchitecture = CudaArchitectures().front();
        std::vector<TraceDeviceInfo> devices;
        for (int index = 0; index < count; ++index) {
            CUdevice    device{};
            char        name[256]{};
            int         integrated{}, major{}, minor{};
            std::size_t bytes{};
            if (cuDeviceGet_(&device, index) != CUDA_SUCCESS ||
                cuDeviceGetAttribute_(
                    &major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, device) != CUDA_SUCCESS ||
                cuDeviceGetAttribute_(
                    &minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, device) != CUDA_SUCCESS ||
                major * 10 + minor < minimumArchitecture) {
                continue;
            }
            const auto type =
                cuDeviceGetAttribute_(&integrated, CU_DEVICE_ATTRIBUTE_INTEGRATED, device) ==
                        CUDA_SUCCESS
                    ? (integrated ? TraceDeviceType::INTEGRATED_GPU : TraceDeviceType::DISCRETE_GPU)
                    : TraceDeviceType::UNKNOWN;
            (void)cuDeviceGetName_(name, sizeof(name), device);
            (void)cuDeviceTotalMem_(&bytes, device);

            /*
             * Preserve the default unknown values for capabilities and identifiers
             * this enumeration does not query.
             */
            auto& info                = devices.emplace_back();
            info.backend_             = TraceBackend::CUDA;
            info.index_               = static_cast<unsigned>(index);
            info.name_                = name[0] ? name : "CUDA GPU";
            info.type_                = type;
            info.vendor_id_           = 0x10de;
            info.device_memory_bytes_ = bytes;

            /*
             * CUDA_VISIBLE_DEVICES can reorder the driver ordinals. Match the
             * actual UUID even when two GPUs report the same model name.
             */
            CUuuid id{};
            if (cuDeviceGetUuid_(&id, device) == CUDA_SUCCESS) {
                auto& uuid = info.uuid_.emplace();
                static_assert(sizeof(id.bytes) == sizeof(uuid));
                std::memcpy(uuid.data(), id.bytes, uuid.size());
            }
        }
        return devices;
    }

    /**
     * @brief Copy and schedule a trace batch, then make completed hits available to shading.
     * @param rays Input rays.
     * @param hits Output with one hit for every input ray.
     */
    void Query(std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        if (!node_count_) {
            std::ranges::fill(hits, TraceHit{});
            return;
        }
        if (rays.empty()) {
            return;
        }
        const CudaContextBinding binding{context_, cuCtxPushCurrent_, cuCtxPopCurrent_};
        if (capacity_ < rays.size()) {
            if (rays_) {
                RequireCuda(cuMemFree_(rays_), "cuMemFree rays");
                rays_ = 0;
            }
            RequireCuda(cuMemAlloc_(&rays_, rays.size_bytes()), "cuMemAlloc rays");
            AllocateOutput(rays.size(), hits.size_bytes());
        }
        RequireCuda(cuMemcpyHtoD_(rays_, rays.data(), rays.size_bytes()), "cuMemcpyHtoD");
        auto  count = static_cast<unsigned>(rays.size());
        void* arguments[]{&rays_, &hits_, &nodes_, &primitives_, &node_count_, &count};
        Dispatch(count, arguments);
        RequireCuda(cuMemcpyDtoH_(hits.data(), hits_, hits.size_bytes()), "cuMemcpyDtoH");
    }

    /**
     * @brief Capture the per-frame constants and refresh dirty device words on a cache hit.
     * @param scene Next device shading records.
     * @param options Resolution, random seed and bounce cap for the frame.
     * @param changes Borrowed dirty spans, null if the initial scene has already been uploaded.
     * @throws TraceException If the driver refuses a context, allocation or transfer.
     * @throws std::length_error If the packed scene exceeds the supported size.
     */
    void SetFrame(
        const TraceDeviceScene& scene,
        const TraceOptions&     options,
        const TraceSceneUpdate* changes = nullptr) {
        frame_ = {options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
        lights_   = scene.light_count_;
        features_ = scene.shader_features_;
        if (!changes || !changes->HasUploads()) {
            return;
        }
        const CudaContextBinding binding{context_, cuCtxPushCurrent_, cuCtxPopCurrent_};
        if (changes->repack_) {
            std::vector<std::byte> storage(PackTraceDeviceStorage(scene));
            PackTraceDeviceStorage(scene, storage);
            RequireCuda(cuMemFree_(path_data_), "cuMemFree trace scene");
            path_data_ = 0;
            Upload(path_data_, storage);
            return;
        }
        for (const auto& [offset, data] : changes->PackedWrites()) {
            if (!data.empty()) {
                RequireCuda(
                    cuMemcpyHtoD_(path_data_ + offset, data.data(), data.size()),
                    "cuMemcpyHtoD trace edit");
            }
        }
    }

    /**
     * @brief Run complete paths and keep tile sums in device memory until the pass finishes.
     * @param firstPixel Offset of the cropped tile in the image.
     * @param extent Tile width and height.
     * @param first Initial sample.
     * @param end Exclusive sample index.
     * @param pixels Frame accumulation target.
     * @param work Adaptive path budget for this device job.
     * @param stop Cancellation checked between batches.
     */
    void IntegrateTile(
        std::size_t      firstPixel,
        PixelSize        extent,
        unsigned         first,
        unsigned         end,
        std::span<Color> pixels,
        TraceGpuWork&    work,
        TraceStopToken   stop) {
        const CudaContextBinding binding{context_, cuCtxPushCurrent_, cuCtxPopCurrent_};
        const auto               count   = static_cast<unsigned>(extent.width_) * extent.height_;
        const auto               records = work.OutputCount(count);
        const auto               bytes   = records * sizeof(glm::vec4);
        if (capacity_ < records) {
            AllocateOutput(records, bytes);
        }
        RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
            std::array<glm::uvec4, 3> dispatch{
                frame_,
                glm::uvec4{static_cast<unsigned>(firstPixel), extent.width_,count,                                               node_count_       },
                glm::uvec4{
                           sample,         batch,
                           work.LightWord(lights_),
                           (features_ << 1u) | unsigned(sample == first)}
            };
            void* arguments[]{&path_data_, &hits_, &nodes_, &primitives_, dispatch.data()};
            Dispatch(count, arguments);
        });
        if (!stop.stop_requested()) {
            tile_.resize(records);
            RequireCuda(cuMemcpyDtoH_(tile_.data(), hits_, bytes), "cuMemcpyDtoH");
            work.AccumulateGuides(firstPixel, extent, frame_.x, tile_.data());
            AccumulateTraceDeviceTile(firstPixel, extent, frame_.x, tile_.data(), pixels);
        }
    }

private:

    /**
     * @brief Upload a scene buffer retained on the current CUDA device.
     * @param buffer Destination allocation, left null for absent data.
     * @param source Immutable geometry or scene storage.
     */
    void Upload(CUdeviceptr& buffer, std::span<const std::byte> source) {
        if (!source.empty()) {
            RequireCuda(cuMemAlloc_(&buffer, source.size()), "cuMemAlloc trace scene");
            RequireCuda(cuMemcpyHtoD_(buffer, source.data(), source.size()), "cuMemcpyHtoD");
        }
    }

    /**
     * @brief Allocate enough output memory for the next query or tile.
     * @param count Number of output elements.
     * @param bytes Device byte count.
     */
    void AllocateOutput(std::size_t count, std::size_t bytes) {
        capacity_ = 0;
        if (hits_) {
            RequireCuda(cuMemFree_(hits_), "cuMemFree trace output");
            hits_ = 0;
        }
        RequireCuda(cuMemAlloc_(&hits_, bytes), "cuMemAlloc trace output");
        capacity_ = count;
    }

    /**
     * @brief Launch and synchronize a bounded GPU work unit.
     * @param count Logical ray or pixel count.
     * @param arguments Kernel-specific parameters.
     */
    void Dispatch(unsigned count, void** arguments) {
        RequireCuda(
            cuLaunchKernel_(
                kernel_,
                (count + block_size_ - 1) / block_size_,
                1,
                1,
                block_size_,
                1,
                1,
                0,
                CU_STREAM_PER_THREAD,
                arguments,
                nullptr),
            "cuLaunchKernel");
        RequireCuda(cuStreamSynchronize_(CU_STREAM_PER_THREAD), "cuStreamSynchronize");
    }

    /**
     * @brief Resolve the toolkit's versioned drivers without making them load-time dependencies.
     * @throws std::runtime_error When the driver or an entry point is missing.
     */
    void LoadDriver() {
#ifdef _WIN32
        driver_ = LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
        driver_ = dlopen("libcuda.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
        if (!driver_) {
            throw TraceException{TraceError::BACKEND_UNAVAILABLE, "CUDA driver is unavailable"};
        }
        const auto resolve = [&](const char* name) {
#ifdef _WIN32
            return GetProcAddress(driver_, name);
#else
            return dlsym(driver_, name);
#endif
        };
        const auto lookup = [&](const char* name) {
            const auto address = resolve(name);
            if (!address) {
                throw std::runtime_error(std::string{"Missing CUDA driver function "} + name);
            }
            return address;
        };
#define NXR_RENDER_CUDA_STRING_IMPL(name) #name
#define NXR_RENDER_CUDA_STRING(name) NXR_RENDER_CUDA_STRING_IMPL(name)
#define NXR_RENDER_CUDA_LOOKUP(name) \
    name##_ = reinterpret_cast<decltype(name##_)>(lookup(NXR_RENDER_CUDA_STRING(name)));
        NXR_RENDER_CUDA_DRIVER_FUNCTIONS(NXR_RENDER_CUDA_LOOKUP)
#undef NXR_RENDER_CUDA_LOOKUP
#undef NXR_RENDER_CUDA_STRING
#undef NXR_RENDER_CUDA_STRING_IMPL
        occupancy_ =
            reinterpret_cast<decltype(occupancy_)>(resolve("cuOccupancyMaxPotentialBlockSize"));
    }

    /**
     * @brief Runtime driver and versioned functions for this worker.
     */
#ifdef _WIN32
    HMODULE driver_{};
#else
    void* driver_{};
#endif
#define NXR_RENDER_CUDA_DECLARE(name) decltype(&::name) name##_{};
    NXR_RENDER_CUDA_DRIVER_FUNCTIONS(NXR_RENDER_CUDA_DECLARE)
#undef NXR_RENDER_CUDA_DECLARE
#undef NXR_RENDER_CUDA_DRIVER_FUNCTIONS

    /**
     * @brief Selected device and its retained primary context.
     */
    CUdevice  device_{};
    CUcontext context_{};

    /**
     * @brief Per-frame dispatch values independent of traversal buffers.
     */
    glm::uvec4 frame_{};
    unsigned   lights_{}, features_{};

    /**
     * @brief Compiled module and its trace kernel.
     */
    CUmodule                                      module_{};
    CUfunction                                    kernel_{};
    decltype(&::cuOccupancyMaxPotentialBlockSize) occupancy_{};
    unsigned                                      block_size_{128};

    /**
     * @brief CUDA buffers and logical capacities for the scene and query batches.
     */
    CUdeviceptr            rays_{}, hits_{}, primitives_{}, nodes_{}, path_data_{};
    std::size_t            capacity_{};
    unsigned               node_count_{};
    std::vector<glm::vec4> tile_;
};

}  // namespace

/**
 * @brief Create a path worker with a reusable CUDA module and triangle hierarchy.
 * @param primitives Submitted positions in traversal order.
 * @param packed Initial device shading data.
 * @param options Initial dispatch controls.
 * @param nodes Software BVH nodes.
 * @param index Requested CUDA device ordinal.
 * @param stop Cancellation checked before driver initialization.
 * @return A worker or an empty value after cancellation.
 * @throws TraceException On initialization or scene upload failure.
 */
TraceTileRenderer MakeCudaPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        index,
    TraceStopToken                  stop) {
    if (stop.stop_requested()) {
        return {};
    }
    auto device = std::make_shared<CudaTraceDevice>();
    device->Initialize(primitives, nodes, index, &packed);
    device->SetFrame(packed, options);
    return {
        .dispatch_ =
            [device](
                std::size_t      pixel,
                PixelSize        extent,
                unsigned         first,
                unsigned         end,
                std::span<Color> sums,
                TraceGpuWork&    work,
                TraceStopToken   token) {
                device->IntegrateTile(pixel, extent, first, end, sums, work, token);
            },
        .update_ =
            [device](const TraceSceneUpdate& changes) {
                device->SetFrame(changes.scene_, changes.options_, &changes);
                return true;
            }};
}

/**
 * @brief Retain a CUDA intersector on the calling render thread.
 * @param primitives Scene triangles uploaded to device memory.
 * @param nodes Software triangle BVH uploaded to device memory.
 * @param deviceIndex Index returned by CUDA device discovery.
 * @return Batch callable owning context-bound resources.
 */
TraceQueries MakeCudaTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        deviceIndex) {
    auto device = std::make_shared<CudaTraceDevice>();
    device->Initialize(primitives, nodes, deviceIndex);
    return [device = std::move(device)](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        device->Query(rays, hits);
    };
}

/**
 * @brief Probe the CUDA driver and report supported devices.
 * @return CUDA device descriptors.
 */
std::vector<TraceDeviceInfo> ListCudaTraceDevices() {
    CudaTraceDevice device;
    return device.List();
}

}  // namespace XOS::Nerion::Detail
