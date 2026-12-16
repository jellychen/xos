/**
 * @file entries.cc
 * @brief Applies live workspace edits without silently replacing another file.
 */

#include "entries.h"
#include <components/strata/platform/storage.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <vector>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Transfer buffer size, independent of the input length.
 */
constexpr std::size_t kChunk = 1024 * 1024;

/**
 * @brief Run a namespace mutation using the same transaction semantics as Workspace::WriteFile.
 * @param workspace Live workspace.
 * @param operation Checked native operation.
 * @return Typed storage result.
 */
template <class Operation>
Status Batch(Workspace& workspace, const Operation& operation) {
    return workspace.Native().Batch(operation) == 0 ? Status::SUCCESS
                                                    : Strata::Dev::Detail::Failure();
}
}

/**
 * @brief Create a new text file without replacing an existing entry.
 * @param workspace Live workspace.
 * @param path Destination inside the workspace.
 * @param text UTF-8 content.
 * @return Result of the exclusive write.
 */
Status CreateText(Workspace& workspace, const std::string& path, std::string_view text) {
    return Batch(workspace, [&](Strata::Volume& volume) {
        const auto fd = volume.Open(path, O_WRONLY | O_CREAT | O_EXCL);
        if (fd < 0) {
            return -1;
        }
        if (!text.empty() &&
            volume.Write(fd, text.data(), text.size()) != static_cast<std::int64_t>(text.size())) {
            return -1;
        }
        return volume.Close(fd);
    });
}

/**
 * @brief Rename a live entry only if the target is vacant.
 * @param workspace Live workspace.
 * @param from Absolute source path.
 * @param to New absolute path.
 * @return Result of the namespace change.
 */
Status RenameEntry(Workspace& workspace, const std::string& from, const std::string& to) {
    return workspace.Native().RenameExclusive(from, to) == 0 ? Status::SUCCESS
                                                             : Strata::Dev::Detail::Failure();
}

/**
 * @brief Import a host file in chunks with exclusive creation and rollback on failure.
 * @param workspace Live workspace.
 * @param source Host file.
 * @param destination New workspace path.
 * @return Import status.
 */
Status ImportFile(
    Workspace&                   workspace,
    const std::filesystem::path& source,
    const std::string&           destination) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(source, error)) {
        return Status::INVALID_ARGUMENT;
    }
    const auto size = std::filesystem::file_size(source, error);
    if (error) {
        return Status::IO_ERROR;
    }
    std::ifstream input(source, std::ios::binary);
    if (!input) {
        return Status::ACCESS_DENIED;
    }
    std::vector<char> buffer(kChunk);
    return Batch(workspace, [&](Strata::Volume& volume) {
        const auto fd = volume.Open(destination, O_WRONLY | O_CREAT | O_EXCL);
        if (fd < 0) {
            return -1;
        }
        auto left = size;
        while (left) {
            const auto amount =
                static_cast<std::streamsize>(std::min<std::uintmax_t>(left, buffer.size()));
            if (!input.read(buffer.data(), amount)) {
                errno = EIO;
                return -1;
            }
            if (volume.Write(fd, buffer.data(), amount) != amount) {
                return -1;
            }
            left -= amount;
        }
        if (input.peek() != std::char_traits<char>::eof() || input.bad()) {
            errno = EIO;
            return -1;
        }
        return volume.Close(fd);
    });
}

/**
 * @brief Export live data to a new host file, preserving existing destinations.
 * @param workspace Live workspace.
 * @param path Source path.
 * @param destination Fresh host path.
 * @return Copy and close status.
 */
Status ExportLive(
    Workspace&                   workspace,
    const std::string&           path,
    const std::filesystem::path& destination) {
    Strata::Dev::File file(workspace);
    auto              result = file.Open(path);
    if (result != Status::SUCCESS) {
        return result;
    }
    std::vector<unsigned char> buffer(kChunk);
    auto*                      output = Strata::Platform::OpenCopy(destination);
    if (!output) {
        return Strata::Dev::Detail::Failure();
    }
    while (result == Status::SUCCESS) {
        std::size_t copied = 0;
        result             = file.Read(buffer, copied);
        if (result != Status::SUCCESS || !copied) {
            break;
        }
        if (std::fwrite(buffer.data(), 1, copied, output) != copied) {
            result = errno == ENOSPC ? Status::NO_SPACE : Status::IO_ERROR;
        }
    }
    if (std::fclose(output) != 0 && result == Status::SUCCESS) {
        result = errno == ENOSPC ? Status::NO_SPACE : Status::IO_ERROR;
    }
    if (result != Status::SUCCESS) {
        std::error_code ignored;
        std::filesystem::remove(destination, ignored);
    }
    return result;
}

}  // namespace XOS::PocketFolder
