/**
 * @file observation.h
 * @brief Disconnect a UI-thread subscription when its owner releases the observation handle.
 */

#ifndef XOS_UI_VIEW_MODEL_OBSERVATION_H
#define XOS_UI_VIEW_MODEL_OBSERVATION_H

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::UI {

/**
 * @brief Own a UI-thread subscription. Destroying or resetting the handle disconnects it.
 */
class Observation final {
public:

    /**
     * @brief Use the default initial state of the observation.
     */
    Observation() = default;

    /**
     * @brief Initialize the observation with the supplied slot.
     * @param slot Slot within the current collection.
     */
    explicit Observation(std::shared_ptr<void> slot) : slot_(std::move(slot)) {
    }

    /**
     * @brief Use the default initial state of the observation.
     */
    Observation(Observation&&) noexcept = default;

    /**
     * @brief Replace the state of this instance with the supplied state.
     * @return A reference to this instance.
     */
    Observation& operator=(Observation&&) noexcept = default;

    /**
     * @brief Release the active registration and detach the listener.
     */
    void Reset() noexcept {
        slot_.reset();
    }

    explicit operator bool() const noexcept {
        return static_cast<bool>(slot_);
    }

private:

    /**
     * @brief Shared slot retained while the observation needs it.
     */
    std::shared_ptr<void> slot_;
};

}

#include "observers.h"

#endif  // XOS_UI_VIEW_MODEL_OBSERVATION_H
