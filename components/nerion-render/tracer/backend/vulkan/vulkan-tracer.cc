/**
 * @file vulkan-tracer.cc
 * @brief Execute portable BVH kernels or Vulkan native acceleration-structure queries.
 */

#include "vulkan-trace-api.h"
#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include "../../trace-scene-update.h"
#include <tracer-vulkan/vulkan-path-spirv.h>
#include "vulkan-trace-buffer.h"
#include <tracer-vulkan/vulkan-trace-spirv.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Check a Vulkan extension list returned by the loader or a physical device.
 * @param available Advertised extension records.
 * @param extension Required extension name.
 * @return True when the extension is advertised.
 */
bool HasExtension(std::span<const VkExtensionProperties> available, std::string_view extension) {
    return std::ranges::any_of(
        available, [&](const auto& item) { return item.extensionName == extension; });
}

/**
 * @brief Read a Vulkan list, retrying when its size changed during enumeration.
 * @tparam Record Type returned by the loader.
 * @param read Vulkan enumeration for either a null destination or a sized output array.
 * @param operation Name of the failing Vulkan command.
 * @return Complete data from a single successful enumeration.
 */
template <class Record, class Read>
std::vector<Record> ReadVulkanList(const Read& read, const char* operation) {
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        std::uint32_t count{};
        RequireTraceVulkan(read(&count, nullptr), operation);
        if (count == 0) {
            return {};
        }
        std::vector<Record> result(count);
        const auto          status = read(&count, result.data());
        if (status == VK_INCOMPLETE) {
            continue;
        }
        RequireTraceVulkan(status, operation);
        result.resize(count);
        return result;
    }
    RequireTraceVulkan(VK_INCOMPLETE, operation);
    return {};
}

/**
 * @brief Get the instance extensions without requiring a graphics surface.
 * @return Loader-visible extension records.
 */
std::vector<VkExtensionProperties> InstanceExtensions() {
    return ReadVulkanList<VkExtensionProperties>(
        [](std::uint32_t* count, VkExtensionProperties* records) {
            return GetVulkanTraceApi().vk_enumerate_instance_extension_properties_(
                nullptr, count, records);
        },
        "vkEnumerateInstanceExtensionProperties");
}

/**
 * @brief Get the extensions on one physical Vulkan device.
 * @param device Device enumerated for the instance.
 * @return Available device extensions.
 */
std::vector<VkExtensionProperties> DeviceExtensions(VkPhysicalDevice device) {
    return ReadVulkanList<VkExtensionProperties>(
        [&](std::uint32_t* count, VkExtensionProperties* records) {
            return GetVulkanTraceApi().vk_enumerate_device_extension_properties_(
                device, nullptr, count, records);
        },
        "vkEnumerateDeviceExtensionProperties");
}

/**
 * @brief List the device extensions used for native ray queries.
 */
constexpr std::array kNativeExtensions{
    VK_KHR_RAY_QUERY_EXTENSION_NAME,
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};

/**
 * @brief Require the Vulkan 1.2 ray-query dependencies explicitly when running Vulkan 1.1.
 */
constexpr std::array kNativeExtensionsV11{
    VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME,
    VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME,
    VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME,
    VK_KHR_SPIRV_1_4_EXTENSION_NAME};

/**
 * @brief Size at which a discrete GPU benefits from a staged scene upload.
 */
constexpr std::size_t kStagingThreshold = 256 * 1024;

/**
 * @brief Select the addressed image kernel independently of traversal and scene contents.
 */
constexpr unsigned kImageAddresses = 1u << 8;

/**
 * @brief Check physical-storage-buffer support before advertising the Vulkan 1.2 kernel.
 * @param instance Instance used for feature discovery.
 * @param physical Candidate device supporting at least Vulkan 1.2.
 * @return True when shaders can dereference a buffer address.
 */
bool HasImageAddresses(VkInstance instance, VkPhysicalDevice physical) {
    const auto read = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        GetVulkanTraceApi().vk_get_instance_proc_addr_(instance, "vkGetPhysicalDeviceFeatures2"));
    if (!read) {
        return false;
    }
    VkPhysicalDeviceBufferDeviceAddressFeatures address{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &address};
    read(physical, &features);
    return address.bufferDeviceAddress;
}

/**
 * @brief Identify compatible serialized pipeline data, including the path specialization.
 */
struct VulkanTraceCacheKey {
    /**
     * @brief Driver cache UUID, adapter vendor and model, driver version and shader variant.
     */
    std::array<std::uint8_t, VK_UUID_SIZE> uuid_{};
    std::uint32_t                          vendor_{}, device_{}, driver_{};
    unsigned                               variant_{};

    /**
     * @brief Check whether both records can use the same driver pipeline data.
     * @param other Key from another trace device.
     * @return True for the same cache format, device and shader variant.
     */
    bool operator==(const VulkanTraceCacheKey& other) const noexcept = default;
};

/**
 * @brief Borrow or save bounded, process-local pipeline data without sharing a Vulkan device.
 * @param key Compatible physical device and shader variant.
 * @param binary Newly serialized data, or an empty pointer for a lookup.
 * @return Retained cache contents, or an empty pointer when no entry exists.
 */
std::shared_ptr<const std::vector<std::byte>> TracePipelineBinary(
    const VulkanTraceCacheKey&                    key,
    std::shared_ptr<const std::vector<std::byte>> binary = {}) {
    using Entry = std::pair<VulkanTraceCacheKey, std::shared_ptr<const std::vector<std::byte>>>;
    static std::mutex            mutex;
    static std::array<Entry, 12> entries;

    /*
     * Repeated material combinations should stay hot even if the application
     * streams in many one-off scenes. Entries hold at most 2 MiB each.
     */
    const std::scoped_lock lock{mutex};
    const auto hit = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) {
        return entry.second && entry.first == key;
    });
    if (hit != entries.end()) {
        std::rotate(entries.begin(), hit, hit + 1);
        return entries.front().second;
    }
    if (binary) {
        std::move_backward(entries.begin(), entries.end() - 1, entries.end());
        entries.front() = {key, binary};
    }
    return binary;
}

/**
 * @brief Retain driver data from a successful compilation when its size is reasonable.
 * @param device Logical device which owns the Vulkan cache.
 * @param cache Vulkan cache filled during pipeline creation.
 * @param key Identifier for future compatible jobs.
 */
void SaveTracePipelineBinary(
    VkDevice                   device,
    VkPipelineCache            cache,
    const VulkanTraceCacheKey& key) {
    constexpr std::size_t kMaxBytes = 2 * 1024 * 1024;
    const auto            get       = GetVulkanTraceApi().vk_get_pipeline_cache_data_;
    std::size_t           bytes{};
    if (get(device, cache, &bytes, nullptr) != VK_SUCCESS ||
        bytes <= sizeof(VkPipelineCacheHeaderVersionOne) || bytes > kMaxBytes) {
        return;
    }
    try {
        auto binary = std::make_shared<std::vector<std::byte>>(bytes);
        if (get(device, cache, &bytes, binary->data()) == VK_SUCCESS &&
            bytes > sizeof(VkPipelineCacheHeaderVersionOne)) {
            binary->resize(bytes);
            TracePipelineBinary(key, std::move(binary));
        }
    } catch (const std::bad_alloc&) {
        /*
         * A working pipeline can render without a retained compilation cache.
         */
    }
}

