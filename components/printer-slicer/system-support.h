/**
 * @file
 * @brief Exposes the linked slicer's platform capability without accessing hardware.
 */

#ifndef PRINTER_SLICER_SYSTEM_SUPPORT_H
#define PRINTER_SLICER_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Queries the linked implementation without starting a job or probing a printer.
 * @return SUPPORTED for serial and parallel slicing, UNSUPPORTED for a stub build.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}

#endif
