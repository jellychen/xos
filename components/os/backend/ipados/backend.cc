/**
 * @file backend.cc
 * @brief Identifies an SDK built specifically for iPadOS.
 */

#include "../../system.h"

namespace XOS::OS {

/**
 * @brief Report the backend selected for this target.
 * @return Lowercase backend directory name.
 */
std::string_view GetBackend() noexcept {
    return "ipados";
}

}  // namespace XOS::OS
