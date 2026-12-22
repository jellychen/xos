/**
 * @file mmkv.h
 * @brief Exposes application settings backed by one persistent MMKV instance.
 */

#ifndef XOS_COMPONENTS_MMKV_MMKV_H
#define XOS_COMPONENTS_MMKV_MMKV_H

#include "common/types/system-support.h"

/*
 * A query-only SDK omits the typed value header. Source-tree consumers inherit the define.
 */
#if !defined(XOS_MMKV_STUB) && !__has_include("value.h")
#define XOS_MMKV_STUB
#endif

#ifndef XOS_MMKV_STUB
#include "value.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#endif

namespace XOS::MMKV {

/**
 * @brief Check the compiled backend without selecting a directory or opening files.
 * @return SUPPORTED for a native build, UNSUPPORTED for a query-only build.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

#ifndef XOS_MMKV_STUB
/**
 * @brief Open the application store on first use or return the active directory.
 * @details Set, Get and Remove call this implicitly. All operations are thread-safe.
 *          The first successful open selects the directory until process exit.
 *          Stop all callers before static destruction begins.
 * @return The canonical directory containing settings and settings.crc.
 * @throws std::runtime_error If no application directory is available or opening fails.
 * @code
 * XOS::MMKV::Set("theme", "dark");
 * auto theme = XOS::MMKV::Get("theme").value_or("system");
 * XOS::MMKV::Remove("theme");
 * @endcode
 */
std::filesystem::path Initialize();

/**
 * @brief Select a dedicated directory before the first operation, creating it if needed.
 * @param directory Absolute storage directory borrowed for this call.
 * @return The canonical directory. Reopening the same directory is harmless.
 * @throws std::invalid_argument If the path is relative, empty or contains a null byte.
 * @throws std::logic_error If another directory has already been selected.
 * @throws std::runtime_error If directory creation or opening fails. A later call may retry.
 */
std::filesystem::path Initialize(const std::filesystem::path& directory);

/**
 * @brief Insert or replace one string using MMKV's memory-mapped write path.
 * @param key Nonempty key borrowed for this call.
 * @param value Bytes borrowed for this call, including empty strings and embedded nulls.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If initialization fails or MMKV rejects the write.
 */
void Set(std::string_view key, std::string_view value);

/**
 * @brief Store a null-terminated string without converting its pointer to bool.
 * @param key Nonempty key borrowed for this call.
 * @param value Non-null text borrowed for this call.
 * @throws std::invalid_argument If the key is empty or the pointer is null.
 * @throws std::runtime_error If the store cannot be opened or updated.
 */
void Set(std::string_view key, const char* value);

/**
 * @brief Store a scalar without promoting numbers to bool or converting them to text.
 * @param key Nonempty key borrowed for this call.
 * @param value Boolean, integer, byte, float or double.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If the store cannot be opened or updated.
 */
template <Detail::Scalar T>
void Set(std::string_view key, T value) {
    /*
     * The type travels with the payload so a replacement needs a single native write.
     */
    auto record = Detail::Header(Detail::Tag<T>(), false);
    Detail::Append(record, std::span<const T>(&value, 1));
    Detail::Write(key, record);
}

/**
 * @brief Store a contiguous sequence, including binary buffers.
 * @param key Nonempty key borrowed for this call.
 * @param values Borrowed scalar or string elements, valid until this call returns.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If the store cannot be opened or updated.
 * @throws std::length_error If a string exceeds the field size limit.
 */
template <typename T, std::size_t Extent>
    requires Detail::Element<std::remove_const_t<T>>
void Set(std::string_view key, std::span<T, Extent> values) {
    /*
     * Const and mutable spans share the same persistent representation.
     */
    using Item  = std::remove_const_t<T>;
    auto record = Detail::Header(Detail::Tag<Item>(), true);
    Detail::Append(record, std::span<const Item>(values));
    Detail::Write(key, record);
}

/**
 * @brief Store a vector, preserving element order, duplicates and empty sequences.
 * @param key Nonempty key borrowed for this call.
 * @param values Vector borrowed for this call.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If the store cannot be opened or updated.
 * @throws std::length_error If a string exceeds the field size limit.
 */
template <Detail::Element T>
void Set(std::string_view key, const std::vector<T>& values) {
    if constexpr (std::same_as<T, bool>) {
        /*
         * Packed vector<bool> elements have no contiguous bool pointer.
         */
        auto record = Detail::Header(Detail::Tag<bool>(), true);
        for (bool value : values) {
            record.push_back(value ? 1 : 0);
        }
        Detail::Write(key, record);
    } else {
        Set(key, std::span(values));
    }
}

/**
 * @brief Read an owned setting. Omitting T requests a string.
 * @param key Nonempty key borrowed for this call.
 * @return The stored value, or std::nullopt for a missing key or mismatched type.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If initialization or decoding fails.
 */
template <Detail::Value T = std::string>
[[nodiscard]] std::optional<T> Get(std::string_view key) {
    /*
     * Decode a private copy so later writes cannot invalidate the caller's value.
     */
    auto record = Detail::Read(key);
    return record ? Detail::Decode<T>(*record) : std::nullopt;
}

/**
 * @brief Read a typed setting with a default for missing or mismatched values.
 * @param key Nonempty key borrowed for this call.
 * @param fallback Value copied only if no matching setting exists.
 * @return The owned setting or a copy of the fallback.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If initialization or decoding fails.
 */
template <Detail::Value T>
[[nodiscard]] T Get(std::string_view key, const T& fallback) {
    return Get<T>(key).value_or(fallback);
}

/**
 * @brief Accept string literals and borrowed text as fallback values.
 * @param key Nonempty key borrowed for this call.
 * @param fallback Text copied only if no matching string exists.
 * @return An owned string independent of the store and fallback.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If initialization or decoding fails.
 */
[[nodiscard]] inline std::string Get(std::string_view key, std::string_view fallback) {
    /*
     * Construct the fallback only when no owned string is available.
     */
    auto value = Get(key);
    return value ? std::move(*value) : std::string(fallback);
}

/**
 * @brief Check a borrowed C string before forming a view or opening the store.
 * @throws std::invalid_argument If the fallback is null.
 */
[[nodiscard]] inline std::string Get(std::string_view key, const char* fallback) {
    if (!fallback) {
        throw std::invalid_argument("MMKV requires a non-null string fallback");
    }
    return Get(key, std::string_view(fallback));
}

/**
 * @brief Delete a setting regardless of its type.
 * @param key Nonempty key borrowed for this call.
 * @return True if deleted, false if absent or the native deletion was rejected.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If initialization fails.
 */
bool Remove(std::string_view key);
#endif

}  // namespace XOS::MMKV

namespace XOS {

/**
 * @brief Application-facing name for the same store and initialization state.
 */
namespace Settings = MMKV;

}  // namespace XOS

#endif
