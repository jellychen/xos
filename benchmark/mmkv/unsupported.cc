/**
 * @file unsupported.cc
 * @brief Verifies the dependency-free MMKV capability query.
 */

#include <components/mmkv/mmkv.h>

/**
 * @brief Check that the query-only target reports no persistent storage.
 * @return Zero on success, one on an incorrect capability report.
 */
int main() {
    return XOS::MMKV::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED ? 0 : 1;
}
