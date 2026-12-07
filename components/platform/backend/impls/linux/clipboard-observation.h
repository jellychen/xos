/**
 * @file clipboard-observation.h
 * @brief Declares Linux clipboard revision and local X11 observation helpers.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_CLIPBOARD_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_LINUX_CLIPBOARD_OBSERVATION_H

#include "../../peripheral-native.h"

namespace XOS::Platform::Internal {

/**
 * @brief Checks whether the local X11 clipboard observer can be loaded.
 * @return True when the session and XFixes client entry points are available.
 */
bool HasLinuxClipboardObservation();

/**
 * @brief Reads X11 clipboard metadata without requesting selection contents.
 * @return A revision when a local X11 connection is available, or an empty value.
 */
std::optional<ClipboardStatus> ReadX11ClipboardStatus();

/**
 * @brief Probes status availability through native or helper metadata.
 * @return Availability of clipboard observation in the current session.
 */
Availability LinuxClipboardStatusAvailability();

/**
 * @brief Reads the process-local revision shared by native observation and fallback sampling.
 * @return Opaque revision of the most recent observation.
 */
ClipboardStatus LinuxClipboardRevision();

/**
 * @brief Records a clipboard change without storing its contents.
 * @return The updated process-local revision.
 */
ClipboardStatus AdvanceLinuxClipboardRevision();

/**
 * @brief Checks availability of the writer independently of clipboard read access.
 * @return Availability of the writer in the current Linux desktop.
 */
Availability LinuxClipboardWriteAvailability();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_CLIPBOARD_OBSERVATION_H
