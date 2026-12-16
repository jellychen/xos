/**
 * @file dokan-mount.cc
 * @brief Run the Windows drive loop with the installed system Dokany 2 runtime.
 */

#include "dokan-mount.h"

#ifdef STRATA_HAS_DOKAN

#include "../platform.h"

#include <algorithm>
#include <cerrno>
#include <climits>

namespace XOS::Strata::Platform {
namespace {

/**
 * @brief One process-wide Dokany initialization shared by concurrent volumes.
 */
struct Runtime {
    /**
     * @brief Serializes loader ownership, never held across the mount loop.
     */
    std::mutex mutex_;
    unsigned   users_   = 0;
    HMODULE    library_ = nullptr;

    /**
     * @brief Typed entry points loaded exclusively from the Windows system directory.
     */
    decltype(&DokanInit)             init_     = nullptr;
    decltype(&DokanShutdown)         shutdown_ = nullptr;
    decltype(&DokanVersion)          version_  = nullptr;
    decltype(&DokanDriverVersion)    driver_   = nullptr;
    decltype(&DokanMain)             main_     = nullptr;
    decltype(&DokanRemoveMountPoint) remove_   = nullptr;
};

Runtime runtime;

/**
 * @brief Look up a function using the exact SDK calling convention.
 * @param address Destination function pointer.
 * @param name Exported C function name.
 * @return True if the export exists.
 */
template <class Function>
bool Resolve(Function& address, const char* name) {
    address = reinterpret_cast<Function>(GetProcAddress(runtime.library_, name));
    return address != nullptr;
}

/**
 * @brief Acquire a compatible library and check the installed driver separately.
 * @return Zero on success or minus one with errno set.
 */
int Acquire() {
    std::lock_guard lock(runtime.mutex_);
    if (runtime.users_) {
        ++runtime.users_;
        return 0;
    }

    runtime.library_ = LoadLibraryExW(L"dokan2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (runtime.library_ && Resolve(runtime.init_, "DokanInit") &&
        Resolve(runtime.shutdown_, "DokanShutdown") && Resolve(runtime.main_, "DokanMain") &&
        Resolve(runtime.remove_, "DokanRemoveMountPoint") &&
        Resolve(runtime.version_, "DokanVersion") &&
        Resolve(runtime.driver_, "DokanDriverVersion") && runtime.version_() >= DOKAN_VERSION) {
        runtime.init_();
        /*
         * The kernel protocol version is independent of the user API version.
         * DokanMain performs the library/driver handshake on every mount.
         */
        if (runtime.driver_() != 0) {
            runtime.users_ = 1;
            return 0;
        }
        runtime.shutdown_();
    }
    if (runtime.library_) {
        FreeLibrary(runtime.library_);
        runtime.library_ = nullptr;
    }
    errno = ENOTSUP;
    return -1;
}

/**
 * @brief Release the runtime only after the last callback of the last volume.
 */
void Release() {
    std::lock_guard lock(runtime.mutex_);
    if (--runtime.users_ == 0) {
        runtime.shutdown_();
        FreeLibrary(runtime.library_);
        runtime.library_ = nullptr;
    }
}

/**
 * @brief Normalize drive roots and reject relative names, devices and network paths.
 * @param target UTF-8 target from the platform API.
 * @param point Receives the UTF-16 target passed to Dokany.
 * @return True for an accepted target.
 */
bool Point(const std::string& target, std::wstring& point) {
    if (target.size() < 2 || target.size() > MAX_PATH * 4 || target[1] != ':' ||
        target.find('\0') != std::string::npos || target.find(':', 2) != std::string::npos) {
        return false;
    }
    wchar_t   buffer[MAX_PATH];
    const int count =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, target.c_str(), -1, buffer, MAX_PATH);
    if (!count) {
        return false;
    }

