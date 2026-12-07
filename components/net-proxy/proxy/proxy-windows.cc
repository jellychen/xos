/**
 * @file proxy-windows.cc
 * @brief Manages the current user's default WinINet proxy profile.
 */

#include "proxy-backend.h"

#include <array>
#include <mutex>
#include <string>
#include <utility>

#include <winsock2.h>
#include <windows.h>
#include <wininet.h>
#include <ws2tcpip.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Holds the native flags, endpoint, bypass rules and automatic script URL.
 */
struct Profile {
    /**
     * @brief PROXY_TYPE_* configuration flags.
     */
    DWORD flags_ = 0;

    /**
     * @brief Per-scheme native proxy endpoint list.
     */
    std::wstring server_;

    /**
     * @brief Semicolon-delimited native bypass rules.
     */
    std::wstring bypass_;

    /**
     * @brief PAC URL retained during manual proxy use.
     */
    std::wstring autoconfig_;

    /**
     * @brief Compare all values owned by one proxy change.
     * @param other Profile to compare.
     * @return True when all values match.
     */
    bool operator==(const Profile& other) const = default;
};

/**
 * @brief Serializes reads and writes initiated by this process.
 */
std::mutex kPreferencesMutex;

/**
 * @brief Builds the per-connection query and frees strings allocated by WinINet.
 */
class QueryOptions final {
public:

    /**
     * @brief Configure a query for the default LAN profile.
     * @param flagsOption WinINet option used to read the connection type.
     */
    explicit QueryOptions(DWORD flagsOption) noexcept {
        values_[0].dwOption = flagsOption;
        values_[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
        values_[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
        values_[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
        list_.dwSize        = sizeof(list_);
        list_.dwOptionCount = static_cast<DWORD>(values_.size());
        list_.pOptions      = values_.data();
    }

    /**
     * @brief Release native strings even if copying the values fails.
     */
    ~QueryOptions() {
        for (std::size_t index = 1; index < values_.size(); ++index) {
            if (values_[index].Value.pszValue != nullptr) {
                GlobalFree(values_[index].Value.pszValue);
            }
        }
    }

    /**
     * @brief Query and copy the default user profile.
     * @return Snapshot or the last WinINet error.
     * @throws std::bad_alloc If a setting cannot be copied.
     */
    [[nodiscard]] Result<Profile> Read() {
        DWORD size = sizeof(list_);
        if (!InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list_, &size)) {
            return Result<Profile>::Failure(
                std::error_code(GetLastError(), std::system_category()));
        }
        Profile profile;
        profile.flags_ = values_[0].Value.dwValue;
        if (values_[1].Value.pszValue) {
            profile.server_ = values_[1].Value.pszValue;
        }
        if (values_[2].Value.pszValue) {
            profile.bypass_ = values_[2].Value.pszValue;
        }
        if (values_[3].Value.pszValue) {
            profile.autoconfig_ = values_[3].Value.pszValue;
        }
        return Result<Profile>::Success(std::move(profile));
    }

private:

    /**
     * @brief Native option storage for the lifetime of the query.
     */
    std::array<INTERNET_PER_CONN_OPTIONW, 4> values_{};

    /**
     * @brief WinINet option list selecting the default LAN connection.
     */
    INTERNET_PER_CONN_OPTION_LISTW list_{};
};

/**
 * @brief Read connection flags using the UI option or its documented compatibility fallback.
 * @return Owned profile or the native query error.
 * @throws std::bad_alloc If native settings cannot be copied.
 */
Result<Profile> ReadProfile() {
    auto current = QueryOptions(INTERNET_PER_CONN_FLAGS_UI).Read();
    if (current) {
        return current;
    }
    return QueryOptions(INTERNET_PER_CONN_FLAGS).Read();
}

/**
 * @brief Set all owned values and notify WinINet consumers.
 * @param profile Snapshot or new configuration to apply. The native API borrows its buffers.
 * @return Native failure from the option update, or success.
 */
std::error_code Save(const Profile& profile) noexcept {
    std::array<INTERNET_PER_CONN_OPTIONW, 4> values{};
    values[0].dwOption       = INTERNET_PER_CONN_FLAGS;
    values[0].Value.dwValue  = profile.flags_;
    values[1].dwOption       = INTERNET_PER_CONN_PROXY_SERVER;
    values[1].Value.pszValue = const_cast<wchar_t*>(profile.server_.c_str());
    values[2].dwOption       = INTERNET_PER_CONN_PROXY_BYPASS;
    values[2].Value.pszValue = const_cast<wchar_t*>(profile.bypass_.c_str());
    values[3].dwOption       = INTERNET_PER_CONN_AUTOCONFIG_URL;
    values[3].Value.pszValue = const_cast<wchar_t*>(profile.autoconfig_.c_str());

    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize        = sizeof(list);
    list.dwOptionCount = static_cast<DWORD>(values.size());
    list.pOptions      = values.data();
    if (!InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list))) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    // Notifications refresh consumers. The profile is already persisted at this point.
    static_cast<void>(
        InternetSetOptionW(nullptr, INTERNET_OPTION_PROXY_SETTINGS_CHANGED, nullptr, 0));
    static_cast<void>(InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0));
    return {};
}

