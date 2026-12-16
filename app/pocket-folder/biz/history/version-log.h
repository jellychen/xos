/**
 * @file version-log.h
 * @brief Validates version notes independently of the input method.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_VERSION_LOG_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_VERSION_LOG_H

#include <common/strings/utf8.h>
#include <components/strata/fs/dev-cxx.h>

namespace XOS::PocketFolder {

/**
 * @brief Maximum number of Unicode scalar values in a PocketFolder note.
 */
inline constexpr std::size_t kLogLimit = 2048;

/**
 * @brief Display legacy titles or the first non-empty log line without storing it twice.
 * @param snapshot Retained version metadata.
 * @return Display name, empty when the log is blank.
 */
[[nodiscard]] inline std::string VersionCaption(const Strata::Snapshot& snapshot) {
    if (!snapshot.label_.empty()) {
        return snapshot.label_;
    }
    const auto& note  = snapshot.message_;
    const auto  start = note.find_first_not_of(" \r\n\t");
    if (start == std::string::npos) {
        return {};
    }
    return note.substr(start, note.find_first_of("\r\n", start) - start);
}

/**
 * @brief Validate the same text used by the live counter and the storage boundary.
 * @param text Complete UTF-8 note, including any line breaks.
 * @return True when every scalar fits in the on-disk message.
 */
[[nodiscard]] inline bool ValidLog(std::string_view text) noexcept {
    static_assert(kLogLimit * 4 <= Strata::kSnapshotMessageBytes);
    return text.size() <= kLogLimit * 4 && text.find('\0') == text.npos &&
           Common::CountUtf8(text).value_or(kLogLimit + 1) <= kLogLimit;
}

/**
 * @brief Create one whole-workspace version after checking the user-supplied fields.
 * @param workspace Open workspace to publish.
 * @param label Optional short name.
 * @param message Note collected by the editor.
 * @return Storage status, including the unchanged-workspace result.
 */
[[nodiscard]] inline Strata::Dev::Status SaveVersion(
    Strata::Dev::Workspace& workspace,
    const std::string&      label,
    const std::string&      message) {
    if (!ValidLog(message) || !Common::IsValidUtf8(label)) {
        return Strata::Dev::Status::INVALID_ARGUMENT;
    }
    std::int64_t version = 0;
    return workspace.CreateVersion(version, label, message);
}

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_VERSION_LOG_H
