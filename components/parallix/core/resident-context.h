/**
 * @file resident-context.h
 * @brief Serialize operations on resident arrays and retire asynchronous work in order.
 */

#ifndef PARALLIX_CORE_RESIDENT_CONTEXT_H
#define PARALLIX_CORE_RESIDENT_CONTEXT_H

#include "array-traffic.h"

#include <memory>
#include <span>
#include <deque>
#include <functional>
#include <mutex>

namespace XOS::Parallix {
class View;
}

namespace XOS::Parallix::Detail {

struct Invocation;

/**
 * @brief Queue state shared only by copies of one Computer and its live arrays.
 */
struct ResidentContext {
    /**
     * @brief Protect submissions and host access to the same device storage.
     */
    std::mutex mutex_;

    /**
     * @brief Native executor retained for device-side copies after the computer is gone.
     */
    std::function<void(std::span<const Invocation>, std::uint32_t)> submit_;

    /**
     * @brief Queue a logical copy between two distinct resident allocations.
     * @param source Validated input layout.
     * @param target Equal-sized destination with no repeated indices.
     * @throws std::runtime_error On device failure.
     */
    void Copy(const View& source, const View& target);

    /**
     * @brief Native allocator installed once during device initialization.
     */
    std::function<std::shared_ptr<void>(std::size_t, std::span<float>&)> allocate_;

    /**
     * @brief Optional explicit upload for device-only storage.
     */
    std::function<void(void*, std::span<const float>)> write_;

    /**
     * @brief Optional explicit download for device-only storage.
     */
    std::function<void(void*, std::span<float>)> read_;

    /**
     * @brief Whether the native allocator guarantees initial zero contents.
     */
    bool zero_initialized_ = false;

    /**
     * @brief Array transfer counters guarded by the submission mutex.
     */
    ArrayTraffic traffic_;

    /**
     * @brief One completion check per pending submission. True requests a blocking wait.
     */
    std::deque<std::function<bool(bool)>> pending_;

    /**
     * @brief Remove finished work in queue order while holding the context lock.
     * @param wait Wait for every submission instead of polling completed ones.
     * @throws std::runtime_error On a deferred device error.
     */
    void Retire(bool wait);

    /**
     * @brief Drain native work before destroying retained queue resources.
     */
    ~ResidentContext();
};

}  // namespace XOS::Parallix::Detail

#endif
