/**
 * @file submission.h
 * @brief Retain native Level Zero command resources until their fence signals.
 */

#ifndef PARALLIX_BACKEND_LEVEL_ZERO_SUBMISSION_H
#define PARALLIX_BACKEND_LEVEL_ZERO_SUBMISSION_H

#include <cstddef>
#include <memory>
#include <type_traits>
#include <vector>

#include <level_zero/ze_api.h>

namespace XOS::Parallix::LevelZero {

/**
 * @brief Own a single Level Zero reference until its final host user releases it.
 */
template <typename Handle>
using Owner = std::shared_ptr<std::remove_pointer_t<Handle>>;

/**
 * @brief Own asynchronous resources in reverse destruction order, without retaining a Computer.
 */
struct Submission {
    /**
     * @brief Command queue retained together with its native context.
     */
    Owner<ze_command_queue_handle_t> queue_;

    /**
     * @brief Stable upload sources for borrowed tables and packed arguments.
     */
    std::vector<std::vector<std::byte>> uploads_;

    /**
     * @brief Native storage, shared with user arrays when bound directly.
     */
    std::vector<Owner<void*>> buffers_;

    /**
     * @brief Keep every module loaded until all its kernels have been destroyed.
     */
    std::vector<Owner<ze_module_handle_t>> modules_;

    /**
     * @brief Per-dispatch kernel argument state.
     */
    std::vector<Owner<ze_kernel_handle_t>> entries_;

    /**
     * @brief Closed command list referencing these kernels and buffers.
     */
    Owner<ze_command_list_handle_t> commands_;

    /**
     * @brief One completion fence for the whole batch.
     */
    Owner<ze_fence_handle_t> fence_;
};

}  // namespace XOS::Parallix::LevelZero

#endif
