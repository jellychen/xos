/**
 * @file backend.cc
 * @brief Identifies the selected platform backend.
 */

#include "../../system.h"

#ifndef __wasi__
#error "The WASI backend requires a compiler targeting WASI."
#endif

namespace XOS::OS {

/**
 * @brief Report the backend selected for this target.
 * @return Lowercase backend directory name.
 */
std::string_view GetBackend() noexcept {
    return "wasi";
}

}  // namespace XOS::OS