/**
 * @brief Detect native acceleration structure, address and inline ray-query support.
 * @param instance Vulkan instance used to resolve newer core entry points.
 * @param physical Candidate GPU.
 * @param extensions Candidate's available extensions.
 * @return True if native ray querying can be enabled on this device.
 */
bool SupportsRayQuery(
    VkInstance                             instance,
    VkPhysicalDevice                       physical,
    std::span<const VkExtensionProperties> extensions) {
    for (const auto* name : kNativeExtensions) {
        if (!HasExtension(extensions, name)) {
            return false;
        }
    }
    VkPhysicalDeviceBufferDeviceAddressFeatures address{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &address};
    VkPhysicalDeviceRayQueryFeaturesKHR ray{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &acceleration};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &ray};
    const auto                readFeatures = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        GetVulkanTraceApi().vk_get_instance_proc_addr_(instance, "vkGetPhysicalDeviceFeatures2"));
    if (!readFeatures) {
        return false;
    }
    readFeatures(physical, &features);
    return address.bufferDeviceAddress && acceleration.accelerationStructure && ray.rayQuery;
}

/**
 * @brief Own a surface-free Vulkan device and a reusable synchronous batch queue.
 */
class VulkanTraceDevice final {
public:

    /**
     * @brief Release the adapter after its last query has completed.
     */
    ~VulkanTraceDevice() {
        if (device_) {
            if (top_) {
                destroy_structure_(device_, top_, nullptr);
            }
            if (bottom_) {
                destroy_structure_(device_, bottom_, nullptr);
            }
            top_storage_.Reset();
            bottom_storage_.Reset();
            nodes_.Reset();
            primitives_.Reset();
            rays_.Reset();
            hits_.Reset();
            path_data_.Reset();
            image_pages_.clear();
            GetVulkanTraceApi().vk_destroy_pipeline_(device_, pipeline_, nullptr);
            GetVulkanTraceApi().vk_destroy_pipeline_layout_(device_, pipeline_layout_, nullptr);
            GetVulkanTraceApi().vk_destroy_descriptor_pool_(device_, descriptor_pool_, nullptr);
            GetVulkanTraceApi().vk_destroy_descriptor_set_layout_(
                device_, descriptor_layout_, nullptr);
            GetVulkanTraceApi().vk_destroy_fence_(device_, fence_, nullptr);
            GetVulkanTraceApi().vk_destroy_command_pool_(device_, pool_, nullptr);
            GetVulkanTraceApi().vk_destroy_device_(device_, nullptr);
        }
        if (instance_) {
            GetVulkanTraceApi().vk_destroy_instance_(instance_, nullptr);
        }
    }

    /**
     * @brief Open a Vulkan GPU and upload the scene data used by the selected query kernel.
     * @param primitives World-space positions.
     * @param nodes Software BVH, unused by native ray queries.
     * @param native Require Vulkan fixed-function acceleration.
     * @param deviceIndex Runtime index from Vulkan adapter discovery.
     * @param pathFeatures Scene specialization flags, present for a path pipeline.
     */
    void Initialize(
        std::span<const TracePrimitive> primitives,
        std::span<const TraceNode>      nodes,
        bool                            native,
        unsigned                        deviceIndex,
        std::optional<unsigned>         pathFeatures = std::nullopt) {
        empty_         = primitives.empty();
        native_        = native;
        path_features_ = pathFeatures;
        node_count_    = static_cast<std::uint32_t>(nodes.size());
        CreateInstance();
        (void)Discover(deviceIndex);
        if (!physical_) {
            throw TraceException{
                TraceError::DEVICE_UNAVAILABLE, "Requested Vulkan device disappeared"};
        }
        CreateDevice();
        CreateCommands();
        if (empty_ && !path_features_) {
            return;
        }
        if (native_) {
            const TracePrimitive dummy{};
            BuildScene(empty_ ? std::span<const TracePrimitive>{&dummy, 1} : primitives);
        } else {
            UploadSoftwareScene(std::as_bytes(primitives), std::as_bytes(nodes));
        }
        CreatePipeline();
    }

