/**
 * @file environment.cc
 * @brief Reads and writes the Win32 process environment using Unicode APIs.
 */

#include "../detail/environment.h"

#include "common/path/detail.h"

#include <memory>

#include <windows.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Return an owned value or copy an error reported by path text conversion.
 * @tparam T Environment operation result type.
 * @tparam Operation Function performing a wide-character operation.
 * @param operation Operation whose UTF-8 conversions may fail.
 * @return Operation result or an encoding error.
 */
template <class T, class Operation>
Result<T> WithConversion(Operation&& operation) {
    try {
        return operation();
    } catch (const std::system_error& error) {
        return Result<T>::Failure(error.code());
    }
}

}  // namespace

/**
 * @brief Copy Win32 environment entries while preserving their spelling.
 * @return UTF-8 environment snapshot or an error.
 */
Result<Environment> ReadEnvironment() {
    return WithConversion<Environment>([]() -> Result<Environment> {
        const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block(
            GetEnvironmentStringsW(), FreeEnvironmentStringsW);
        if (!block) {
            return Result<Environment>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
        }

        Environment snapshot;
        for (const auto* next = block.get(); *next;) {
            const std::wstring_view entry(next);
            next += entry.size() + 1;
            const auto split = entry.find(L'=');
            // Leading equal signs identify Win32's per-drive working directories.
            if (split == 0 || split == entry.npos) {
                continue;
            }
            snapshot.try_emplace(
                XOS::Common::Path::Detail::EncodeNative(std::filesystem::path(entry.substr(0, split))),
                XOS::Common::Path::Detail::EncodeNative(std::filesystem::path(entry.substr(split + 1))));
        }
        return Result<Environment>::Success(std::move(snapshot));
    });
}

/**
 * @brief Copy a process variable via case-insensitive Win32 lookup.
 * @param name Validated UTF-8 name.
 * @return Owned UTF-8 value, an empty optional for a missing variable, or an error.
 */
Result<std::optional<std::string>> ReadEnv(std::string_view name) {
    using Return = Result<std::optional<std::string>>;
    return WithConversion<std::optional<std::string>>([name]() -> Return {
        const auto   key = XOS::Common::Path::Detail::MakeNative(name);
        std::wstring value(128, L'\0');
        for (;;) {
            SetLastError(ERROR_SUCCESS);
            const auto length = GetEnvironmentVariableW(
                key.c_str(), value.data(), static_cast<DWORD>(value.size()));
            if (length == 0) {
                const auto error = GetLastError();
                if (error == ERROR_ENVVAR_NOT_FOUND) {
                    return Return::Success(std::nullopt);
                }
                if (error == ERROR_SUCCESS) {
                    return Return::Success(std::optional<std::string>(std::in_place));
                }
                return Return::Failure(XOS::Common::Path::Detail::WinError(error));
            }
            if (length < value.size()) {
                value.resize(length);
                return Return::Success(std::optional<std::string>(
                    XOS::Common::Path::Detail::EncodeNative(std::filesystem::path(value))));
            }

            // A short buffer reports the required length including the terminator.
            value.resize(length);
        }
    });
}

/**
 * @brief Assign or erase a live Win32 environment entry.
 * @param name Validated UTF-8 name.
 * @param value UTF-8 value or null for removal.
 * @return Success or a conversion or Win32 error.
 */
Result<void> WriteEnv(std::string_view name, const std::string_view* value) {
    return WithConversion<void>([name, value]() -> Result<void> {
        const auto key = XOS::Common::Path::Detail::MakeNative(name);
        const auto text =
            value ? XOS::Common::Path::Detail::MakeNative(*value) : std::filesystem::path{};
        if (SetEnvironmentVariableW(key.c_str(), value ? text.c_str() : nullptr)) {
            return Result<void>::Success();
        }
        const auto error = GetLastError();
        if (!value && error == ERROR_ENVVAR_NOT_FOUND) {
            return Result<void>::Success();
        }
        return Result<void>::Failure(XOS::Common::Path::Detail::WinError(error));
    });
}

}  // namespace XOS::OS::Detail
