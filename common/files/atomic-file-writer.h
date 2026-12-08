/**
 * @file atomic-file-writer.h
 * @brief Streams a staging file on the destination filesystem before atomic replacement.
 */

#ifndef COMMON_FILES_ATOMIC_FILE_WRITER_H
#define COMMON_FILES_ATOMIC_FILE_WRITER_H

#include "temporary-directory.h"
#include "file.h"

#include <cstdint>
#include <span>

namespace XOS::Common {

/**
 * @brief Owns the private staging file and its directory until publication or cleanup.
 */
class AtomicFileWriter final {
public:

    /**
     * @brief Transfer the staging resources, including any recorded write error.
     * @param other Writer to consume.
     */
    AtomicFileWriter(AtomicFileWriter&&) noexcept = default;

    /**
     * @brief Create a private writer on the destination filesystem.
     * @param destination Absolute path in an existing, trusted parent directory.
     * @return Owning staging writer or a filesystem error.
     */
    [[nodiscard]] static Result<AtomicFileWriter, std::error_code> Open(
        const std::filesystem::path& destination);

    /**
     * @brief Write all supplied bytes. A failed write prevents subsequent publication.
     * @param bytes Borrowed staging bytes.
     * @return Empty status or the first write error.
     */
    [[nodiscard]] std::error_code Write(std::span<const std::uint8_t> bytes) noexcept;

    /**
     * @brief Flush and close the staging file before Publish().
     * @return Empty status or the write, flush or close error.
     */
    [[nodiscard]] std::error_code Flush() noexcept;

    /**
     * @brief Replace the destination after a successful Flush().
     * @return Empty status or the publication error.
     */
    [[nodiscard]] std::error_code Publish();

private:

    /**
     * @brief Adopt the private staging resources.
     * @param destination Owned destination path.
     * @param directory Unique temporary directory containing the file.
     * @param staging Owned path of the staging file for the final rename.
     * @param file Open staging file.
     */
    AtomicFileWriter(
        std::filesystem::path destination,
        TemporaryDirectory    directory,
        std::filesystem::path staging,
        File                  file) noexcept;

    /**
     * @brief Entry to replace on publication.
     */
    std::filesystem::path destination_;
    /**
     * @brief Private staging directory and cleanup owner.
     */
    TemporaryDirectory directory_;
    /**
     * @brief Staging entry to rename.
     */
    std::filesystem::path staging_;
    /**
     * @brief Open regular file, destroyed before the directory.
     */
    File file_;
    /**
     * @brief First write failure, if any.
     */
    std::error_code write_error_;
    /**
     * @brief True after successful flush and close.
     */
    bool flushed_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_ATOMIC_FILE_WRITER_H
