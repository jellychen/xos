/**
 * @file mmkv.cc
 * @brief Opens one application store and delegates persistent operations to Tencent MMKV.
 */

#include "mmkv.h"

#ifdef XOS_MMKV_NATIVE
#include "directory.h"

#include <memory>
#include <stdexcept>
#include <system_error>

#include <MMKV/MMKV.h>
#if defined(_WIN32)
#include <windows.h>
#endif
#endif

namespace XOS::MMKV {

/**
 * @brief Report build support without triggering storage initialization.
 * @return SUPPORTED for native MMKV builds, otherwise UNSUPPORTED.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#ifdef XOS_MMKV_NATIVE
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

#ifdef XOS_MMKV_NATIVE
namespace {

/**
 * @brief Close only the instance reserved by this component, leaving other stores intact.
 * @param instance Native handle with no outstanding readers or writers.
 */
void Close(::MMKV* instance) noexcept {
    instance->close();
}

/**
 * @brief Holds the immutable directory and its MMKV handle until process teardown.
 */
struct Store {
    /**
     * @brief Canonical path used for both initialization and repeat-open checks.
     */
    std::filesystem::path directory_;

    /**
     * @brief Sole user of the reserved settings instance in this directory.
     */
    std::unique_ptr<::MMKV, decltype(&Close)> instance_{nullptr, Close};
};

/**
 * @brief Check that a filesystem path can cross the native string boundary.
 * @param directory Path borrowed for validation.
 * @return True for an absolute path without embedded null characters.
 */
bool IsAbsoluteDirectory(const std::filesystem::path& directory) noexcept {
    return directory.is_absolute() &&
           directory.native().find('\0') == std::filesystem::path::string_type::npos;
}

#if defined(_WIN32)
// MMKV's own locks protect operations after open. Guard the earlier pair check
// as well, so another process cannot observe a partially created store.
class OpenLock final {
public:
    explicit OpenLock(const std::filesystem::path& directory) {
        const auto file = CreateFileW(
            (directory / L"settings.init.lock").c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_ALWAYS,
            FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            throw std::system_error(
                static_cast<int>(GetLastError()), std::system_category(), "MMKV open lock");
        }
        file_.reset(file);
        if (!LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset_)) {
            throw std::system_error(
                static_cast<int>(GetLastError()), std::system_category(), "MMKV initialization");
        }
    }

    ~OpenLock() {
        UnlockFileEx(file_.get(), 0, 1, 0, &offset_);
    }

private:
    std::unique_ptr<void, decltype(&CloseHandle)> file_{nullptr, CloseHandle};
    OVERLAPPED offset_{};
};
#endif

/**
 * @brief Create and validate the application store before publishing its handle.
 * @param directory Absolute path to a dedicated MMKV directory.
 * @return The owned store with both backing files open.
 * @throws std::runtime_error If directory resolution or opening fails.
 */
Store Open(const std::filesystem::path& directory) {
    if (!IsAbsoluteDirectory(directory)) {
        throw std::runtime_error(
            "No MMKV application directory. Call Initialize(absolutePath) first");
    }

    /*
     * Resolve existing symlinks after creation so aliases select the same MMKV namespace.
     */
    std::filesystem::create_directories(directory);
    Store store;
    store.directory_ = std::filesystem::canonical(directory);
#if defined(_WIN32)
    const OpenLock lock(store.directory_);
#endif

    /*
     * Reject non-file collisions before MMKV maps either member of the pair.
     */
    int existing = 0;
    for (const auto* filename : {"settings", "settings.crc"}) {
        const auto status = std::filesystem::symlink_status(store.directory_ / filename);
        if (!std::filesystem::exists(status)) {
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            throw std::runtime_error("MMKV requires regular settings and settings.crc files");
        }
        ++existing;
    }
    if (existing == 1) {
        throw std::runtime_error(
            "Incomplete MMKV store. Restore settings and settings.crc together");
    }

    /*
     * A named namespace initializes the native core without replacing a host's global root.
     * totalSize forces lazy loading before a failed mapping can become the permanent store.
     */
    auto space = ::MMKV::nameSpace(store.directory_.native());
    if (::MMKV::getRootDir().empty()) {
        /*
         * Keep host-configured logging when an application already initialized MMKV.
         */
        ::MMKV::setLogLevel(MMKVLogWarning);
    }
    store.instance_.reset(space.mmkvWithID("settings", MMKV_MULTI_PROCESS));
    if (!store.instance_ || !store.instance_->totalSize() ||
        !std::filesystem::file_size(store.directory_ / "settings.crc")) {
        throw std::runtime_error("Cannot open the MMKV settings files");
    }
    return store;
}

