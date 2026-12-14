/**
 * @file environment.cc
 * @brief Accesses the live Win32 environment using UTF-8 at the public boundary.
 */

#include "../environment.h"

#include <climits>
#include <memory>
#include <utility>

#include <windows.h>

namespace XOS::Env::Detail {
namespace {

/**
 * @brief Converts UTF-8 to terminated UTF-16 without replacing invalid input.
 * @param text Borrowed name or value.
 * @return Owned wide text or nullopt for invalid input.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::wstring> Decode(std::string_view text) {
    /*
     * Win32 rejects zero lengths and accepts only signed input counts.
     */
    if (text.empty()) {
        return std::wstring{};
    }
    if (text.size() > INT_MAX) {
        return std::nullopt;
    }

    /*
     * Each output code unit consumes at least one input byte.
     */
    std::wstring result(text.size(), L'\0');
    const auto   size = static_cast<int>(text.size());
    const auto   count =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), size);
    if (!count) {
        return std::nullopt;
    }
    result.resize(count);
    return result;
}

/**
 * @brief Converts an environment string to strict UTF-8.
 * @param text Borrowed UTF-16 from a Win32 environment block or lookup.
 * @return Owned UTF-8 or nullopt for unpaired surrogates.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> Encode(std::wstring_view text) {
    /*
     * An empty value is valid even though Win32 rejects zero input lengths.
     */
    if (text.empty()) {
        return std::string{};
    }

    /*
     * Query the exact byte count before converting the native string.
     */
    const auto size  = static_cast<int>(text.size());
    const auto count = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (!count) {
        return std::nullopt;
    }

    /*
     * The result owns exactly the encoded bytes without a trailing terminator.
     */
    std::string result(count, '\0');
    if (!WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            size,
            result.data(),
            count,
            nullptr,
            nullptr)) {
        return std::nullopt;
    }
    return result;
}

}  // namespace

/**
 * @brief Looks up a name using native case-insensitive matching.
 * @param name Borrowed UTF-8 variable name.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned UTF-8 value or nullopt on failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<std::string> Read(std::string_view name, Status* status) {
    /*
     * Keep the native key alive across buffer retries.
     */
    const auto key = Decode(name);
    if (!key) {
        Report(status, Status::ENCODING_ERROR);
        return std::nullopt;
    }

    /*
     * Short buffers report the required capacity including the terminator.
     */
    std::wstring buffer(128, L'\0');
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        const auto count =
            GetEnvironmentVariableW(key->c_str(), buffer.data(), static_cast<DWORD>(buffer.size()));
        if (!count && GetLastError() != ERROR_SUCCESS) {
            Report(
                status,
                GetLastError() == ERROR_ENVVAR_NOT_FOUND ? Status::NOT_FOUND
                                                         : Status::SYSTEM_ERROR);
            return std::nullopt;
        }
        if (count < buffer.size()) {
            /*
             * A native value may contain an unpaired surrogate.
             */
            auto value = Encode({buffer.data(), count});
            Report(status, value ? Status::OK : Status::ENCODING_ERROR);
            return value;
        }
        buffer.resize(count);
    }
}

/**
 * @brief Copies ordinary entries from a system-owned environment block.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned snapshot or nullopt on native or encoding failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<Environment> Snapshot(Status* status) {
    /*
     * Release the native copy on every exit, including conversion failures.
     */
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block(
        GetEnvironmentStringsW(), FreeEnvironmentStringsW);
    if (!block) {
        Report(status, Status::SYSTEM_ERROR);
        return std::nullopt;
    }

    /*
     * Walk terminated entries up to the extra NUL ending the block.
     */
    Environment result;
    for (const auto* next = block.get(); *next;) {
        /*
         * Skip reserved per-drive entries beginning with an equals sign.
         */
        const std::wstring_view entry(next);
        const auto              split = entry.find(L'=');
        next += entry.size() + 1;
        if (split == 0 || split == entry.npos) {
            continue;
        }

        /*
         * Avoid publishing an incomplete snapshot after conversion failure.
         */
        auto key   = Encode(entry.substr(0, split));
        auto value = Encode(entry.substr(split + 1));
        if (!key || !value) {
            Report(status, Status::ENCODING_ERROR);
            return std::nullopt;
        }
        result.try_emplace(std::move(*key), std::move(*value));
    }
    Report(status, Status::OK);
    return result;
}

/**
 * @brief Assigns or deletes one Win32 environment variable.
 * @param name Borrowed UTF-8 key.
 * @param value Borrowed UTF-8 text or null for removal.
 * @param overwrite False to reject insertion when the key already exists.
 * @return Operation status including conflicts and native failures.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Status Write(std::string_view name, const std::string_view* value, bool overwrite) {
    /*
     * Only a null pointer requests deletion. Empty strings remain present.
     */
    const auto key = Decode(name);
    if (!key) {
        return Status::ENCODING_ERROR;
    }
    if (!value) {
        return SetEnvironmentVariableW(key->c_str(), nullptr) ||
                       GetLastError() == ERROR_ENVVAR_NOT_FOUND
                   ? Status::OK
                   : Status::SYSTEM_ERROR;
    }

    /*
     * Insert only after an explicit missing-key result. An existing value may
     * contain unpaired surrogates and therefore fail a normal UTF-8 lookup.
     */
    if (!overwrite) {
        SetLastError(ERROR_SUCCESS);
        if (GetEnvironmentVariableW(key->c_str(), nullptr, 0) != 0) {
            return Status::ALREADY_EXISTS;
        }

        /*
         * A zero length can also indicate a present empty value.
         */
        const auto error = GetLastError();
        if (error != ERROR_ENVVAR_NOT_FOUND) {
            return error == ERROR_SUCCESS ? Status::ALREADY_EXISTS : Status::SYSTEM_ERROR;
        }
    }

    /*
     * Invalid UTF-8 must leave the current value unchanged.
     */
    const auto text = Decode(*value);
    if (!text) {
        return Status::ENCODING_ERROR;
    }
    return SetEnvironmentVariableW(key->c_str(), text->c_str()) ? Status::OK : Status::SYSTEM_ERROR;
}

}  // namespace XOS::Env::Detail
