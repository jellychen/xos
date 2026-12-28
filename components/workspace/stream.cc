/**
 * @file stream.cc
 * @brief Processes bounded file chunks for line and checksum operations.
 */

#include "stream.h"
#ifndef COMMON_PORTABLE
#include "../../common/crc/crc32c.h"
#endif

#include <algorithm>
#include <deque>
#include <iterator>
#include <utility>

namespace XOS::Detail {
namespace {

/**
 * @brief Own either the selected lines or the first file error.
 */
using Lines = Workspace::Result<std::vector<std::string>>;

/**
 * @brief Read only enough blocks from the end to satisfy a suffix request.
 * @param file Open regular file, borrowed through the call.
 * @param end Positive initial length in bytes, decreased by each completed read.
 * @param count Positive maximum number of lines.
 * @return Selected lines in file order or an error if a block could not be read completely.
 * @throws std::bad_alloc If line or buffer storage cannot be allocated.
 */
[[nodiscard]] Lines ReadSuffix(const Common::File& file, std::int64_t end, std::size_t count) {
    /*
     * Collect bytes in reverse order to avoid repeatedly prepending to a long line.
     * Only CR directly before an LF belongs to the terminator.
     */
    constexpr std::int64_t   kBlockSize = 64 * 1024;
    Workspace::Bytes         buffer(static_cast<std::size_t>(std::min(end, kBlockSize)));
    std::vector<std::string> lines;
    std::string              pending;
    bool                     terminated = false;
    const auto               finishLine = [&] {
        std::reverse(pending.begin(), pending.end());
        if (terminated && !pending.empty() && pending.back() == '\r') {
            pending.pop_back();
        }
        lines.push_back(std::move(pending));
        pending.clear();
    };

    /*
     * A final LF terminates a real line without starting an extra empty record.
     * A short positioned read means the observed range is no longer available.
     */
    const auto length = end;
    while (end > 0 && lines.size() < count) {
        const auto size = std::min(end, kBlockSize);
        end -= size;
        buffer.resize(static_cast<std::size_t>(size));
        const auto read = file.ReadAtBestEffort(end, buffer);
        if (read.error_ || read.bytes_ != buffer.size()) {
            return Lines::Failure(
                read.error_ ? read.error_ : std::make_error_code(std::errc::io_error));
        }
        for (auto i = size; i > 0 && lines.size() < count; --i) {
            const auto unit = buffer[static_cast<std::size_t>(i - 1)];
            if (unit != '\n') {
                pending.push_back(static_cast<char>(unit));
                continue;
            }
            if (end + i != length) {
                finishLine();
            }
            terminated = true;
        }
    }

    /*
     * At byte zero the first line may itself be empty, as in a file containing one LF.
     */
    if (lines.size() < count) {
        finishLine();
    }
    std::reverse(lines.begin(), lines.end());
    return Lines::Success(std::move(lines));
}

}

/**
 * @brief Split a byte stream at LF boundaries, accepting CRLF across chunks.
 * @param space Workspace owning the path boundary.
 * @param path Relative regular file name.
 * @param count Maximum number of lines.
 * @param tail Retain a suffix instead of a prefix.
 * @return Owned lines with terminators removed or a transfer error.
 * @throws std::bad_alloc If line storage cannot be allocated.
 */
Workspace::Result<std::vector<std::string>> ReadSelectedLines(
    const Workspace&       space,
    const Workspace::Path& path,
    std::size_t            count,
    bool                   tail) {
    /*
     * An empty selection still validates the file. Track the unfinished line across chunks.
     */
    if (tail || !count) {
        const auto file = space.OpenFile(path);
        if (!file) {
            return Lines::Failure(file.GetError());
        }
        if (!count) {
            return Lines::Success(std::vector<std::string>{});
        }
        const auto length = file.GetValue().GetLength();
        if (!length) {
            return Lines::Failure(length.GetError());
        }
        if (length.GetValue() > 0) {
            return ReadSuffix(file.GetValue(), length.GetValue(), count);
        }
    }

    /*
     * Stream prefixes and files whose reported length is zero. Some virtual files
     * still supply bytes when read sequentially despite reporting no stored bytes.
     */
    std::deque<std::string> collected;
    std::string             pending;
    const auto status = space.ReadChunks(path, [&](std::span<const std::uint8_t> bytes) {
        /*
         * Keep empty terminated records, but avoid a phantom record after a final LF.
         */
        for (const auto unit : bytes) {
            if (unit != '\n') {
                pending.push_back(static_cast<char>(unit));
                continue;
            }
            if (!pending.empty() && pending.back() == '\r') {
                pending.pop_back();
            }
            collected.push_back(std::move(pending));
            pending.clear();
            if (!tail && collected.size() == count) {
                return false;
            }
            if (collected.size() > count) {
                collected.pop_front();
            }
        }
        return true;
    });
    if (!status &&
        (tail || collected.size() != count || status.GetError() != std::errc::operation_canceled)) {
        return Lines::Failure(status.GetError());
    }
    if (!pending.empty()) {
        collected.push_back(std::move(pending));
        if (collected.size() > count) {
            collected.pop_front();
        }
    }
    return Lines::Success(std::vector<std::string>(
        std::make_move_iterator(collected.begin()), std::make_move_iterator(collected.end())));
}

/**
 * @brief Extend a CRC32C across a file chunk.
 * @param previous CRC32C of preceding bytes, initially zero.
 * @param bytes Borrowed next chunk.
 * @return Running CRC32C value.
 */
std::uint32_t ExtendChecksum(std::uint32_t previous, std::span<const std::uint8_t> bytes) noexcept {
#ifdef COMMON_PORTABLE
    /*
     * Portable Common builds omit Abseil. Use the reflected Castagnoli polynomial.
     */
    constexpr std::uint32_t kPolynomial = 0x82f63b78U;
    auto                    crc         = ~previous;
    for (auto byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? kPolynomial : 0U);
        }
    }
    return ~crc;
#else
    /*
     * Native builds use the accelerated Common implementation.
     */
    const std::string_view chunk(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return static_cast<std::uint32_t>(Common::ExtendCrc32c(Common::Crc32c(previous), chunk));
#endif
}

}
