/**
 * @file environment.cc
 * @brief Borrows the process environment via the macOS C runtime accessor.
 */

#include "../posix/native-child.h"

#include <crt_externs.h>

namespace XOS::Common::Detail {

/**
 * @brief Access the executable's environment through the Darwin runtime.
 * @return Borrowed pointer array, which may be null.
 */
char** GetNativeProcessEnvironment() noexcept {
    return *_NSGetEnviron();
}

}  // namespace XOS::Common::Detail
