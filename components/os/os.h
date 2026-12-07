/**
 * @file os.h
 * @brief Collects native system operations.
 */

#ifndef NXR_OS_OS_H
#define NXR_OS_OS_H

#include "system-support.h"
#include "capability.h"
#include "configuration.h"
#include "descriptor.h"
#include "descriptor-options.h"
#include "directory-descriptor.h"
#include "environment.h"
#include "filesystem.h"
#include "identity.h"
#include "metadata.h"
#include "port-usage.h"
#include "process.h"
#include "system.h"
#include "system-preferences.h"

namespace XOS::OS {

/**
 * @brief Reuses host path operations corresponding to Python os.path.
 */
namespace Path = XOS::Common::Path;

/**
 * @brief Delete a filesystem entry by name (Python os.remove).
 * @param path Filesystem entry to unlink.
 * @return Success or an error.
 */
[[nodiscard]] inline Result<void> Remove(Path::PathView path) {
    return Unlink(path);
}

}  // namespace XOS::OS

#endif  // NXR_OS_OS_H
