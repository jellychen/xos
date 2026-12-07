/**
 * @file audio-task.h
 * @brief Dispatches bounded audio file operations off the caller's thread.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_TASK_H
#define NXR_COMPONENTS_AUDIO_AUDIO_TASK_H

#include "../../common/thread/task-runner.h"

#include <future>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Net {

class HttpDownloader;

}  // namespace Net

namespace XOS::Detail {

/**
 * @brief Access the shared workers for background metadata and file operations.
 * @return A bounded task runner owned by this component.
 */
XOS::Common::TaskRunner& AudioTasks();

/**
 * @brief Access the Net session used by default background URL operations.
 * @return Session shared by the network audio workers.
 */
Net::HttpDownloader& AudioNet();

/**
 * @brief Access the bounded queue for background URL operations.
 * @return Executor independent of local conversions.
 */
XOS::Common::TaskRunner& NetworkAudioTasks();

/**
 * @brief Submit a callable and report its result without blocking on future destruction.
 * @tparam Work A no-argument callable owning its input values.
 * @param work Task moved onto the audio worker queue.
 * @param tasks Worker queue that accepts the operation.
 * @return A future that receives the return value or exception from the worker.
 * @throws std::runtime_error If the pending work queue is full.
 */
template <class Work>
[[nodiscard]] auto RunAudioTask(Work work, XOS::Common::TaskRunner& tasks = AudioTasks()) {
    // A packaged task keeps the caller's future independent of the worker's join lifetime.
    std::packaged_task<std::invoke_result_t<Work>()> task(std::move(work));
    auto                                             result = task.get_future();
    if (!tasks.TryPost(
            XOS::Common::TaskRunner::Task([task = std::move(task)]() mutable { task(); }))) {
        throw std::runtime_error("Background audio task queue is full");
    }
    return result;
}

}  // namespace XOS::Detail

#endif
