/**
 * @file preview.cc
 * @brief Read a bounded live or historical file without creating host copies.
 */

#include "preview.h"

#include <array>

namespace XOS::PocketFolder {

/**
 * @brief Read preview bytes from only the requested live or retained file.
 * @param workspace Borrowed during a directory read.
 * @param path Absolute name at the requested revision.
 * @param version Immutable snapshot or zero for the current workspace.
 * @param limit Byte ceiling, including for a growing live file.
 * @param bytes Receives the complete file, empty on failure.
 * @return SUCCESS, TOO_LARGE or the storage error.
 */
Status PreviewBytes(
    Workspace&                  workspace,
    const std::string&          path,
    std::int64_t                version,
    std::size_t                 limit,
    std::vector<unsigned char>& bytes) {
    bytes.clear();
    if (version) {
        return workspace.At(version).ReadFile(path, bytes, limit);
    }

    /*
     * Use a descriptor and probe one extra byte instead of trusting the size
     * from the directory listing. A mounted editor can replace the file.
     */
    Strata::Dev::File file(workspace);
    auto              status = file.Open(path);
    if (status != Status::SUCCESS) {
        return status;
    }
    std::array<unsigned char, 16384> chunk;
    while (status == Status::SUCCESS) {
        std::size_t copied = 0;
        status             = file.Read(chunk, copied);
        if (status == Status::SUCCESS && !copied) {
            return Status::SUCCESS;
        }
        if (copied > limit - bytes.size()) {
            status = Status::TOO_LARGE;
            break;
        }
        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + copied);
    }
    bytes.clear();
    return status;
}

/**
 * @brief Read only the beginning of a live or historical document for the inspector.
 * @param workspace Workspace borrowed from the active directory.
 * @param path Absolute file path in this workspace.
 * @param version Snapshot identifier or zero for live content.
 * @param bytes Receives a bounded prefix and one byte of lookahead for UTF-8 truncation.
 * @return Read status, with no partial bytes on failure.
 */
Status PreviewPrefix(
    Workspace&                  workspace,
    const std::string&          path,
    std::int64_t                version,
    std::vector<unsigned char>& bytes) {
    bytes.resize(2049);
    std::size_t copied = 0;
    Status      status;
    if (version) {
        status = workspace.At(version).Read(path, bytes, copied);
    } else {
        Strata::Dev::File file(workspace);
        status = file.Open(path);
        if (status == Status::SUCCESS) {
            status = file.Read(bytes, copied);
        }
    }
    bytes.resize(status == Status::SUCCESS ? copied : 0);
    return status;
}

/**
 * @brief Anchor the history lookup before resolving aliases across retained snapshots.
 * @param workspace Attached directory workspace.
 * @param path Absolute name as shown in this view.
 * @param version Selected snapshot or zero for the live view.
 * @param records Receives newest-first identity matches.
 * @return SUCCESS or the storage error.
 */
Status FileRecords(
    Workspace&                        workspace,
    const std::string&                path,
    std::int64_t                      version,
    std::vector<Strata::FileVersion>& records) {
    records.clear();
    return version ? workspace.At(version).GetFileHistory(path, records)
                   : workspace.GetFileHistory(path, records);
}

}  // namespace XOS::PocketFolder
