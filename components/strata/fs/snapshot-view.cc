/**
 * @file snapshot-view.cc
 * @brief Checked whole-file helpers for immutable historical selections.
 */

#include "snapshot-view.h"

#include "history.h"

namespace XOS::Strata::Dev {

/**
 * @brief Resolve a regular file before allocating space or opening a host destination.
 * @param path Historical file name.
 * @param bytes Receives the complete contents, empty on failure.
 * @param limit Maximum permitted bytes in the result.
 * @return SUCCESS or the lookup, allocation limit or transfer error.
 */
Status SnapshotView::ReadFile(
    const std::string&          path,
    std::vector<unsigned char>& bytes,
    std::size_t                 limit) const {
    return volume_.ReadFileVersion(path, version_, bytes, limit) == 0 ? Status::SUCCESS
                                                                      : Detail::Failure();
}

/**
 * @brief Resolve the historical locator before streaming through the shared exporter.
 * @param path Historical file name.
 * @param destination New plaintext host file.
 * @return SUCCESS or the first lookup or export error.
 */
Status SnapshotView::ExportFile(const std::string& path, const std::filesystem::path& destination)
    const {
    FileVersion file;
    const auto  status = Stat(path, file.info_);
    if (status != Status::SUCCESS) {
        return status;
    }
    if (XOS::Strata::Detail::IsDirectory(file.info_)) {
        return Status::IS_DIRECTORY;
    }
    file.path_ = path;
    return Dev::ExportFileVersion(volume_, file, destination);
}

}