    /**
     * @brief Dispatch a batch and read the completed result from coherent mapped memory.
     * @param rays Query inputs.
     * @param hits Destination hit array matching rays.
     */
    void Query(std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        if (rays.empty()) {
            return;
        }
        if (empty_) {
            std::ranges::fill(hits, TraceHit{});
            return;
        }
        if (rays_.size_ < rays.size_bytes()) {
            CheckStorageRange(rays.size_bytes());
            rays_.Create(
                device_, memory_, rays.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            AllocateOutput(hits.size_bytes());
        }
        std::memcpy(rays_.mapped_, rays.data(), rays.size_bytes());
        const std::array sizes{static_cast<std::uint32_t>(rays.size()), node_count_};
        Dispatch(std::as_bytes(std::span{sizes}), sizes[0]);
        std::memcpy(hits.data(), hits_.mapped_, hits.size_bytes());
    }

    /**
     * @brief Transfer the combined storage buffer defined by the path shader.
     * @param scene Packed attributes, light records and radiance atlases.
     * @param options Frame, sample seed and dispatch limits.
     * @param changes Borrowed edits from an idle worker, null on first upload.
     * @throws std::length_error If the scene exceeds the adapter storage range.
     * @throws std::runtime_error On a failed allocation or transfer.
     */
    void UploadPathScene(
        const TraceDeviceScene& scene,
        const TraceOptions&     options,
        const TraceSceneUpdate* changes = nullptr) {
        path_data_.Reset();
        image_table_word_     = 0;
        const auto sceneBytes = PackTraceDeviceStorage(scene);
        CheckStorageRange(sceneBytes);
        const auto addressBytes = scene.images_.size() * sizeof(VkDeviceAddress);
        CheckStorageRange(addressBytes);
        if (addressBytes > storage_limit_ - sceneBytes) {
            throw std::length_error("Vulkan path image table exceeds the storage buffer range");
        }

        /*
         * Film and lighting edits can relocate the address table without changing
         * any texels. The previous pages stay valid while all image slots match.
         */
        if (!changes || changes->images_ || image_addresses_.size() != scene.images_.size()) {
            UploadPathImages(scene);
        }
        const auto        bytes = sceneBytes + addressBytes;
        VulkanTraceBuffer staging;
        auto&             upload = PrepareStorage(path_data_, staging, bytes);
        auto*             data   = static_cast<std::byte*>(upload.mapped_);
        PackTraceDeviceStorage(scene, {data, sceneBytes});
        if (addressBytes) {
            /*
             * The table starts on a shader word boundary, possibly unaligned for 64 bits.
             */
            std::memcpy(data + sceneBytes, image_addresses_.data(), addressBytes);
            image_table_word_ = static_cast<std::uint32_t>(sceneBytes / sizeof(std::uint32_t));
        }
        if (staging.buffer_) {
            const VkBufferCopy copy{0, 0, bytes};
            BeginCommand();
            GetVulkanTraceApi().vk_cmd_copy_buffer_(
                command_, staging.buffer_, path_data_.buffer_, 1, &copy);
            FinishStorageTransfer();
        }
        frame_ = {options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
        light_count_ = scene.light_count_;
    }

    /**
     * @brief Publish the next shading snapshot while preserving traversal buffers.
     * @param changes New frame records and changed device intervals.
     * @return False if a different device extension configuration is required.
     * @throws std::runtime_error If the device rejects a pipeline or transfer.
     * @throws std::length_error If the new scene exceeds the adapter storage range.
     */
    bool UpdatePathScene(const TraceSceneUpdate& changes) {
        const auto& scene   = changes.scene_;
        const auto& options = changes.options_;
        const auto  flags = scene.shader_features_ | (scene.images_.empty() ? 0u : kImageAddresses);
        /*
         * Physical buffer addressing is selected at logical device creation.
         * Other specializations need only a new pipeline for the existing layout.
         */
        if ((flags ^ *path_features_) & kImageAddresses) {
            return false;
        }
        if (flags != *path_features_) {
            GetVulkanTraceApi().vk_destroy_pipeline_(device_, pipeline_, nullptr);
            pipeline_      = VK_NULL_HANDLE;
            path_features_ = flags;
            CreateShader();
        }
        if (changes.repack_) {
            UploadPathScene(scene, options, &changes);
            if (hits_.buffer_) {
                UpdateBindings();
            }
        } else {
            if (changes.HasUploads()) {
                PatchStorage(changes);
            }
            frame_ = {
                options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
            light_count_ = scene.light_count_;
        }
        return true;
    }

    /**
     * @brief Accumulate the tile on the GPU and merge it after a single host readback.
     * @param firstPixel Offset of the tile in the frame.
     * @param extent Cropped tile dimensions.
     * @param first Initial sample index.
     * @param end Exclusive sample index.
     * @param pixels Frame accumulation target.
     * @param work Adaptive path budget for this device job.
     * @param stop Cancellation at each bounded dispatch.
     */
    void IntegrateTile(
        std::size_t      firstPixel,
        PixelSize        extent,
        unsigned         first,
        unsigned         end,
        std::span<Color> pixels,
        TraceGpuWork&    work,
        TraceStopToken   stop) {
        const auto count    = static_cast<std::uint32_t>(extent.width_) * extent.height_;
        const auto required = work.OutputCount(count) * sizeof(glm::vec4);
        if (hits_.size_ < required) {
            AllocateOutput(required);
        }
        RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
            const std::array<glm::uvec4, 3> dispatch{
                frame_,
                glm::uvec4{
                           static_cast<std::uint32_t>(firstPixel), extent.width_,count,                                                      node_count_       },
                glm::uvec4{
                           sample,         batch,
                           work.LightWord(light_count_),
                           (image_table_word_ << 1) | unsigned(sample == first)}
            };
            Dispatch(std::as_bytes(std::span{dispatch}), count);
        });
        if (stop.stop_requested()) {
            return;
        }
        const auto* sums = static_cast<const glm::vec4*>(hits_.mapped_);
        work.AccumulateGuides(firstPixel, extent, frame_.x, sums);
        AccumulateTraceDeviceTile(firstPixel, extent, frame_.x, sums, pixels);
    }

    /**
     * @brief Report compatible devices through an instance without allocating GPU pipelines.
     * @param native Require Vulkan hardware ray-query features.
     * @return Runtime descriptors, including native device indices.
     */
    std::vector<TraceDeviceInfo> List(bool native) {
        native_ = native;
        CreateInstance();
        return Discover(std::nullopt);
    }

private:

    /**
     * @brief Grow the coherent output buffer and update the reusable descriptor set.
     * @param bytes Required mapped bytes.
     */
    void AllocateOutput(std::size_t bytes) {
        CheckStorageRange(bytes);
        try {
            hits_.Create(
                device_,
                memory_,
                bytes,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                true,
                VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        } catch (...) {
            hits_.Reset();
            throw;
        }
        UpdateBindings();
    }

    /**
     * @brief Execute one bounded compute dispatch.
     * @param parameters Query or path push constants.
     * @param count Rays or tile pixels in the dispatch.
     */
    void Dispatch(std::span<const std::byte> parameters, std::uint32_t count) {
        BeginCommand();
        GetVulkanTraceApi().vk_cmd_bind_pipeline_(
            command_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
        GetVulkanTraceApi().vk_cmd_bind_descriptor_sets_(
            command_,
            VK_PIPELINE_BIND_POINT_COMPUTE,
            pipeline_layout_,
            0,
            1,
            &descriptor_set_,
            0,
            nullptr);
        GetVulkanTraceApi().vk_cmd_push_constants_(
            command_,
            pipeline_layout_,
            VK_SHADER_STAGE_COMPUTE_BIT,
            0,
            static_cast<std::uint32_t>(parameters.size()),
            parameters.data());

        /*
         * Keep this divisor in sync with the local sizes in path-trace.comp
         * and the two query kernels. More paths per group help hide irregular
         * BVH fetches without increasing the standalone ray query size.
         */
        const auto lanes = path_features_ ? 128u : 64u;
        GetVulkanTraceApi().vk_cmd_dispatch_(command_, (count + lanes - 1) / lanes, 1, 1);
        VkBufferMemoryBarrier readable{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        readable.srcAccessMask           = VK_ACCESS_SHADER_WRITE_BIT;
        readable.dstAccessMask           = VK_ACCESS_HOST_READ_BIT;
        VkPipelineStageFlags destination = VK_PIPELINE_STAGE_HOST_BIT;
        if (path_features_) {
            readable.dstAccessMask |= VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            destination |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        }
        readable.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        readable.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        readable.buffer              = hits_.buffer_;
        readable.size                = VK_WHOLE_SIZE;
        GetVulkanTraceApi().vk_cmd_pipeline_barrier_(
            command_,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            destination,
            0,
            0,
            nullptr,
            1,
            &readable,
            0,
            nullptr);
        EndCommand();
    }

    /**
     * @brief Create an instance and opt into portability devices when the loader supports them.
     */
    void CreateInstance() {
        const auto        extensions   = InstanceExtensions();
        constexpr auto    kPortability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        const auto        portable     = HasExtension(extensions, kPortability);
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        application.pApplicationName = "Nerion Tracer";
        const auto readVersion       = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
            GetVulkanTraceApi().vk_get_instance_proc_addr_(
                VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
        if (readVersion) {
            RequireTraceVulkan(readVersion(&instance_version_), "vkEnumerateInstanceVersion");
        }
        if (native_ && instance_version_ < VK_API_VERSION_1_1) {
            throw TraceException{
                TraceError::BACKEND_UNAVAILABLE, "Vulkan ray queries require a Vulkan 1.1 loader"};
        }
        instance_version_      = std::min(instance_version_, VK_API_VERSION_1_2);
        application.apiVersion = instance_version_;
        VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        create.pApplicationInfo        = &application;
        create.enabledExtensionCount   = portable ? 1u : 0u;
        create.ppEnabledExtensionNames = portable ? &kPortability : nullptr;
        create.flags = portable ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0u;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_instance_(&create, nullptr, &instance_),
            "vkCreateInstance");
    }

    /**
     * @brief Enumerate Vulkan devices and optionally retain the selected native device.
     * @param selected Optional raw Vulkan adapter index to select for the job.
     * @return Compatible hardware adapters.
     */
    std::vector<TraceDeviceInfo> Discover(std::optional<unsigned> selected) {
        const auto& vk      = GetVulkanTraceApi();
        const auto  devices = ReadVulkanList<VkPhysicalDevice>(
            [&](std::uint32_t* count, VkPhysicalDevice* records) {
                return vk.vk_enumerate_physical_devices_(instance_, count, records);
            },
            "vkEnumeratePhysicalDevices");
        std::vector<TraceDeviceInfo> result;
        for (std::uint32_t index = 0; index < devices.size(); ++index) {
            if (selected && index != *selected) {
                continue;
            }
            const auto                 item = devices[index];
            VkPhysicalDeviceProperties properties{};
            vk.vk_get_physical_device_properties_(item, &properties);
            auto type = TraceDeviceType::UNKNOWN;
            switch (properties.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_CPU:          continue;
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: type = TraceDeviceType::DISCRETE_GPU; break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                type = TraceDeviceType::INTEGRATED_GPU;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: type = TraceDeviceType::VIRTUAL_GPU; break;
            default:                                  break;
            }
            std::vector<VkExtensionProperties> extensions;
            if (native_ || selected) {
                extensions = DeviceExtensions(item);
            }
            const auto needsExtensions =
                std::min(properties.apiVersion, instance_version_) < VK_API_VERSION_1_2;
            if (native_) {
                if (properties.apiVersion < VK_API_VERSION_1_1 ||
                    (needsExtensions &&
                     !std::ranges::all_of(
                         kNativeExtensionsV11,
                         [&](auto extension) { return HasExtension(extensions, extension); })) ||
                    !SupportsRayQuery(instance_, item, extensions)) {
                    continue;
                }
            }
            std::uint32_t queues{};
            vk.vk_get_physical_device_queue_family_properties_(item, &queues, nullptr);
            std::vector<VkQueueFamilyProperties> families(queues);
            vk.vk_get_physical_device_queue_family_properties_(item, &queues, families.data());
            families.resize(queues);
            const auto queue = std::ranges::find_if(families, [](const auto& family) {
                return family.queueCount && (family.queueFlags & VK_QUEUE_COMPUTE_BIT);
            });
            if (queue == families.end()) {
                continue;
            }
            VkPhysicalDeviceMemoryProperties memory{};
            vk.vk_get_physical_device_memory_properties_(item, &memory);
            const bool addressed = !needsExtensions && HasImageAddresses(instance_, item);
            if (selected) {
                if ((path_features_.value_or(0) & kImageAddresses) && !addressed) {
                    throw TraceException{
                        TraceError::DEVICE_UNAVAILABLE,
                        "Vulkan path image address support changed during device selection"};
                }
                physical_          = item;
                native_extensions_ = native_ && needsExtensions;
                family_            = static_cast<std::uint32_t>(queue - families.begin());
                extensions_        = std::move(extensions);
                memory_            = memory;
                discrete_          = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
                storage_limit_     = properties.limits.maxStorageBufferRange;
                std::ranges::copy(properties.pipelineCacheUUID, cache_key_.uuid_.begin());
                cache_key_.vendor_ = properties.vendorID;
                cache_key_.device_ = properties.deviceID;
                cache_key_.driver_ = properties.driverVersion;
                break;
            }
            std::uint64_t bytes{};
            for (std::uint32_t heap = 0; heap < memory.memoryHeapCount; ++heap) {
                if (memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                    bytes += memory.memoryHeaps[heap].size;
                }
            }
            result.push_back(
                {native_ ? TraceBackend::VULKAN_RAY_TRACING : TraceBackend::VULKAN_COMPUTE,
                 index,
                 properties.deviceName,
                 type,
                 properties.vendorID,
                 properties.deviceID,
                 bytes});

            /*
             * Limit the address table to 512 KiB, regardless of the number of texture views.
             */
            result.back().bindless_texture_limit_ = addressed ? 65536u : 0u;

            /*
             * The pipeline cache UUID identifies compiled code. Only IDProperties
             * identifies the physical adapter that produced the radiance.
             */
            if (std::min(properties.apiVersion, instance_version_) >= VK_API_VERSION_1_1) {
                const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
                    vk.vk_get_instance_proc_addr_(instance_, "vkGetPhysicalDeviceProperties2"));
                if (query) {
                    VkPhysicalDeviceIDProperties id{
                        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
                    VkPhysicalDeviceProperties2 info{
                        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
                    info.pNext = &id;
                    query(item, &info);
                    auto& device = result.back();
                    std::ranges::copy(id.deviceUUID, device.uuid_.emplace().begin());
                    if (id.deviceLUIDValid) {
                        std::ranges::copy(id.deviceLUID, device.luid_.emplace().begin());
                    }
                }
            }
        }
        return result;
    }

    /**
     * @brief Enable the selected queue and the native ray-query feature chain when requested.
     */
    void CreateDevice() {
        std::vector<const char*> names;
        constexpr auto           kSubset = "VK_KHR_portability_subset";
        if (HasExtension(extensions_, kSubset)) {
            names.push_back(kSubset);
        }
        if (native_) {
            names.insert(names.end(), kNativeExtensions.begin(), kNativeExtensions.end());
            if (native_extensions_) {
                names.insert(names.end(), kNativeExtensionsV11.begin(), kNativeExtensionsV11.end());
            }
        }
        const float             priority = 1;
        VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue.queueFamilyIndex = family_;
        queue.queueCount       = 1;
        queue.pQueuePriorities = &priority;
        VkPhysicalDeviceBufferDeviceAddressFeatures address{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, nullptr, VK_TRUE};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
            &address,
            VK_TRUE};
        VkPhysicalDeviceRayQueryFeaturesKHR ray{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &acceleration, VK_TRUE};
        VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        if (native_) {
            device.pNext = &ray;
        } else if (path_features_.value_or(0) & kImageAddresses) {
            device.pNext = &address;
        }
        device.queueCreateInfoCount    = 1;
        device.pQueueCreateInfos       = &queue;
        device.enabledExtensionCount   = static_cast<std::uint32_t>(names.size());
        device.ppEnabledExtensionNames = names.data();
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_device_(physical_, &device, nullptr, &device_),
            "vkCreateDevice");
        GetVulkanTraceApi().vk_get_device_queue_(device_, family_, 0, &queue_);
    }

    /**
     * @brief Allocate reusable command state and a batch completion fence.
     */
    void CreateCommands() {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex = family_;
        pool.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_command_pool_(device_, &pool, nullptr, &pool_),
            "vkCreateCommandPool");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool        = pool_;
        allocate.commandBufferCount = 1;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_allocate_command_buffers_(device_, &allocate, &command_),
            "vkAllocateCommandBuffers");
        const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_fence_(device_, &fence, nullptr, &fence_),
            "vkCreateFence");
    }

