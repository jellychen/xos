/**
 * @file backend.cc
 * @brief Identifies the selected platform backend.
 */

#include "../../system.h"

#ifndef __EMSCRIPTEN__
#error "The Emscripten backend requires a compiler targeting Emscripten."
#endif

namespace XOS::OS {

/**
 * @brief Report the backend selected for this target.
 * @return Lowercase backend directory name.
 */
std::string_view GetBackend() noexcept {
    return "emscripten";
}

}  // namespace XOS::OS