    point.assign(buffer, count - 1);
    std::replace(point.begin(), point.end(), L'/', L'\\');
    if (point[0] >= L'a' && point[0] <= L'z') {
        point[0] -= L'a' - L'A';
    }
    if (point[0] < L'A' || point[0] > L'Z' || (point.size() > 2 && point[2] != L'\\')) {
        return false;
    }
    if (point.size() == 2) {
        point += L'\\';
    }
    if (point.size() > 3 && point.back() == L'\\') {
        point.pop_back();
    }
    return point.size() == 3 || std::filesystem::path(point).lexically_normal().native() == point;
}

/**
 * @brief Register only a mount that the driver successfully brought online.
 * @param info Per-request mount context.
 * @return STATUS_SUCCESS.
 */
NTSTATUS DOKAN_CALLBACK Online(LPCWSTR, PDOKAN_FILE_INFO info) {
    auto&           mount = Context(info);
    std::lock_guard lock(mount.session_.mutex_);
    mount.live_.store(true, std::memory_order_release);
    mount.session_.Publish(&mount, MountBackend::DOKANY);
    return STATUS_SUCCESS;
}

/**
 * @brief Stop accepting detach requests, including after an external unmount.
 * @param info Per-request mount context.
 * @return STATUS_SUCCESS.
 */
NTSTATUS DOKAN_CALLBACK Offline(PDOKAN_FILE_INFO info) {
    Context(info).live_.store(false, std::memory_order_release);
    return STATUS_SUCCESS;
}

/**
 * @brief Translate driver startup diagnostics to the platform contract.
 * @param result DokanMain result.
 * @return Portable errno value.
 */
int Failure(int result) {
    switch (result) {
    case DOKAN_DRIVER_INSTALL_ERROR:
    case DOKAN_VERSION_ERROR:        return ENOTSUP;
    case DOKAN_DRIVE_LETTER_ERROR:
    case DOKAN_MOUNT_ERROR:          return EBUSY;
    case DOKAN_MOUNT_POINT_ERROR:    return EINVAL;
    default:                         return EIO;
    }
}

}

/**
 * @brief Check the Windows system Dokany library and running driver without mounting.
 * @return True if the minimum API is present and the kernel responds.
 */
bool DokanAvailable() noexcept {
    if (Acquire() < 0) {
        return false;
    }
    Release();
    return true;
}

/**
 * @brief Serve a volume on a Windows drive or an empty local mount directory.
 * @param session Platform session registration.
 * @param volume Attached Strata workspace.
 * @param target UTF-8 drive root or directory.
 * @return Zero after clean unmount or minus one with errno set.
 */
int RunDriver(Session& session, MountTree& volume, const std::string& target) {
    DokanMount mount{Drive(volume), session, {}};
    if (!Point(target, mount.point_)) {
        errno = EINVAL;
        return -1;
    }
    if (mount.point_.size() == 3) {
        const DWORD mask = GetLogicalDrives();
        if (!mask || (mask & (1UL << (mount.point_[0] - L'A')))) {
            errno = mask ? EBUSY : EIO;
            return -1;
        }
    } else {
        const auto attributes = GetFileAttributesW(mount.point_.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            errno = ENOTDIR;
            return -1;
        }
        std::error_code error;
        if (!std::filesystem::is_empty(mount.point_, error)) {
            errno = error ? EACCES : ENOTEMPTY;
            return -1;
        }
    }
    if (Acquire() < 0) {
        return -1;
    }

    DOKAN_OPTIONS options{};
    options.Version       = DOKAN_VERSION;
    options.Options       = DOKAN_OPTION_CURRENT_SESSION | DOKAN_OPTION_CASE_SENSITIVE;
    options.GlobalContext = reinterpret_cast<ULONG64>(&mount);
    options.MountPoint    = mount.point_.c_str();
    auto operations       = DokanOperations();
    operations.Mounted    = Online;
    operations.Unmounted  = Offline;
    const int result      = runtime.main_(&options, &operations);
    {
        std::lock_guard lock(session.mutex_);
        session.driver_ = nullptr;
    }
    Release();
    if (result != DOKAN_SUCCESS) {
        errno = Failure(result);
        return -1;
    }
    return mount.drive_.Flush();
}

/**
 * @brief Request removal only of the current volume's exact registered target.
 * @param session Platform session registration.
 * @param target Same drive root or directory supplied to Mount.
 * @return Zero on request or minus one with errno set.
 */
int StopDriver(Session& session, const std::string& target) {
    std::wstring point;
    if (!Point(target, point)) {
        errno = EINVAL;
        return -1;
    }
    auto* mount = static_cast<DokanMount*>(session.driver_);
    if (!mount || !mount->live_.load(std::memory_order_acquire) || mount->point_ != point) {
        errno = ENOENT;
        return -1;
    }
    if (!runtime.remove_(point.c_str())) {
        errno = EIO;
        return -1;
    }
    mount->live_.store(false, std::memory_order_release);
    return 0;
}

}

#endif
