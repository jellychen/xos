/**
 * @file fixture.cc
 * @brief Provides a native plugin with a single exported XCOM entry point.
 */

#include "counter-object.h"

/**
 * @brief Publish the counter's generated descriptor for a compatible host.
 * @param abiVersion ABI requested by the host.
 * @return Descriptor or null for an incompatible ABI.
 */
XCOM_MODULE_ENTRY(uint32_t abiVersion) XCOM_NOEXCEPT {
    return abiVersion == XCOM_ABI_VERSION ? &XOS::Xcom::Test::kCounterDescriptor : nullptr;
}