    /**
     * @brief Start the next batch after the previous batch's fence was observed.
     */
    void BeginCommand() {
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_begin_command_buffer_(command_, &begin), "vkBeginCommandBuffer");
    }

    /**
     * @brief Submit the current batch and wait until host reads or dependent builds can proceed.
     */
    void EndCommand() {
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_end_command_buffer_(command_), "vkEndCommandBuffer");
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_reset_fences_(device_, 1, &fence_), "vkResetFences");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers    = &command_;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_queue_submit_(queue_, 1, &submit, fence_), "vkQueueSubmit");
        const auto status =
            GetVulkanTraceApi().vk_wait_for_fences_(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
        if (status != VK_SUCCESS && status != VK_ERROR_DEVICE_LOST) {
            (void)GetVulkanTraceApi().vk_queue_wait_idle_(queue_);
        }
        RequireTraceVulkan(status, "vkWaitForFences");
    }

    /**
     * @brief Upload a single host-visible buffer.
     * @param target Buffer receiving the upload.
     * @param bytes Input data to retain on the Vulkan device.
     * @param usage Appropriate storage or acceleration build usage.
     */
    void
    Upload(VulkanTraceBuffer& target, std::span<const std::byte> bytes, VkBufferUsageFlags usage) {
        target.Create(device_, memory_, bytes.size(), usage, true);
        if (!bytes.empty()) {
            std::memcpy(target.mapped_, bytes.data(), bytes.size());
        }
    }

    /**
     * @brief Validate a storage descriptor against the selected physical device's range.
     * @param bytes Logical length of the buffer.
     */
    void CheckStorageRange(std::size_t bytes) const {
        if (bytes > storage_limit_) {
            throw std::length_error("Trace data exceeds the Vulkan device storage buffer range");
        }
    }

    /**
     * @brief Reserve immutable storage and return the mapped upload destination.
     * @param target Buffer read by the compute shader.
     * @param staging Optional transfer source for a discrete GPU.
     * @param bytes Required byte size.
     * @param addressed Enable physical address access for bindless image storage.
     * @return A mapped buffer owned by either `target` or `staging`.
     */
    VulkanTraceBuffer& PrepareStorage(
        VulkanTraceBuffer& target,
        VulkanTraceBuffer& staging,
        std::size_t        bytes,
        bool               addressed = false) {
        const VkBufferUsageFlags usage =
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            (addressed ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
        if (discrete_ && bytes >= kStagingThreshold) {
            try {
                target.Create(
                    device_, memory_, bytes, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
                staging.Create(device_, memory_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
                return staging;
            } catch (const TraceException& error) {
                if (error.code_ == TraceError::DEVICE_LOST) {
                    throw;
                }
                staging.Reset();
                target.Reset();
            }
        }
        target.Create(device_, memory_, bytes, usage, true);
        return target;
    }

    /**
     * @brief Write coherent host memory or perform one transfer of all dirty intervals.
     * @param changes Same-layout scene edits with word-aligned offsets and lengths.
     * @throws std::runtime_error If staging or command submission fails.
     */
    void PatchStorage(const TraceSceneUpdate& changes) {
        const auto writes = changes.PackedWrites();
        if (path_data_.mapped_) {
            auto* target = static_cast<std::byte*>(path_data_.mapped_);
            for (const auto& [offset, data] : writes) {
                if (!data.empty()) {
                    std::memcpy(target + offset, data.data(), data.size());
                }
            }
            return;
        }

        /*
         * Discrete device buffers remain resident. Pack their scattered updates
         * tightly into one temporary source and submit one copy command.
         */
        std::size_t bytes{};
        for (const auto& write : writes) {
            bytes += write.data_.size();
        }
        VulkanTraceBuffer staging;
        staging.Create(device_, memory_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        auto* target = static_cast<std::byte*>(staging.mapped_);
        std::array<VkBufferCopy, std::tuple_size_v<decltype(writes)>> copies{};
        std::uint32_t                                                 count{};
        std::size_t                                                   position{};
        for (const auto& [offset, data] : writes) {
            if (!data.empty()) {
                std::memcpy(target + position, data.data(), data.size());
                copies[count++] = {position, offset, data.size()};
                position += data.size();
            }
        }
        BeginCommand();
        GetVulkanTraceApi().vk_cmd_copy_buffer_(
            command_, staging.buffer_, path_data_.buffer_, count, copies.data());
        FinishStorageTransfer();
    }

    /**
     * @brief Pool immutable texels into device-addressable pages with one address per source.
     * @param scene Captured material image owners in stable slot order.
     * @throws TraceException When a page cannot be allocated, addressed or uploaded.
     */
    void UploadPathImages(const TraceDeviceScene& scene) {
        /*
         * No previous tile is in flight. Retire addresses together with their
         * backing pages, including when the replacement image list is empty.
         */
        image_addresses_.clear();
        image_pages_.clear();
        image_addresses_.reserve(scene.images_.size());

        /*
         * Bound temporary staging memory while allowing one larger image to occupy its own page.
         */
        constexpr std::size_t kPage   = 64u * 1024u * 1024u;
        auto                  current = scene.images_.begin();
        while (current != scene.images_.end()) {
            auto        end = current;
            std::size_t bytes{};
            do {
                bytes += (*end++)->PixelBytes().size();
            } while (end != scene.images_.end() && bytes < kPage &&
                     (*end)->PixelBytes().size() <= kPage - bytes);

            auto&             page = image_pages_.emplace_back();
            VulkanTraceBuffer staging;
            auto&             upload = PrepareStorage(page, staging, bytes, true);
            const auto        base   = page.Address(false);
            std::size_t       offset{};
            while (current != end) {
                const auto pixels = (*current++)->PixelBytes();
                std::memcpy(
                    static_cast<std::byte*>(upload.mapped_) + offset, pixels.data(), pixels.size());
                image_addresses_.push_back(base + offset);
                offset += pixels.size();
            }
            if (staging.buffer_) {
                const VkBufferCopy copy{0, 0, bytes};
                BeginCommand();
                GetVulkanTraceApi().vk_cmd_copy_buffer_(
                    command_, staging.buffer_, page.buffer_, 1, &copy);
                FinishStorageTransfer();
            }
        }
    }

    /**
     * @brief Upload immutable software geometry once, keeping large discrete-GPU inputs local.
     * @param triangles Packed triangle positions.
     * @param nodes Linear BVH nodes.
     */
    void UploadSoftwareScene(
        std::span<const std::byte> triangles,
        std::span<const std::byte> nodes) {
        CheckStorageRange(triangles.size());
        CheckStorageRange(nodes.size());
        constexpr auto kStorage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (!discrete_ || triangles.empty() || nodes.empty() ||
            triangles.size() + nodes.size() < kStagingThreshold) {
            Upload(primitives_, triangles, kStorage);
            Upload(nodes_, nodes, kStorage);
            return;
        }
        VulkanTraceBuffer staging;
        try {
            constexpr auto kDestination = kStorage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            primitives_.Create(device_, memory_, triangles.size(), kDestination, false);
            nodes_.Create(device_, memory_, nodes.size(), kDestination, false);
            staging.Create(
                device_,
                memory_,
                triangles.size() + nodes.size(),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                true);
        } catch (const TraceException& error) {
            if (error.code_ == TraceError::DEVICE_LOST) {
                throw;
            }

            /*
             * Drop partial device-local allocations before attempting the mapped upload.
             */
            staging.Reset();
            primitives_.Reset();
            nodes_.Reset();
            Upload(primitives_, triangles, kStorage);
            Upload(nodes_, nodes, kStorage);
            return;
        }
        auto* mapped = static_cast<std::byte*>(staging.mapped_);
        std::memcpy(mapped, triangles.data(), triangles.size());
        std::memcpy(mapped + triangles.size(), nodes.data(), nodes.size());
        const VkBufferCopy triangleCopy{0, 0, triangles.size()};
        const VkBufferCopy nodeCopy{triangles.size(), 0, nodes.size()};
        BeginCommand();
        const auto& vk = GetVulkanTraceApi();
        vk.vk_cmd_copy_buffer_(command_, staging.buffer_, primitives_.buffer_, 1, &triangleCopy);
        vk.vk_cmd_copy_buffer_(command_, staging.buffer_, nodes_.buffer_, 1, &nodeCopy);
        FinishStorageTransfer();
    }

    /**
     * @brief Make uploaded scene words visible to the compute queue and release staging.
     */
    void FinishStorageTransfer() {
        VkMemoryBarrier readable{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        readable.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        readable.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        GetVulkanTraceApi().vk_cmd_pipeline_barrier_(
            command_,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0,
            1,
            &readable,
            0,
            nullptr,
            0,
            nullptr);
        EndCommand();
    }

    /**
     * @brief Build one bottom- or top-level acceleration structure and keep its storage alive.
     * @param geometry Triangle or instance geometry associated with the build.
     * @param count Primitive count in geometry.
     * @param type Bottom- or top-level structure type.
     * @param storage Persistent structure storage.
     * @param output Retained native structure.
     */
    void BuildStructure(
        const VkAccelerationStructureGeometryKHR& geometry,
        std::uint32_t                             count,
        VkAccelerationStructureTypeKHR            type,
        VulkanTraceBuffer&                        storage,
        VkAccelerationStructureKHR&               output) {
        const auto getSizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
            GetVulkanTraceApi().vk_get_device_proc_addr_(
                device_, "vkGetAccelerationStructureBuildSizesKHR"));
        const auto create = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
            GetVulkanTraceApi().vk_get_device_proc_addr_(
                device_, "vkCreateAccelerationStructureKHR"));
        const auto build = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
            GetVulkanTraceApi().vk_get_device_proc_addr_(
                device_, "vkCmdBuildAccelerationStructuresKHR"));
        if (!getSizes || !create || !build) {
            throw std::runtime_error("Vulkan acceleration structure entry points are missing");
        }
        VkPhysicalDeviceAccelerationStructurePropertiesKHR properties{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 deviceProperties{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &properties};
        const auto readProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            GetVulkanTraceApi().vk_get_instance_proc_addr_(
                instance_, "vkGetPhysicalDeviceProperties2"));
        if (!readProperties) {
            throw std::runtime_error("Vulkan acceleration structure properties are unavailable");
        }
        readProperties(physical_, &deviceProperties);
        const VkDeviceSize alignment = properties.minAccelerationStructureScratchOffsetAlignment;
        const auto         limit     = type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                                           ? properties.maxInstanceCount
                                           : properties.maxPrimitiveCount;
        if (count > limit || alignment == 0) {
            throw std::length_error("Trace geometry exceeds Vulkan acceleration structure limits");
        }
        VkAccelerationStructureBuildGeometryInfoKHR info{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type          = type;
        info.flags         = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.mode          = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        info.geometryCount = 1;
        info.pGeometries   = &geometry;
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        getSizes(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &count, &sizes);
        constexpr auto kAddress = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        storage.Create(
            device_,
            memory_,
            sizes.accelerationStructureSize,
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | kAddress,
            false);
        VkAccelerationStructureCreateInfoKHR createInfo{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        createInfo.buffer = storage.buffer_;
        createInfo.size   = sizes.accelerationStructureSize;
        createInfo.type   = type;
        RequireTraceVulkan(
            create(device_, &createInfo, nullptr, &output), "vkCreateAccelerationStructureKHR");
        VulkanTraceBuffer scratch;
        scratch.Create(
            device_,
            memory_,
            sizes.buildScratchSize + alignment,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | kAddress,
            false);
        info.dstAccelerationStructure = output;
        info.scratchData.deviceAddress =
            (scratch.Address(native_extensions_) + alignment - 1) & ~(alignment - 1);
        const VkAccelerationStructureBuildRangeInfoKHR buildRange{count, 0, 0, 0};
        const auto*                                    ranges = &buildRange;
        BeginCommand();
        build(command_, 1, &info, &ranges);
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        memory.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        GetVulkanTraceApi().vk_cmd_pipeline_barrier_(
            command_,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0,
            1,
            &memory,
            0,
            nullptr,
            0,
            nullptr);
        EndCommand();
    }

    /**
     * @brief Build and instance a single triangle BLAS with a stable primitive index order.
     * @param primitives World-space triangles.
     */
    void BuildScene(std::span<const TracePrimitive> primitives) {
        if (primitives.size() > UINT32_MAX / 3u) {
            throw std::length_error("Trace geometry exceeds Vulkan's 32-bit vertex index range");
        }
        destroy_structure_ = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
            GetVulkanTraceApi().vk_get_device_proc_addr_(
                device_, "vkDestroyAccelerationStructureKHR"));
        const auto address = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
            GetVulkanTraceApi().vk_get_device_proc_addr_(
                device_, "vkGetAccelerationStructureDeviceAddressKHR"));
        if (!destroy_structure_ || !address) {
            throw std::runtime_error("Vulkan acceleration structure entry points are missing");
        }
        constexpr auto kInput =
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VulkanTraceBuffer positions;
        Upload(positions, std::as_bytes(primitives), kInput);
        VkAccelerationStructureGeometryKHR geometry{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        geometry.flags        = VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto& triangles       = geometry.geometry.triangles;
        triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        triangles.vertexFormat             = VK_FORMAT_R32G32B32_SFLOAT;
        triangles.vertexData.deviceAddress = positions.Address(native_extensions_);
        triangles.vertexStride             = 16;
        triangles.maxVertex                = static_cast<std::uint32_t>(primitives.size() * 3 - 1);
        triangles.indexType                = VK_INDEX_TYPE_NONE_KHR;
        BuildStructure(
            geometry,
            static_cast<std::uint32_t>(primitives.size()),
            VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            bottom_storage_,
            bottom_);
        VkAccelerationStructureDeviceAddressInfoKHR info{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        info.accelerationStructure = bottom_;
        VkAccelerationStructureInstanceKHR instance{};
        instance.transform.matrix[0][0]     = instance.transform.matrix[1][1] =
            instance.transform.matrix[2][2] = 1;
        instance.mask                       = 0xff;
        instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        instance.accelerationStructureReference = address(device_, &info);
        VulkanTraceBuffer instances;
        Upload(instances, std::as_bytes(std::span{&instance, 1}), kInput);
        geometry.geometryType       = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        geometry.flags              = 0;
        geometry.geometry.instances = {
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
            nullptr,
            VK_FALSE,
            {instances.Address(native_extensions_)}};
        BuildStructure(
            geometry, 1, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, top_storage_, top_);
    }

    /**
     * @brief Create the compute pipeline and its descriptor set for the query mode.
     */
    void CreatePipeline() {
        std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
        const std::uint32_t                         count = native_ ? 3u : 4u;
        for (std::uint32_t i = 0; i < count; ++i) {
            bindings[i] = {
                i,
                native_ && i == 2 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
                                  : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                1,
                VK_SHADER_STAGE_COMPUTE_BIT,
                nullptr};
        }
        VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout.bindingCount = count;
        layout.pBindings    = bindings.data();
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_descriptor_set_layout_(
                device_, &layout, nullptr, &descriptor_layout_),
            "vkCreateDescriptorSetLayout");
        const VkPushConstantRange constants{
            VK_SHADER_STAGE_COMPUTE_BIT,
            0,
            path_features_ ? static_cast<std::uint32_t>(3 * sizeof(glm::uvec4))
                           : static_cast<std::uint32_t>(2 * sizeof(std::uint32_t))};
        VkPipelineLayoutCreateInfo pipelineLayout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipelineLayout.setLayoutCount         = 1;
        pipelineLayout.pSetLayouts            = &descriptor_layout_;
        pipelineLayout.pushConstantRangeCount = 1;
        pipelineLayout.pPushConstantRanges    = &constants;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_pipeline_layout_(
                device_, &pipelineLayout, nullptr, &pipeline_layout_),
            "vkCreatePipelineLayout");
        const std::array<VkDescriptorPoolSize, 2> sizes{
            {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, native_ ? 2u : 4u},
             {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1u}}
        };
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets       = 1;
        pool.poolSizeCount = native_ ? 2u : 1u;
        pool.pPoolSizes    = sizes.data();
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_descriptor_pool_(
                device_, &pool, nullptr, &descriptor_pool_),
            "vkCreateDescriptorPool");
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool     = descriptor_pool_;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts        = &descriptor_layout_;
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_allocate_descriptor_sets_(device_, &allocate, &descriptor_set_),
            "vkAllocateDescriptorSets");

        CreateShader();
    }

    /**
     * @brief Compile a traversal variant against the existing descriptor and pipeline layout.
     * @throws std::runtime_error If shader or pipeline creation fails.
     */
    void CreateShader() {
        std::span<const std::uint32_t> shader;
        if (path_features_.value_or(0) & kImageAddresses) {
            shader = native_ ? std::span<const std::uint32_t>{kTraceVulkanImagesNative}
                             : std::span<const std::uint32_t>{kTraceVulkanImagesSoftware};
        } else if (native_) {
            shader = path_features_ ? std::span<const std::uint32_t>{kTraceVulkanPathNative}
                                    : std::span<const std::uint32_t>{kTraceVulkanNative};
        } else {
            shader = path_features_ ? std::span<const std::uint32_t>{kTraceVulkanPathSoftware}
                                    : std::span<const std::uint32_t>{kTraceVulkanSoftware};
        }
        /*
         * Material rays and ambient occlusion share one traversal feature.
         * New directions, lengths and sample counts keep the same pipeline.
         */
        constexpr std::array<VkSpecializationMapEntry, 8> entries{
            {{0, 0, sizeof(VkBool32)},
             {1, sizeof(VkBool32), sizeof(VkBool32)},
             {2, 2 * sizeof(VkBool32), sizeof(VkBool32)},
             {3, 3 * sizeof(VkBool32), sizeof(VkBool32)},
             {4, 4 * sizeof(VkBool32), sizeof(VkBool32)},
             {5, 5 * sizeof(VkBool32), sizeof(VkBool32)},
             {6, 6 * sizeof(VkBool32), sizeof(VkBool32)},
             {7, 7 * sizeof(VkBool32), sizeof(VkBool32)}}
        };
        const auto                                 flags = path_features_.value_or(0u);
        const std::array<VkBool32, entries.size()> features{
            bool(flags & TraceDeviceScene::transmission_feature_),
            bool(flags & TraceDeviceScene::environment_feature_),
            bool(flags & TraceDeviceScene::sky_feature_),
            bool(flags & TraceDeviceScene::rect_light_feature_),
            bool(flags & TraceDeviceScene::color_map_feature_),
            bool(flags & TraceDeviceScene::closures_feature_),
            bool(flags & TraceDeviceScene::volume_scatter_feature_),
            bool(flags & TraceDeviceScene::occlusion_feature_)};
        const VkSpecializationInfo specialization{
            static_cast<std::uint32_t>(entries.size()),
            entries.data(),
            sizeof(features),
            features.data()};
        VkShaderModuleCreateInfo source{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        source.codeSize = shader.size_bytes();
        source.pCode    = shader.data();
        VkShaderModule module{};
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_create_shader_module_(device_, &source, nullptr, &module),
            "vkCreateShaderModule");
        VkComputePipelineCreateInfo compute{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        compute.stage = {
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            nullptr,
            0,
            VK_SHADER_STAGE_COMPUTE_BIT,
            module,
            "main",
            path_features_ ? &specialization : nullptr};
        compute.layout    = pipeline_layout_;
        const auto status = CreateComputePipeline(compute);
        GetVulkanTraceApi().vk_destroy_shader_module_(device_, module, nullptr);
        RequireTraceVulkan(status, "vkCreateComputePipelines");
    }

    /**
     * @brief Compile a device pipeline using the cache from earlier compatible render jobs.
     * @param compute Complete pipeline descriptor borrowed for compilation.
     * @return The Vulkan pipeline creation status.
     */
    VkResult CreateComputePipeline(const VkComputePipelineCreateInfo& compute) {
        const auto&                                   vk    = GetVulkanTraceApi();
        VkPipelineCache                               cache = VK_NULL_HANDLE;
        std::shared_ptr<const std::vector<std::byte>> binary;
        if (path_features_) {
            /**
             * Reserve a separate bit for traversal. Bit three selects area lights.
             */
            cache_key_.variant_ = *path_features_ | (native_ ? 1u << 7 : 0u);
            binary              = TracePipelineBinary(cache_key_);
            VkPipelineCacheCreateInfo create{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
            if (binary) {
                create.initialDataSize = binary->size();
                create.pInitialData    = binary->data();
            }
            if (vk.vk_create_pipeline_cache_(device_, &create, nullptr, &cache) != VK_SUCCESS) {
                cache = VK_NULL_HANDLE;
            }
        }
        const auto status =
            vk.vk_create_compute_pipelines_(device_, cache, 1, &compute, nullptr, &pipeline_);
        if (cache) {
            if (!binary && status == VK_SUCCESS) {
                SaveTracePipelineBinary(device_, cache, cache_key_);
            }
            vk.vk_destroy_pipeline_cache_(device_, cache, nullptr);
        }
        return status;
    }

    /**
     * @brief Rebind storage after the persistent input and output buffers grow.
     */
    void UpdateBindings() {
        std::array<VkDescriptorBufferInfo, 4> buffers{
            {{path_features_ ? path_data_.buffer_ : rays_.buffer_, 0, VK_WHOLE_SIZE},
             {hits_.buffer_, 0, VK_WHOLE_SIZE},
             {nodes_.buffer_, 0, VK_WHOLE_SIZE},
             {primitives_.buffer_, 0, VK_WHOLE_SIZE}}
        };
        VkWriteDescriptorSetAccelerationStructureKHR acceleration{
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR, nullptr, 1, &top_};
        std::array<VkWriteDescriptorSet, 4> writes{};
        const auto                          count = native_ ? 3u : 4u;
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto nativeBinding  = native_ && i == 2;
            writes[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].pNext           = nativeBinding ? &acceleration : nullptr;
            writes[i].dstSet          = descriptor_set_;
            writes[i].dstBinding      = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = nativeBinding ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
                                                     : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo    = nativeBinding ? nullptr : &buffers[i];
        }
        GetVulkanTraceApi().vk_update_descriptor_sets_(device_, count, writes.data(), 0, nullptr);
    }

    /**
     * @brief Owned Vulkan instance and device, and associated compute queue configuration.
     */
    VkInstance                         instance_{};
    VkPhysicalDevice                   physical_{};
    VkDevice                           device_{};
    VkQueue                            queue_{};
    VkPhysicalDeviceMemoryProperties   memory_{};
    std::vector<VkExtensionProperties> extensions_;
    std::uint32_t                      family_{};

    /**
     * @brief Retained submission primitives and compute descriptor pipeline.
     */
    VkCommandPool         pool_{};
    VkCommandBuffer       command_{};
    VkFence               fence_{};
    VkDescriptorSetLayout descriptor_layout_{};
    VkDescriptorPool      descriptor_pool_{};
    VkDescriptorSet       descriptor_set_{};
    VkPipelineLayout      pipeline_layout_{};
    VkPipeline            pipeline_{};
    VulkanTraceCacheKey   cache_key_;

    /**
     * @brief Software query storage and optional native structure inputs.
     */
    VulkanTraceBuffer nodes_, primitives_, rays_, hits_, path_data_, bottom_storage_, top_storage_;
    VkAccelerationStructureKHR            bottom_{}, top_{};
    PFN_vkDestroyAccelerationStructureKHR destroy_structure_{};

    /**
     * @brief Mode flags and software BVH node count copied to each dispatch.
     */
    bool          native_{}, empty_{}, discrete_{}, native_extensions_{};
    std::uint32_t node_count_{}, storage_limit_{};
    std::uint32_t instance_version_{VK_API_VERSION_1_0};

    /**
     * @brief Immutable controls and specialization for the tile pipeline.
     */
    std::optional<unsigned> path_features_;

    /**
     * @brief Retained texel pages and slot addresses valid until the image owners change.
     */
    std::deque<VulkanTraceBuffer> image_pages_;
    std::vector<VkDeviceAddress>  image_addresses_;

    /**
     * @brief Current table word offset, frame controls and active emitter count.
     */
    std::uint32_t image_table_word_{};
    glm::uvec4    frame_{};
    unsigned      light_count_{};
};

}  // namespace