/**
 * @brief Select the store once, allowing a new attempt after an exception.
 * @param requested Explicit path borrowed during initialization, or null for automatic lookup.
 * @return The same store for every successful call until static destruction.
 * @throws std::invalid_argument If the requested directory is not an absolute native path.
 * @throws std::logic_error If a different store is already in use.
 * @throws std::runtime_error If the initial open fails.
 */
const Store& Current(const std::filesystem::path* requested = nullptr) {
    if (requested && !IsAbsoluteDirectory(*requested)) {
        throw std::invalid_argument("MMKV requires an absolute directory without null bytes");
    }

    /*
     * Local static initialization serializes concurrent first calls. An explicit request
     * that loses the race must not create or select a second directory.
     */
    static const Store store = requested ? Open(*requested) : Open(Detail::DefaultDirectory());
    if (requested) {
        std::error_code error;
        if (!std::filesystem::equivalent(*requested, store.directory_, error)) {
            throw std::logic_error("MMKV is already initialized with a different directory");
        }
    }
    return store;
}

/**
 * @brief Validate a key before any automatic filesystem access.
 * @param key Key borrowed for the enclosing operation.
 * @return A reference to the shared native instance.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If the store cannot be opened.
 */
::MMKV& Instance(std::string_view key) {
    if (key.empty()) {
        throw std::invalid_argument("MMKV keys cannot be empty");
    }
    return *Current().instance_;
}

}  // namespace

/**
 * @brief Open the default store or report the path already selected.
 * @return The canonical directory as an owned path.
 * @throws std::runtime_error If no usable default directory is available.
 */
std::filesystem::path Initialize() {
    return Current().directory_;
}

/**
 * @brief Select an explicit store before lazy initialization.
 * @param directory Absolute path borrowed for this call.
 * @return A copy of the active canonical path.
 * @throws std::invalid_argument If the path is invalid.
 * @throws std::logic_error If the active directory differs.
 * @throws std::runtime_error If opening the directory fails.
 */
std::filesystem::path Initialize(const std::filesystem::path& directory) {
    return Current(&directory).directory_;
}

/**
 * @brief Write a complete typed record as one native length-delimited value.
 * @param key Nonempty application key.
 * @param record Borrowed type header and payload.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening or writing fails.
 */
void Detail::Write(std::string_view key, std::string_view record) {
    if (!Instance(key).set(record, key)) {
        throw std::runtime_error("MMKV rejected the setting");
    }
}

/**
 * @brief Copy an entire record under the native read lock.
 * @param key Nonempty application key.
 * @return Owned bytes, or no value when no string record exists.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening fails.
 */
std::optional<std::string> Detail::Read(std::string_view key) {
    /*
     * MMKV copies into this string before releasing its internal locks.
     */
    std::string record;
    if (!Instance(key).getString(key, record)) {
        return std::nullopt;
    }
    return record;
}

/**
 * @brief Preserve the exact bytes of a borrowed application string.
 * @param key Nonempty application key.
 * @param value Text or binary string borrowed for this write.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening or writing fails.
 */
void Set(std::string_view key, std::string_view value) {
    /*
     * A string literal must never select the native bool overload.
     */
    auto record = Detail::Header(Detail::Tag<std::string>(), false);
    record.append(value);
    Detail::Write(key, record);
}

/**
 * @brief Validate pointers before constructing a text view.
 * @param key Nonempty key borrowed for this call.
 * @param value Null-terminated text borrowed for this call.
 * @throws std::invalid_argument If the key is empty or the pointer is null.
 * @throws std::runtime_error If opening or writing fails.
 */
void Set(std::string_view key, const char* value) {
    if (!value) {
        throw std::invalid_argument("MMKV requires a non-null string");
    }
    Set(key, std::string_view(value));
}

/**
 * @brief Remove one complete record under the native write lock.
 * @param key Nonempty application key.
 * @return True only if MMKV removed the setting.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening fails.
 */
bool Remove(std::string_view key) {
    return Instance(key).removeValueForKey(key);
}
#endif

}  // namespace XOS::MMKV
