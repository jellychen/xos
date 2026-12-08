/**
 * @file sample-queue.h
 * @brief Defines a bounded handoff from native callbacks to a sensor reader.
 */

#ifndef XOS_SENSORS_BACKEND_SAMPLE_QUEUE_H
#define XOS_SENSORS_BACKEND_SAMPLE_QUEUE_H

#include "../reader.h"

#include <mutex>
#include <vector>

namespace XOS::Sensors::Detail {

/**
 * @brief Receives native samples on any thread and retains the newest bounded set.
 * @details Native callbacks can share ownership of the queue independently of the reader.
 */
class SampleQueue final {
public:

    /**
     * @brief Preallocates all queue slots before native delivery starts.
     * @param capacity Maximum queued readings, strictly positive.
     */
    explicit SampleQueue(std::size_t capacity);

    /**
     * @brief Enqueues a reading, dropping the oldest if full.
     * @param reading Sample moved into a preallocated slot.
     */
    void Push(Reading&& reading);

    /**
     * @brief Publishes a stream error.
     * @param error The first terminal failure reported by the native callback.
     */
    void Fail(Error error);

    /**
     * @brief Consumes one sample or the stream error.
     * @return Pending error, sample in arrival order, or an empty queue.
     */
    [[nodiscard]] Result<std::optional<Reading>> Poll();

private:

    /**
     * @brief Lock protecting read index, pending count, slots and first native error.
     */
    std::mutex           mutex_;
    std::vector<Reading> slots_;
    std::size_t          index_ = 0;
    std::size_t          count_ = 0;
    std::optional<Error> error_;
};

}  // namespace XOS::Sensors::Detail

#endif
