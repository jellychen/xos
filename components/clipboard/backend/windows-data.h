/**
 * @file windows-data.h
 * @brief Shares Win32 clipboard formats between clipboard updates and OLE drag data.
 */

#ifndef XOS_CLIPBOARD_WINDOWS_DATA_H
#define XOS_CLIPBOARD_WINDOWS_DATA_H

#include "native.h"

#include <windows.h>

#include <memory>
#include <type_traits>

namespace XOS::Clipboard::Detail {

/**
 * @brief Movable memory held by the producer until the operating system takes ownership.
 */
using GlobalMemory = std::unique_ptr<std::remove_pointer_t<HGLOBAL>, decltype(&GlobalFree)>;

/**
 * @brief Prepared Windows memory objects indexed by their native format identifiers.
 */
using WindowsFormats = std::vector<std::pair<UINT, GlobalMemory>>;

/**
 * @brief Prepare local native representations before publishing or starting a drag.
 * @param data Borrowed portable MIME data.
 * @return Owned native memory objects or a conversion error.
 */
[[nodiscard]] Common::Result<WindowsFormats, std::error_code> PrepareWindowsFormats(
    const Data& data);

/**
 * @brief Resolve a native clipboard identifier to its public MIME name.
 * @param format Native clipboard format.
 * @return Portable MIME name or an empty name when unavailable.
 */
[[nodiscard]] std::string WindowsMime(UINT format);

/**
 * @brief Read one owned-by-caller Windows memory object into a portable item.
 * @param format Native format identifier for the object.
 * @param memory Borrowed memory object.
 * @param mime Portable name resolved from the native format.
 * @param destination Item receiving this representation.
 * @return Success or a size or conversion error.
 */
[[nodiscard]] std::error_code
ReadWindowsFormat(UINT format, HGLOBAL memory, std::string_view mime, Data& destination);

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_WINDOWS_DATA_H