/**
 * @brief Construct the manual proxy settings applied to the default profile.
 * @param options Validated ASCII proxy endpoint and bypass rules.
 * @param previous Previous profile whose dormant PAC URL is preserved.
 * @return Owned native settings.
 * @throws std::bad_alloc If a setting cannot be assembled.
 */
Profile MakeProfile(const ProxyOptions& options, const Profile& previous) {
    std::wstring host(options.host_.begin(), options.host_.end());
    if (host.find(L':') != std::wstring::npos) {
        host = L"[" + host + L"]";
    }
    const auto endpoint = host + L":" + std::to_wstring(options.port_);
    Profile    profile;
    profile.flags_      = PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY;
    profile.server_     = L"http=" + endpoint + L";https=" + endpoint;
    profile.autoconfig_ = previous.autoconfig_;
    for (const auto& entry : options.bypass_) {
        if (!profile.bypass_.empty()) {
            profile.bypass_ += L';';
        }
        profile.bypass_.append(entry.begin(), entry.end());
    }
    return profile;
}

}  // namespace

/**
 * @brief Report that this build includes the WinINet proxy backend.
 * @return True, with policy and permissions checked during Apply().
 */
bool SupportsProxy() noexcept {
    return true;
}

/**
 * @brief Apply a reversible proxy configuration to the default user profile.
 * @param options Validated manual proxy settings.
 * @return Restoration callback or a Windows error.
 * @throws std::bad_alloc If native settings cannot be stored.
 */
Result<RestoreProxy> ApplyProxy(const ProxyOptions& options) {
    IN6_ADDR address{};
    if (options.host_.find(':') != std::string::npos &&
        InetPtonA(AF_INET6, options.host_.c_str(), &address) != 1) {
        return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const std::lock_guard lock(kPreferencesMutex);
    auto                  previous = ReadProfile();
    if (!previous) {
        return Result<RestoreProxy>::Failure(previous.GetError());
    }

    const auto   applied = MakeProfile(options, previous.GetValue());
    RestoreProxy restore = [saved = previous.GetValue(), applied]() {
        const std::lock_guard restoreLock(kPreferencesMutex);
        const auto            current = ReadProfile();
        if (!current) {
            return current.GetError();
        }
        if (current.GetValue() != applied) {
            return std::make_error_code(std::errc::state_not_recoverable);
        }
        return Save(saved);
    };

    if (const auto error = Save(applied); error) {
        return Result<RestoreProxy>::Failure(error);
    }
    return Result<RestoreProxy>::Success(std::move(restore));
}

}  // namespace XOS::NetProxy::Detail
