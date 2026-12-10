/**
 * @file current-user.cc
 * @brief Reads the Windows account and profile associated with the primary process token.
 */

#include "../../identity.h"
#include "utf8.h"

#include "common/functional/scope-exit.h"

#include <array>
#include <cstddef>
#include <cstring>

#include <windows.h>
#include <sddl.h>
#include <userenv.h>

namespace XOS::OS {
namespace {

/**
 * @brief Resolve the process SID to the account name and its issuing domain.
 * @param sid Account SID owned by the caller's token buffer.
 * @param user Account snapshot to enrich.
 */
void ReadAccount(PSID sid, UserInfo& user) {
    DWORD        nameSize   = 0;
    DWORD        domainSize = 0;
    SID_NAME_USE type{};
    if (LookupAccountSidW(nullptr, sid, nullptr, &nameSize, nullptr, &domainSize, &type) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || !nameSize || nameSize > 32768 ||
        domainSize > 32768) {
        return;
    }

    std::wstring name(nameSize, L'\0');
    std::wstring domain(domainSize, L'\0');
    if (LookupAccountSidW(
            nullptr, sid, name.data(), &nameSize, domain.data(), &domainSize, &type)) {
        user.name_   = Detail::Utf8(std::wstring_view(name).substr(0, name.find(L'\0')));
        user.domain_ = Detail::Utf8(std::wstring_view(domain).substr(0, domain.find(L'\0')));
    }
}

/**
 * @brief Read the root directory of the profile associated with the process token.
 * @param token Borrowed process token with TOKEN_QUERY access.
 * @return The UTF-8 directory or an empty optional for an unavailable profile.
 */
std::optional<std::string> ReadHome(HANDLE token) {
    DWORD size = 0;
    if (GetUserProfileDirectoryW(token, nullptr, &size) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < 2 || size > 32768) {
        return std::nullopt;
    }
    std::wstring path(size, L'\0');
    if (!GetUserProfileDirectoryW(token, path.data(), &size) || size < 2 || size > path.size()) {
        return std::nullopt;
    }
    // Win32 includes the terminator in the reported profile directory length.
    return Detail::Utf8(std::wstring_view(path.data(), size - 1));
}

}  // namespace

/**
 * @brief Read the native identity and profile of the process's Windows account.
 * @return Account snapshot or an error from reading the primary process token.
 */
Result<UserInfo> GetCurrentUser() {
    using Return = Result<UserInfo>;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return Return::Failure({static_cast<int>(GetLastError()), std::system_category()});
    }
    const XOS::Common::ScopeExit closeToken([&]() noexcept { CloseHandle(token); });

    // TOKEN_USER contains a pointer into the same buffer, followed by variable-length SID data.
    alignas(TOKEN_USER) std::array<std::byte, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> buffer;
    DWORD                                                                                 size = 0;
    if (!GetTokenInformation(token, TokenUser, buffer.data(), buffer.size(), &size)) {
        return Return::Failure({static_cast<int>(GetLastError()), std::system_category()});
    }
    TOKEN_USER identity;
    std::memcpy(&identity, buffer.data(), sizeof(identity));
    const auto sid     = identity.User.Sid;
    wchar_t*   sidText = nullptr;
    if (!ConvertSidToStringSidW(sid, &sidText)) {
        return Return::Failure({static_cast<int>(GetLastError()), std::system_category()});
    }
    const XOS::Common::ScopeExit freeSid([&]() noexcept { LocalFree(sidText); });

    UserInfo user;
    user.sid_ = Detail::Utf8(sidText);
    ReadAccount(sid, user);
    user.home_directory_ = ReadHome(token);
    return Return::Success(std::move(user));
}

}  // namespace XOS::OS
