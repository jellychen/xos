/**
 * @file read-window.cc
 * @brief Windows allocation-granularity views of an existing file.
 */

#include "../read-window.h"

#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Strata::Platform {

/**
 * @brief Map only verified bytes using the native alignment requirement.
 * @param handle Borrowed file handle.
 * @param offset First requested physical byte.
 * @param count Required bytes.
 * @param size Host file size while holding exclusive access.
 * @return True if the entire request fits this new view.
 */
bool ReadWindow::Map(
    std::intptr_t handle,
    std::int64_t  offset,
    int           count,
    std::int64_t  size) noexcept {
    if (address_ || handle == -1 || offset < 0 || count <= 0 || size < count ||
        offset > size - count) {
        return false;
    }
    static const auto alignment = [] {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwAllocationGranularity;
    }();
    if (alignment <= 0) {
        return false;
    }
    const auto start  = offset - offset % alignment;
    const auto length = std::min(limit_, size - start);
    if (length < offset - start + count) {
        return false;
    }
    auto mapping =
        CreateFileMappingW(reinterpret_cast<HANDLE>(handle), nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping) {
        return false;
    }
    auto* view = MapViewOfFile(
        mapping,
        FILE_MAP_READ,
        static_cast<DWORD>(start >> 32),
        static_cast<DWORD>(start),
        static_cast<SIZE_T>(length));
    CloseHandle(mapping);
    if (!view) {
        return false;
    }
    address_ = view;
    offset_  = start;
    length_  = length;
    return true;
}

/**
 * @brief Stop using the mapped range before a file mutation.
 * @return False if the OS retained the view.
 */
bool ReadWindow::Release() noexcept {
    if (address_ && !UnmapViewOfFile(address_)) {
        return false;
    }
    address_ = nullptr;
    length_  = 0;
    return true;
}

}
