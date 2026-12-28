/**
 * @file program.h
 * @brief Retain Vulkan pipelines until the last in-flight dispatch completes.
 */

#ifndef PARALLIX_BACKEND_VULKAN_PROGRAM_H
#define PARALLIX_BACKEND_VULKAN_PROGRAM_H

#include "storage.h"

namespace XOS::Parallix::Vulkan {

/**
 * @brief Keep the device alive through destruction of cached pipeline resources.
 */
class Program final {
public:

    /**
     * @brief Device owning the layout and pipeline.
     */
    std::shared_ptr<vk::raii::Device> owner_;

    /**
     * @brief Binding declarations shared by the pipeline and each fresh set.
     */
    vk::raii::DescriptorSetLayout layout_{nullptr};

    /**
     * @brief Interface retained for descriptor binding.
     */
    vk::raii::PipelineLayout pipeline_layout_{nullptr};

    /**
     * @brief Compute entry point specialized to the device.
     */
    vk::raii::Pipeline pipeline_{nullptr};
};

}  // namespace XOS::Parallix::Vulkan

#endif
