/**
 * @file cookie-store.cc
 * @brief Loads and atomically persists a libcurl cookie jar.
 */

#include "cookie-store.h"
#include "core/error.h"
#include "common/files/util.h"

#include <algorithm>
#include <cerrno>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#if __has_include(<sys/file.h>)
#include <sys/file.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#if !defined(LOCK_EX) || !defined(LOCK_NB) || !defined(O_NOFOLLOW) || !defined(O_CLOEXEC)
#define NXR_NET_NO_COOKIE_LOCK
#endif
#endif

namespace Net::Detail {
namespace {

constexpr std::size_t kMaxCookieFileBytes = 8 * 1024 * 1024;
constexpr std::string_view kCookieHeader = "# Netscape HTTP Cookie File\n";

/**
 * @brief Translate a failed libcurl cookie operation into a storage error.
 * @param code libcurl operation result.
 * @throws Error If libcurl could not read or update the cookie engine.
 */
void CheckCookieOperation(CURLcode code) {
    if (code != CURLE_OK) {
        throw Error(ErrorKind::COOKIE_STORAGE, curl_easy_strerror(code), code);
    }
}

/**
 * @brief Check for a cookie file without following a symlink.
 * @param path Cookie journal path.
 * @return True for an existing regular file.
 * @throws Error If the path exists and is not a regular file.
 */
bool CookieFileExists(const std::filesystem::path& path) {
    const auto status = std::filesystem::symlink_status(path);
    if (!std::filesystem::exists(status)) {
        return false;
    }
    if (!std::filesystem::is_regular_file(status)) {
        throw Error(ErrorKind::COOKIE_STORAGE, "Cookie jar must be a regular file");
    }
    return true;
}

/**
 * @brief Export the cookie engine to a Netscape-format snapshot.
 * @param handle Easy handle holding the shared cookie state.
 * @return Owning string of cookie rows.
 * @throws Error If libcurl cannot export the cookie rows.
 */
std::string Snapshot(CURL* handle) {
    curl_slist* entries = nullptr;
    CheckCookieOperation(curl_easy_getinfo(handle, CURLINFO_COOKIELIST, &entries));
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> cookies(
        entries, curl_slist_free_all);
    std::string snapshot;
    if (cookies) {
        snapshot = kCookieHeader;
        for (auto* entry = cookies.get(); entry; entry = entry->next) {
            const std::string_view row(entry->data);
            if (row.size() >= kMaxCookieFileBytes - snapshot.size()) {
                throw Error(ErrorKind::COOKIE_STORAGE, "Cookie jar exceeds its 8 MiB limit");
            }
            snapshot.append(row).push_back('\n');
        }
    }
    return snapshot;
}

/**
 * @brief Flush a private temporary file and atomically replace the current jar.
 * @param path Destination in the cookie store's trusted directory.
 * @param cookies Netscape cookie rows to write.
 * @throws Error If the destination is invalid or replacement fails.
 */
void WriteCookieFile(const std::filesystem::path& path, const std::string& cookies) {
    static_cast<void>(CookieFileExists(path));
    const auto contents = cookies.empty() ? kCookieHeader : std::string_view(cookies);
    const auto bytes = std::span(
        reinterpret_cast<const std::uint8_t*>(contents.data()), contents.size());
    const auto result = XOS::Common::WriteFileAtomically(path, bytes);
    if (!result) {
        const auto error = result.GetError();
        throw Error(ErrorKind::COOKIE_STORAGE, "Cannot replace cookie jar: " + error.message(), error);
    }
}

}  // namespace

/**
 * @brief Owns an exclusive OS handle until the persistent client finishes using its jar.
 */
struct CookieStore::WriterLock {
#if !defined(NXR_NET_NO_COOKIE_LOCK)
    /**
     * @brief Open the stable sidecar without following links and take an exclusive writer lock.
     * @param path Sidecar path in the cookie store's trusted directory.
     * @throws Error If another client holds the lock or the sidecar cannot be opened safely.
     */
    explicit WriterLock(const std::filesystem::path& path) {
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            const auto code = GetLastError();
            throw Error(
                ErrorKind::COOKIE_STORAGE,
                code == ERROR_SHARING_VIOLATION ? "Cookie jar already has an active writer"
                                                : "Cannot open cookie jar lock",
                std::error_code(static_cast<int>(code), std::system_category()));
        }
        BY_HANDLE_FILE_INFORMATION attributes{};
        if (GetFileType(handle_) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle_, &attributes) ||
            (attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            CloseHandle(handle_);
            throw Error(ErrorKind::COOKIE_STORAGE, "Cookie jar lock must be a regular file");
        }
#else
        descriptor_ = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
        if (descriptor_ < 0) {
            throw Error(
                ErrorKind::COOKIE_STORAGE,
                "Cannot open cookie jar lock",
                std::error_code(errno, std::system_category()));
        }
        struct stat status{};
        if (fstat(descriptor_, &status) != 0 || !S_ISREG(status.st_mode)) {
            close(descriptor_);
            throw Error(ErrorKind::COOKIE_STORAGE, "Cookie jar lock must be a regular file");
        }
        int locked;
        do {
            locked = flock(descriptor_, LOCK_EX | LOCK_NB);
        } while (locked != 0 && errno == EINTR);
        if (locked != 0) {
            const auto code = errno;
            const bool busy = code == EWOULDBLOCK || code == EAGAIN;
            close(descriptor_);
            throw Error(
                ErrorKind::COOKIE_STORAGE,
                busy ? "Cookie jar already has an active writer" : "Cannot lock cookie jar",
                std::error_code(code, std::system_category()));
        }
#endif
    }

