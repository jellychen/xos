/**
 * @file audio-task.cc
 * @brief Provides the shared worker queue for asynchronous audio file operations.
 */

#include "audio-task.h"
#include <net/protocol/http/http-downloader.h>

namespace XOS::Detail {

/**
 * @brief Initialize the shared executor only when a background operation is submitted.
 * @return Executor separate from real-time mixing and progressive stream decoders.
 */
XOS::Common::TaskRunner& AudioTasks() {
    // Bound concurrent transcodes and metadata operations independently of playback.
    static XOS::Common::TaskRunner tasks(2, 32);
    return tasks;
}

/**
 * @brief Lazily create the session for Net-backed audio jobs.
 * @return Net client shared by the audio job queue.
 */
Net::HttpDownloader& AudioNet() {
    static Net::HttpDownloader downloader;
    return downloader;
}

/**
 * @brief Provide a bounded media queue that drains before its HTTP session is destroyed.
 * @return Executor for background URL operations.
 */
XOS::Common::TaskRunner& NetworkAudioTasks() {
    static_cast<void>(AudioNet());
    static XOS::Common::TaskRunner tasks(2, 32);
    return tasks;
}

}  // namespace XOS::Detail
