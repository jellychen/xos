/**
 * @file proc-storage.cc
 * @brief Reads mount metadata from the Linux process's mount namespace.
 */

#include "../../storage-internal.h"
#include "../../backend-internal.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Unescapes the whitespace and backslash sequences emitted by mountinfo.
 * @param field Native mountinfo field.
 * @return Its original bytes.
 */
std::string DecodeMountField(std::string_view field) {
    std::string result;
    result.reserve(field.size());
    while (!field.empty()) {
        if (field.starts_with("\\040")) {
            result.push_back(' ');
        } else if (field.starts_with("\\011")) {
            result.push_back('\t');
        } else if (field.starts_with("\\012")) {
            result.push_back('\n');
        } else if (field.starts_with("\\134")) {
            result.push_back('\\');
        } else {
            result.push_back(field.front());
            field.remove_prefix(1);
            continue;
        }
        field.remove_prefix(4);
    }
    return result;
}

/**
 * @brief Checks the access mode that heads the kernel's comma-separated option list.
 * @param options Mount or filesystem-wide options from mountinfo.
 * @return True when the access mode is read-only.
 */
bool ReadOnly(std::string_view options) {
    return options == "ro" || options.starts_with("ro,");
}

/**
 * @brief Parses one mountinfo record, including entries with escaped mount paths.
 * @param line One owned input line from procfs.
 * @return A decoded record, or no value for a malformed line.
 */
std::optional<StorageVolumeInfo> ParseMount(std::string line) {
    std::istringstream fields(std::move(line));
    StorageVolumeInfo  info;
    std::string        parent, device, root, point, options, field, filesystemOptions;
    if (!(fields >> info.id_ >> parent >> device >> root >> point >> options)) {
        return std::nullopt;
    }
    // Optional propagation and mount attributes end with a standalone separator.
    while (fields >> field && field != "-") {
    }
    if (field != "-" || !(fields >> info.filesystem_ >> info.source_ >> filesystemOptions)) {
        return std::nullopt;
    }

    info.mount_points_.emplace_back(DecodeMountField(point));
    info.source_    = DecodeMountField(info.source_);
    info.read_only_ = ReadOnly(options) || ReadOnly(filesystemOptions);
    constexpr std::array<std::string_view, 9> kRemoteTypes{
        "nfs", "nfs4", "cifs", "smb3", "fuse.sshfs", "sshfs", "ceph", "afs", "ncpfs"};
    if (std::find(kRemoteTypes.begin(), kRemoteTypes.end(), info.filesystem_) !=
        kRemoteTypes.end()) {
        info.local_ = false;
    }
    return info;
}

}  // namespace

/**
 * @brief Reads the kernel's mount table without walking mounted filesystems.
 * @return An owned inventory in mount table order or an error reading procfs.
 */
Result<std::vector<StorageVolumeInfo>> ReadNativeStorageVolumes() {
    std::ifstream file("/proc/self/mountinfo");
    if (!file) {
        return Unavailable("The Linux mount table is unavailable");
    }
    std::vector<StorageVolumeInfo> volumes;
    for (std::string line; std::getline(file, line);) {
        auto mount = ParseMount(std::move(line));
        if (!mount) {
            return Error{ErrorCode::SYSTEM_ERROR, "Invalid Linux mount table record"};
        }
        volumes.push_back(std::move(*mount));
    }
    if (!file.eof()) {
        return Error{ErrorCode::SYSTEM_ERROR, "Could not read the Linux mount table"};
    }
    return volumes;
}

}  // namespace XOS::Platform::Internal
