/**
 * @file host.cc
 * @brief Reports unsupported mount targets for the configured host driver.
 */

#include "../platform.h"

namespace XOS::Strata::Platform {

/**
 * @brief Report compiled mount support independently of runtime driver availability.
 * @return Driver features compiled into this build.
 */
Features Capabilities() noexcept {
    return {};
}

}
