/**
 * @file util.cc
 * @brief Implements bounded whole-file reads over the shared regular-file owner.
 */

#include "util.h"
#include "file-native.h"
#include "file.h"
#include "../thread/scoped-blocking-call.h"

#include <algorithm>
#include <utility>

namespace XOS::Common {

/**
 * @brief Read through EOF directly into the result storage while enforcing the byte limit.
 * @param path Path to the regular file.
 * @param maxBytes Maximum output length in bytes.
 * @return Contents including embedded NUL bytes or an error code.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
Result<std::vector<std::uint8_t>, std::error_code> ReadFile(
    const std::filesystem::path& path,
    std::size_t                  maxBytes) {
    using Contents = Result<std::vector<std::uint8_t>, std::error_code>;
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const auto               file = File::Open(path);
    if (!file) {
        return Contents::Failure(file.GetError());
    }
    const auto& opened = file.GetValue();
    const auto  length = opened.GetLength();
    if (!length) {
        return Contents::Failure(length.GetError());
    }
    constexpr std::size_t     kGrowthChunk = 16 * 1024;
    std::vector<std::uint8_t> output;
    maxBytes          = std::min(maxBytes, output.max_size());
    const auto handle = opened.GetNativeHandle();
    if (!std::cmp_greater(length.GetValue(), maxBytes)) {
        output.resize(static_cast<std::size_t>(length.GetValue()));
    } else {
#ifdef _WIN32
        return Contents::Failure(std::make_error_code(std::errc::file_too_large));
#else
        // A virtual file can advertise a page of storage even when its contents are shorter.
        // Confirm oversized regular files with one positioned read that preserves the cursor.
        std::uint8_t byte;
        const auto   probe = Detail::ReadNativeFile(
            handle, static_cast<std::int64_t>(maxBytes), std::span(&byte, 1));
        if (probe && probe.GetValue() != 0) {
            return Contents::Failure(std::make_error_code(std::errc::file_too_large));
        }
        // Unseekable files and files shorter than their metadata still get a bounded stream read.
        output.resize(std::min(maxBytes, kGrowthChunk));
#endif
    }

    // Preserve stream reads for regular virtual files that report zero length or cannot seek.
    std::size_t used = 0;
    for (;;) {
        if (used < output.size()) {
            const auto read = Detail::ReadNativeFile(handle, -1, std::span(output).subspan(used));
            if (!read) {
                return Contents::Failure(read.GetError());
            }
            if (read.GetValue() == 0) {
                output.resize(used);
                return Contents::Success(std::move(output));
            }
            used += read.GetValue();
            continue;
        }

        // Probe EOF before growing or deciding that the file exceeds the caller's bound.
        std::uint8_t extra;
        const auto   read = Detail::ReadNativeFile(handle, -1, std::span(&extra, 1));
        if (!read) {
            return Contents::Failure(read.GetError());
        }
        if (read.GetValue() == 0) {
            return Contents::Success(std::move(output));
        }
        if (used == maxBytes) {
            return Contents::Failure(std::make_error_code(std::errc::file_too_large));
        }
        output.resize(used + std::min(maxBytes - used, kGrowthChunk));
        output[used++] = extra;
    }
}

}  // namespace XOS::Common
