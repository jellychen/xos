/**
 * @file fixture.cc
 * @brief Provides a native plugin with a single exported XCOM entry point.
 */

#include "counter-object.h"

/**
 * @brief Publish the counter's generated descriptor for a compatible host.
 * @return Module descriptor with static storage.
 */
XCOM_MODULE_ENTRY(void) XCOM_NOEXCEPT {
    return &XOS::Xcom::Test::kCounterDescriptor;
}
