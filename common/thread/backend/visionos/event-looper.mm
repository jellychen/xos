/**
 * @file event-looper.mm
 * @brief Selects the shared Core Foundation event loop adapter for visionOS.
 */

#include "../event-looper-backend.h"

namespace XOS::Common::Detail {

/**
 * @brief Create the adapter on the calling visionOS thread's run loop.
 * @param mode Whether the system frameworks or the caller pump native events.
 * @param capacity Maximum pending tasks.
 * @return Owned backend with a native task source and timer.
 */
std::unique_ptr<EventLooperBackend> CreateNativeEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity) {
    return CreateAppleEventLooper(mode, capacity);
}

}  // namespace XOS::Common::Detail
