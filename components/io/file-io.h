/**
 * @file file-io.h
 * @brief Declares descriptor-backed raw binary I/O.
 */

#ifndef NXR_IO_FILE_IO_H
#define NXR_IO_FILE_IO_H

#include "mode.h"
#include "raw-io-base.h"

#include <filesystem>
#include <memory>

namespace XOS::IO {

/**
 * @brief Custom descriptor opener. A successful call transfers ownership to the stream.
 */
using FileOpener = Result<int> (*)(const std::filesystem::path&, int);

/**
 * @brief Raw stream over an OS file descriptor, including sequential pipes.
 */
class FileIO final : public RawIOBase {
public:

    /**
     * @brief Release an owned descriptor on destruction.
     */
    ~FileIO() override;

    /**
     * @brief Open a path or use the application-supplied opener.
     * @param path Native filesystem path.
     * @param mode Parsed access and creation policy.
     * @param opener Optional custom opener taking native flags.
     * @return Owned stream or an error.
     */
    [[nodiscard]] static Result<std::unique_ptr<FileIO>>
    Open(const std::filesystem::path& path, Mode mode, FileOpener opener = nullptr);

    /**
     * @brief Wrap an existing descriptor without truncating it.
     * @param descriptor Live native descriptor.
     * @param mode Allowed stream access.
     * @param closeDescriptor Whether ownership transfers on success.
     * @return Stream or an error. Ownership stays with the caller on failure.
     */
    [[nodiscard]] static Result<std::unique_ptr<FileIO>>
    FromDescriptor(int descriptor, Mode mode, bool closeDescriptor = true);

    /**
     * @brief Take responsibility for closing a descriptor originally borrowed by this stream.
     * @pre This stream is open and the caller is transferring exclusive ownership.
     */
    void AdoptDescriptor() noexcept;

    /**
     * @brief Report read access.
     * @return True when the open stream allows reading.
     */
    [[nodiscard]] bool IsReadable() const noexcept override;

    /**
     * @brief Report write access.
     * @return True when the open stream allows writing.
     */
    [[nodiscard]] bool IsWritable() const noexcept override;

    /**
     * @brief Report whether the descriptor supports seeking.
     * @return True when the descriptor is open and seekable.
     */
    [[nodiscard]] bool IsSeekable() const noexcept override;

    /**
     * @brief Check whether the descriptor refers to a terminal.
     * @return Terminal status or an error.
     */
    [[nodiscard]] Result<bool> IsTTY() const override;

    /**
     * @brief Borrow the descriptor.
     * @return Descriptor valid until close or a closed-stream error.
     */
    [[nodiscard]] Result<int> GetDescriptor() const override;

    /**
     * @brief Perform one native read.
     * @param output Borrowed destination.
     * @return Bytes transferred and the native error, if any.
     */
    [[nodiscard]] Transfer ReadInto(std::span<std::byte> output) override;

    /**
     * @brief Perform one native write.
     * @param input Borrowed source.
     * @return Bytes transferred and the native error, if any.
     */
    [[nodiscard]] Transfer Write(std::span<const std::byte> input) override;

    /**
     * @brief Reposition the descriptor without extending the file.
     * @param offset Byte distance from origin.
     * @param origin Seek origin.
     * @return Native cursor or an error.
     */
    [[nodiscard]] Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN) override;

    /**
     * @brief Resize the file and retain the descriptor cursor.
     * @param size New byte length or the current position.
     * @return New byte length or an error.
     */
    [[nodiscard]] Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {}) override;

    /**
     * @brief Disarm the stream and close the descriptor if owned.
     * @return Empty status or the native close error.
     */
    [[nodiscard]] std::error_code Close() override;

private:

    /**
     * @brief Wrap a validated descriptor.
     * @param descriptor Live native descriptor.
     * @param mode Stream access and append policy.
     * @param closeDescriptor Whether the stream owns the descriptor.
     * @param seekable Whether the native cursor is available.
     */
    FileIO(int descriptor, Mode mode, bool closeDescriptor, bool seekable) noexcept;

    /**
     * @brief Native descriptor while open.
     */
    int descriptor_;

    /**
     * @brief Declared stream access.
     */
    Mode mode_;

    /**
     * @brief Whether Close releases the native descriptor.
     */
    bool owns_descriptor_;

    /**
     * @brief Whether the underlying descriptor permits seek operations.
     */
    bool seekable_;

    // A supplied descriptor may lack the native append flag.
    bool seek_before_write_;
};

}  // namespace XOS::IO

#endif  // NXR_IO_FILE_IO_H
