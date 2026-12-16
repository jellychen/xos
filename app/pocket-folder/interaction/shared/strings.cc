/**
 * @file strings.cc
 * @brief Resolves the desktop catalog and formats localized storage feedback.
 */

#include "strings.h"
#include "../../platform/desktop.h"
#include <components/ui/i18n/localization-manager.h>
#include <array>
#include <ctime>
#include <cstdio>

namespace XOS::PocketFolder {

/**
 * @brief Select a supported locale with English fallback.
 * @param locale Language tag.
 * @return True on successful installation.
 */
bool SetLanguage(const std::string& locale) {
    const auto       directory = Platform::Assets() / "strings";
    const std::array files{directory / "zh.xml", directory / "en.xml"};
    std::string      error;
    return UI::LocalizationManager::GetInstance().LoadFiles(files, locale, "en", error);
}

/**
 * @brief Read the active UI language.
 * @return Two-letter language tag.
 */
std::string Language() {
    return UI::LocalizationManager::GetInstance().GetLocale();
}

/**
 * @brief Resolve a user-facing message.
 * @param id Stable resource identifier.
 * @return Localized UTF-8 text.
 */
std::string Text(std::string_view id) {
    return UI::LocalizationManager::GetInstance().Format(id).value_or(std::string(id));
}

/**
 * @brief Explain the action required after a storage operation.
 * @param status Engine status.
 * @return Localized user feedback.
 */
std::string Explain(Status status) {
    switch (status) {
    case Status::SUCCESS:          return Text("done");
    case Status::NO_CHANGES:       return Text("unchanged");
    case Status::NOT_FOUND:        return Text("notFound");
    case Status::ALREADY_EXISTS:   return Text("exists");
    case Status::INVALID_ARGUMENT:
    case Status::PATH_TOO_LONG:    return Text("invalid");
    case Status::BUSY:             return Text("busy");
    case Status::UNSUPPORTED:      return Text("unsupported");
    case Status::ACCESS_DENIED:    return Text("denied");
    case Status::NO_SPACE:         return Text("full");
    case Status::CANCELLED:        return Text("cancelled");
    case Status::NEEDS_REPAIR:     return Text("repairNeeded");
    default:                       return Text("error");
    }
}

/**
 * @brief Show a snapshot timestamp in local time.
 * @param micros Unix time in microseconds.
 * @return Local date and 24-hour time.
 */
std::string Date(std::int64_t micros) {
    const auto stamp = static_cast<std::time_t>(micros / 1000000);
    std::tm    time{};
#ifdef _WIN32
    if (localtime_s(&time, &stamp) != 0) {
#else
    if (!localtime_r(&stamp, &time)) {
#endif
        return {};
    }
    char buffer[64]{};
    std::strftime(
        buffer, sizeof(buffer), Language() == "zh" ? "%Y/%m/%d  %H:%M" : "%m/%d/%Y  %H:%M", &time);
    return buffer;
}

/**
 * @brief Present a byte counter with bounded precision.
 * @param bytes Nonnegative byte count.
 * @return Formatted binary size.
 */
std::string Size(std::uint64_t bytes) {
    constexpr std::array units{"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    std::size_t          index = 0;
    double               value = static_cast<double>(bytes);
    while (value >= 1024 && index + 1 < units.size()) {
        value /= 1024;
        ++index;
    }
    char buffer[48]{};
    std::snprintf(buffer, sizeof(buffer), index ? "%.1f %s" : "%.0f %s", value, units[index]);
    return buffer;
}

/**
 * @brief Render a compact date for an entry in the overview.
 * @param micros Unix timestamp in microseconds.
 * @return Local time for today or the date of an older revision.
 */
std::string ShortDate(std::int64_t micros) {
    const auto stamp = Date(micros);
    const auto today = Date(static_cast<std::int64_t>(std::time(nullptr)) * 1000000);
    if (stamp.size() >= 17 && stamp.substr(0, 10) == today.substr(0, 10)) {
        return Text("today") + " " + stamp.substr(12, 5);
    }
    return stamp.substr(0, 10);
}

}  // namespace XOS::PocketFolder