/**
 * @brief Initialize one Vulkan integrator with immutable scene resources.
 * @param primitives World-space triangles in hit order.
 * @param packed Material records and any image owners required for indirect reads.
 * @param options Frame size, sample seed and maximum bounce count.
 * @param nodes Software BVH, unused when native traversal is enabled.
 * @param native Use a hardware acceleration structure.
 * @param deviceIndex Adapter index from the Vulkan device inventory.
 * @param stop Cancellation observed before dispatch.
 * @return Renderer retaining the device, or an empty function on cancellation.
 * @throws std::runtime_error When the selected device cannot prepare this scene.
 */
TraceTileRenderer MakeVulkanPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        deviceIndex,
    TraceStopToken                  stop) {
    if (stop.stop_requested()) {
        return {};
    }
    auto           device = std::make_shared<VulkanTraceDevice>();
    const unsigned flags =
        packed.shader_features_ | (packed.images_.empty() ? 0u : kImageAddresses);
    device->Initialize(primitives, nodes, native, deviceIndex, flags);
    if (stop.stop_requested()) {
        return {};
    }
    device->UploadPathScene(packed, options);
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
            [device](const TraceSceneUpdate& changes) { return device->UpdatePathScene(changes); }};
}

/**
 * @brief Initialize the Vulkan adapter and retain it through the query callable.
 * @param primitives Scene triangles.
 * @param nodes Software acceleration tree.
 * @param native Require hardware triangle queries.
 * @param deviceIndex Index returned by Vulkan device discovery.
 * @return Batch intersection callable.
 */
TraceQueries MakeVulkanTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        deviceIndex) {
    auto device = std::make_shared<VulkanTraceDevice>();
    device->Initialize(primitives, nodes, native, deviceIndex);
    return [device = std::move(device)](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        device->Query(rays, hits);
    };
}

/**
 * @brief Probe the optional Vulkan loader and enumerate compatible GPUs.
 * @param native Require the native ray-query feature tier.
 * @return Compatible adapters in raw Vulkan enumeration order.
 */
std::vector<TraceDeviceInfo> ListVulkanTraceDevices(bool native) {
    VulkanTraceDevice device;
    return device.List(native);
}

}  // namespace XOS::Nerion::Detail