    /**
     * @brief Release the lock without deleting the sidecar's directory entry.
     */
    ~WriterLock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        close(descriptor_);
#endif
    }

    WriterLock(const WriterLock&) = delete;
    WriterLock& operator=(const WriterLock&) = delete;

#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int descriptor_ = -1;
#endif
#endif
};

/**
 * @brief Configure the optional persistent cookie jar.
 * @param path Path to the cookie jar.
 * @throws Error If the path is invalid or the writer lock cannot be acquired.
 */
CookieStore::CookieStore(std::filesystem::path path) {
    try {
        if (!path.empty()) {
#if defined(NXR_NET_NO_COOKIE_LOCK)
            /*
             * Keep in-memory sessions usable. Never create a journal without
             * the exclusive writer and no-follow guarantees of this backend.
             */
            throw Error(ErrorKind::UNSUPPORTED, "Persistent cookie locking is unavailable");
#else
            if (!XOS::Common::IsValidFilePath(path) || !path.has_filename() ||
                path.filename() == "." || path.filename() == "..") {
                throw Error(ErrorKind::COOKIE_STORAGE, "Invalid cookie jar path");
            }
            path_ = std::filesystem::absolute(path);
            std::filesystem::create_directories(path_.parent_path());
            auto sidecar = path_;
            sidecar += ".lock";
            writer_ = std::make_unique<WriterLock>(sidecar);
#endif
        }
    } catch (const std::filesystem::filesystem_error& error) {
        throw Error(ErrorKind::COOKIE_STORAGE, error.what(), error.code());
    }
}

/**
 * @brief Release the journal's writer lock.
 */
CookieStore::~CookieStore() = default;

/**
 * @brief Let a new client open the jar after this session finishes its network work.
 */
void CookieStore::ReleaseWriter() noexcept {
    writer_.reset();
}

/**
 * @brief Import persisted cookies into the shared in-memory cookie engine.
 * @param handle Borrowed libcurl easy handle.
 * @throws Error If the configured cookie jar cannot be loaded.
 */
void CookieStore::Load(CURL* handle) {
    try {
        if (path_.empty() || !CookieFileExists(path_)) {
            return;
        }
        const auto input = XOS::Common::ReadFile(path_, kMaxCookieFileBytes);
        if (!input) {
            if (input.GetError() == std::errc::file_too_large) {
                throw Error(ErrorKind::COOKIE_STORAGE, "Cookie jar exceeds its 8 MiB limit");
            }
            throw Error(ErrorKind::COOKIE_STORAGE, "Cannot read cookie jar: " + input.GetError().message());
        }
        const auto& bytes = input.GetValue();
        if (bytes.empty()) {
            return;
        }
        std::string_view remaining(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        while (!remaining.empty()) {
            const auto ending = remaining.find('\n');
            auto line = remaining.substr(0, ending);
            remaining.remove_prefix(ending == std::string_view::npos ? remaining.size() : ending + 1);
            if (line.ends_with('\r')) {
                line.remove_suffix(1);
            }

            // Only import Netscape rows. In particular, don't interpret COOKIELIST commands.
            const bool cookie =
                !line.empty() && (line.front() != '#' || line.starts_with("#HttpOnly_"));
            if (cookie && std::count(line.begin(), line.end(), '\t') == 6 &&
                line.find('\0') == std::string::npos) {
                const std::string row(line);
                CheckCookieOperation(curl_easy_setopt(handle, CURLOPT_COOKIELIST, row.c_str()));
            }
        }
        saved_cookies_ = Snapshot(handle);
    } catch (const std::filesystem::filesystem_error& error) {
        throw Error(ErrorKind::COOKIE_STORAGE, error.what(), error.code());
    }
}

/**
 * @brief Write an atomic replacement when the cookie snapshot changes.
 * @param handle Borrowed libcurl easy handle.
 * @param receivedCookie Whether any response hop carried a Set-Cookie header.
 * @throws Error If the cookie snapshot cannot be written.
 */
void CookieStore::Save(CURL* handle, bool receivedCookie) {
    dirty_ |= receivedCookie;
    if (path_.empty() || !dirty_) {
        return;
    }
    try {
        auto snapshot = Snapshot(handle);
        if (snapshot != saved_cookies_) {
            WriteCookieFile(path_, snapshot);
            saved_cookies_ = std::move(snapshot);
        }
        dirty_ = false;
    } catch (const Error&) {
        throw;
    } catch (const std::filesystem::filesystem_error& error) {
        throw Error(ErrorKind::COOKIE_STORAGE, error.what(), error.code());
    } catch (const std::exception& error) {
        throw Error(ErrorKind::COOKIE_STORAGE, error.what());
    }
}

/**
 * @brief Delete the jar and empty the in-memory cookie engine.
 * @param handle Borrowed libcurl easy handle.
 * @throws Error If clearing stored cookies fails.
 */
void CookieStore::Clear(CURL* handle) {
    try {
        if (!path_.empty() && CookieFileExists(path_)) {
            std::filesystem::remove(path_);
        }
        CheckCookieOperation(curl_easy_setopt(handle, CURLOPT_COOKIELIST, "ALL"));
        saved_cookies_.clear();
        dirty_ = false;
    } catch (const std::filesystem::filesystem_error& error) {
        throw Error(ErrorKind::COOKIE_STORAGE, error.what(), error.code());
    }
}

}  // namespace Net::Detail
