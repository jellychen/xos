/**
 * @file sensor-info.cc
 * @brief Interprets published sensor capabilities.
 */

#include "sensor-info.h"

#include <algorithm>

namespace XOS::Sensors {

/**
 * @brief Looks up a known capability.
 * @param feature Capability to check.
 * @return True if advertised by this descriptor.
 */
bool SensorInfo::Supports(Feature feature) const noexcept {
    if (feature == Feature::FIELD_OF_VIEW) {
        return field_of_view_.has_value();
    }
    return std::ranges::find(features_, feature) != features_.end();
}

}  // namespace XOS::Sensors
