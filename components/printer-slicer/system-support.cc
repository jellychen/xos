/**
 * @file
 * @brief Reports the implementation selected by target compiler and library checks.
 */

#include "system-support.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Queries build support independently of the host OS and printer connection.
 * @return Whether in-memory slicing and G-code generation are implemented.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(PRINTER_SLICER_UNSUPPORTED)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}
