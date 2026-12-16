/**
 * @file export.cc
 * @brief Stream an immutable historical file to a new host path.
 */

#include "dev.h"

#include "../platform/storage.h"

#include <algorithm>

namespace XOS::Strata::Dev {

/**
 * @brief Copy one retained version to a new host file in bounded chunks.
 * @param volume Attached source volume.
 * @param file Historical locator from GetFileHistory.
 * @param destination New host path. Existing paths are never overwritten.
 * @return SUCCESS after closing the file, or a failure status.
 * @details The exported copy is plaintext and cannot be revoked by shredding the source.
 */
Status ExportFileVersion(
    const Volume&                volume,
    const FileVersion&           file,
    const std::filesystem::path& destination) {
    const auto& name = destination.native();
    if (name.empty() || name.find(std::filesystem::path::value_type{}) != name.npos) {
        errno = EINVAL;
        return Status::INVALID_ARGUMENT;
    }
    Version info;
    if (volume.StatVersion(file.path_, file.info_.snapshot_, info) < 0) {
        return Detail::Failure();
    }
    if (!info.identity_ || info.identity_ != file.info_.identity_ ||
        info.version_ != file.info_.version_) {
        errno = EINVAL;
        return Status::INVALID_ARGUMENT;
    }

    /*
     * Do not hold the volume mutex across host file operations. If retention or
     * erasure invalidates a view mid-copy, fail and remove the incomplete output.
     */
    std::vector<unsigned char> buffer(std::min<std::int64_t>(info.size_, 1024 * 1024));
    auto*                      output = Platform::OpenCopy(destination);
    if (!output) {
        return Detail::Failure();
    }
    int error = 0;
    for (std::int64_t offset = 0; offset < info.size_;) {
        auto length = std::min<std::int64_t>(buffer.size(), info.size_ - offset);
        auto read = volume.PreadVersion(file.path_, info.snapshot_, buffer.data(), length, offset);
        if (read != length) {
            error = read < 0 ? errno : EIO;
            break;
        }
        auto count = static_cast<std::size_t>(read);
        if (std::fwrite(buffer.data(), 1, count, output) != count) {
            error = errno ? errno : EIO;
            break;
        }
        offset += read;
    }
    if (std::fclose(output) && !error) {
        error = errno ? errno : EIO;
    }
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(destination, ignored);
        errno = error;
        return Detail::Failure();
    }
    return Status::SUCCESS;
}

}
