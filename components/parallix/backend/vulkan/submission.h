/**
 * @file submission.h
 * @brief Retain Vulkan resources and completion state for one queued submission.
 */

#ifndef PARALLIX_BACKEND_VULKAN_SUBMISSION_H
#define PARALLIX_BACKEND_VULKAN_SUBMISSION_H

#include "program.h"

#include <optional>
#include <vector>

namespace XOS::Parallix::Vulkan {

/**
 * @brief Own the resources in destruction order until the GPU completes this submission.
 */
struct Submission {
    /**
     * @brief Retain the logical device until all children have been released.
     */
    std::shared_ptr<vk::raii::Device> owner_;

    /**
     * @brief Pipeline references independent of program cache eviction.
     */
    std::vector<std::shared_ptr<Program>> programs_;

    /**
     * @brief Resident arrays and dedicated buffers borrowed by descriptor sets.
     */
    std::vector<std::shared_ptr<Storage>> storage_;

    /**
     * @brief Private argument arena protected from writes by later submissions.
     */
    std::optional<Storage> arguments_;

    /**
     * @brief Descriptor allocator destroyed after its descriptor sets.
     */
    vk::raii::DescriptorPool pool_{nullptr};

    /**
     * @brief Descriptor sets for each graph step.
     */
    std::vector<std::vector<vk::raii::DescriptorSet>> sets_;

    /**
     * @brief Command allocator destroyed after its command buffers.
     */
    vk::raii::CommandPool commands_{nullptr};

    /**
     * @brief Recorded primary commands for this batch.
     */
    std::vector<vk::raii::CommandBuffer> list_;

    /**
     * @brief Completion signal for just this submission.
     */
    vk::raii::Fence fence_{nullptr};

    /**
     * @brief True between successful submission and confirmed completion.
     */
    bool pending_ = false;

    /**
     * @brief Poll or await the fence protecting the submission.
     * @param wait Block until completion when true.
     * @return True if resources can be reclaimed.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] bool Finish(bool wait);

    /**
     * @brief Drain unfinished work if the computer was released without a final read.
     */
    ~Submission();
};

}  // namespace XOS::Parallix::Vulkan

#endif
