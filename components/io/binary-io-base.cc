/**
 * @file binary-io-base.cc
 * @brief Implements binary read, line, and write helpers.
 */

#include "binary-io-base.h"

#include <algorithm>

namespace XOS::IO {

/**
 * @brief Supply the unsupported read default.
 * @param output Unused destination.
 * @return No progress and the stream error.
 */
Transfer BinaryIOBase::ReadInto(std::span<std::byte> /*output*/) {
    return {0, Unavailable()};
}

/**
 * @brief Dispatch a one-transfer read to the stream.
 * @param output Borrowed destination.
 * @return Bytes transferred and the terminal status.
 */
Transfer BinaryIOBase::Read1Into(std::span<std::byte> output) {
    return ReadInto(output);
}

/**
 * @brief Supply the unsupported write default.
 * @param input Unused source.
 * @return No progress and the stream error.
 */
Transfer BinaryIOBase::Write(std::span<const std::byte> /*input*/) {
    return {0, Unavailable()};
}

/**
 * @brief Accumulate bytes through the requested limit or EOF.
 * @param size Maximum byte count, or kReadAll.
 * @return Bytes read, or a terminal error.
 */
Result<Bytes> BinaryIOBase::Read(std::size_t size) {
    if (!IsReadable()) {
        return Result<Bytes>::Failure(Unavailable());
    }

    Bytes bytes;
    // Grow only as data arrives to avoid reserving untrusted size hints.
    while (bytes.size() < size) {
        const auto start = bytes.size();
        const auto count = std::min({size - start, kDefaultBufferSize, bytes.max_size() - start});
        if (count == 0) {
            return Result<Bytes>::Failure(std::make_error_code(std::errc::value_too_large));
        }
        bytes.resize(start + count);
        const auto step = ReadInto(std::span(bytes).subspan(start));
        bytes.resize(start + step.count_);
        if (step.error_ && (!WouldBlock(step.error_) || bytes.empty())) {
            return Result<Bytes>::Failure(step.error_);
        }
        if (step.error_ || step.count_ == 0) {
            break;
        }
    }
    return Result<Bytes>::Success(std::move(bytes));
}

/**
 * @brief Consume the rest of the stream.
 * @return Bytes read or a terminal error.
 */
Result<Bytes> BinaryIOBase::ReadAll() {
    return Read(kReadAll);
}

/**
 * @brief Allocate the destination of a single transfer.
 * @param size Maximum byte count or the default-capacity sentinel.
 * @return Bytes read or a terminal error.
 */
Result<Bytes> BinaryIOBase::Read1(std::size_t size) {
    Bytes      bytes(size == kReadAll ? kDefaultBufferSize : size);
    const auto step = Read1Into(bytes);
    if (step.error_ && (!WouldBlock(step.error_) || step.count_ == 0)) {
        return Result<Bytes>::Failure(step.error_);
    }
    bytes.resize(step.count_);
    return Result<Bytes>::Success(std::move(bytes));
}

/**
 * @brief Read through LF without consuming bytes after it.
 * @param size Maximum byte count.
 * @return Owned line or a terminal error.
 */
Result<Bytes> BinaryIOBase::ReadLine(std::size_t size) {
    if (!IsReadable()) {
        return Result<Bytes>::Failure(Unavailable());
    }
    Bytes line;
    while (line.size() < size) {
        std::byte  byte{};
        const auto step = ReadInto(std::span(&byte, 1));
        if (step.count_ != 0) {
            line.push_back(byte);
        }
        if (step.error_ && (!WouldBlock(step.error_) || line.empty())) {
            return Result<Bytes>::Failure(step.error_);
        }
        if (step.error_ || step.count_ == 0 || byte == std::byte{'\n'}) {
            break;
        }
    }
    return Result<Bytes>::Success(std::move(line));
}

/**
 * @brief Accumulate complete lines until the hint or EOF.
 * @param hint Approximate byte limit, zero for all lines.
 * @return Lines or an error.
 */
Result<std::vector<Bytes>> BinaryIOBase::ReadLines(std::size_t hint) {
    std::vector<Bytes> lines;
    auto               remaining = hint;
    for (;;) {
        auto line = ReadLine();
        if (!line) {
            if (WouldBlock(line.GetError()) && !lines.empty()) {
                break;
            }
            return Result<std::vector<Bytes>>::Failure(line.GetError());
        }
        const auto count = line.GetValue().size();
        if (count == 0) {
            break;
        }
        lines.push_back(std::move(line).GetValue());
        if (hint != 0 && count >= remaining) {
            break;
        }
        remaining -= std::min(remaining, count);
    }
    return Result<std::vector<Bytes>>::Success(std::move(lines));
}

/**
 * @brief Transfer all line contents, accounting for short writes.
 * @param lines Borrowed lines to write without modification.
 * @return Total progress and the terminal status.
 */
Transfer BinaryIOBase::WriteLines(std::span<const Bytes> lines) {
    Transfer total;
    for (const auto& line : lines) {
        auto rest = std::span<const std::byte>(line);
        while (!rest.empty()) {
            const auto step = Write(rest);
            total.count_ += step.count_;
            if (step.error_ || step.count_ == 0) {
                total.error_ =
                    step.error_ ? step.error_ : std::make_error_code(std::errc::io_error);
                return total;
            }
            rest = rest.subspan(step.count_);
        }
    }
    return total;
}

}  // namespace XOS::IO
