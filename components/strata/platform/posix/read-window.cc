/**
 * @file read-window.cc
 * @brief Page-aligned POSIX mapping of an existing file without reopening it.
 */

#include "../read-window.h"

#include <algorithm>

#include <sys/mman.h>
#include <unistd.h>

namespace XOS::Strata::Platform {

/**
 * @brief Map only verified bytes using the native alignment requirement.
 * @param handle Borrowed file descriptor.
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
    static const long alignment = sysconf(_SC_PAGESIZE);
    if (alignment <= 0) {
        return false;
    }
    const auto start  = offset - offset % alignment;
    const auto length = std::min(limit_, size - start);
    if (length < offset - start + count) {
        return false;
    }
    if (static_cast<off_t>(start) != start) {
        return false;
    }
    auto* view = mmap(
        nullptr,
        static_cast<std::size_t>(length),
        PROT_READ,
        MAP_SHARED,
        static_cast<int>(handle),
        static_cast<off_t>(start));
    if (view == MAP_FAILED) {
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
    if (address_ && munmap(address_, static_cast<std::size_t>(length_)) != 0) {
        return false;
    }
    address_ = nullptr;
    length_  = 0;
    return true;
}

}
