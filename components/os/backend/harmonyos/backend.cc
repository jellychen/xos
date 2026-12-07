/**
 * @file backend.cc
 * @brief Identifies the selected platform backend.
 */

#include "../../system.h"

namespace XOS::OS {

/**
 * @brief Report the backend selected for this target.
 * @return Lowercase backend directory name.
 */
std::string_view GetBackend() noexcept {
    return "harmonyos";
}

}  // namespace XOS::OS
