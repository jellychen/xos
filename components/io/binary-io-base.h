/**
 * @file binary-io-base.h
 * @brief Defines shared binary stream operations over byte spans.
 */

#ifndef NXR_IO_BINARY_IO_BASE_H
#define NXR_IO_BINARY_IO_BASE_H

#include "io-base.h"

#include <span>

namespace XOS::IO {

/**
 * @brief Base for streams that exchange bytes and accept caller-owned buffers.
 */
class BinaryIOBase : public IOBase {
public:

    /**
     * @brief Read into writable storage.
     * @param output Borrowed destination.
     * @return Progress and the terminal status.
     */
    [[nodiscard]] virtual Transfer ReadInto(std::span<std::byte> output);

    /**
     * @brief Read with at most one call to the next layer.
     * @param output Borrowed destination.
     * @return Progress and the terminal status.
     */
    [[nodiscard]] virtual Transfer Read1Into(std::span<std::byte> output);

    /**
     * @brief Write from caller-owned storage.
     * @param input Borrowed bytes.
     * @return Progress and the terminal status.
     */
    [[nodiscard]] virtual Transfer Write(std::span<const std::byte> input);

    /**
     * @brief Read up to the requested number of bytes, or through EOF.
     * @param size Maximum bytes, kReadAll for the remainder.
     * @return Owned bytes or an error. On would-block after progress, returns the available bytes.
     */
    [[nodiscard]] virtual Result<Bytes> Read(std::size_t size = kReadAll);

    /**
     * @brief Read through EOF, or the bytes available before would-block.
     * @return Owned bytes or an error.
     */
    [[nodiscard]] Result<Bytes> ReadAll();

    /**
     * @brief Read using at most one transfer from the next layer.
     * @param size Maximum bytes, kReadAll for the default capacity.
     * @return Owned bytes or an error.
     */
    [[nodiscard]] Result<Bytes> Read1(std::size_t size = kReadAll);

    /**
     * @brief Read a line through LF when present.
     * @param size Maximum bytes, including LF.
     * @return Owned line or an error. An empty line in data contains LF.
     */
    [[nodiscard]] virtual Result<Bytes> ReadLine(std::size_t size = kReadAll);

    /**
     * @brief Read lines through EOF or until the byte hint has been reached.
     * @param hint Approximate maximum cumulative bytes, zero for no hint.
     * @return Owned lines or an error.
     */
    [[nodiscard]] Result<std::vector<Bytes>> ReadLines(std::size_t hint = 0);

    /**
     * @brief Write each line verbatim.
     * @param lines Borrowed binary lines. Include any desired terminators.
     * @return Total bytes accepted and terminal status.
     */
    [[nodiscard]] Transfer WriteLines(std::span<const Bytes> lines);
};

}  // namespace XOS::IO

#endif  // NXR_IO_BINARY_IO_BASE_H
