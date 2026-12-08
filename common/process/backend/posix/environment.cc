/**
 * @file environment.cc
 * @brief Borrows the process environment exposed by the POSIX C runtime.
 */

#include "native-child.h"

extern char** environ;

namespace XOS::Common::Detail {

/**
 * @brief Access the current process environment for a child launch.
 * @return Borrowed pointer array, which may be null.
 */
char** GetNativeProcessEnvironment() noexcept {
    return environ;
}

}  // namespace XOS::Common::Detail
