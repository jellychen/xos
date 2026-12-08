/**
 * @file audio-muxer.h
 * @brief Owns a single-container FFmpeg output and its publication.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_MUXER_H
#define NXR_COMPONENTS_AUDIO_AUDIO_MUXER_H

#include "audio-byte-io.h"
#include "ffmpeg.h"
#include "../../common/files/file.h"
#include "../../common/files/temporary-directory.h"
#include <net/core/stop-token.h>

#include <exception>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace XOS::Detail {

/**
 * @brief Stages file and memory output or writes to application-owned seekable storage.
 */
class AudioMuxer final {
public:

    /**
     * @brief Select a container and remember the destination for atomic publication.
     * @param path Final local output path.
     * @param format Muxer name, or empty to infer it from path.
     */
    AudioMuxer(const std::filesystem::path& path, const std::string& format);

    /**
     * @brief Select a container with a bounded, staged memory destination.
     * @param bytes Vector replaced after finalization.
     * @param format Explicit muxer name.
     * @param limit Maximum encoded output in bytes.
     */
    AudioMuxer(std::vector<std::byte>& bytes, const std::string& format, std::size_t limit);

    /**
     * @brief Select a container writing to caller-owned storage.
     * @param write Positional write callback.
     * @param format Explicit muxer name.
     */
    AudioMuxer(AudioWriteBytes write, const std::string& format);

    /**
     * @brief Release I/O and discard any unpublished file or buffer.
     */
    ~AudioMuxer();

    /**
     * @brief Access the muxer to add streams, metadata, and packets.
     * @return FFmpeg output context owned by this muxer.
     */
    [[nodiscard]] AVFormatContext* Format() const noexcept;

    /**
     * @brief Open the selected destination and write the container header.
     */
    void WriteHeader();

    /**
     * @brief Write a packet with timestamps already expressed in the output stream time base.
     * @param packet Packet whose reference is consumed by FFmpeg.
     */
    void WritePacket(AVPacket* packet);

    /**
     * @brief Complete the container and publish any staged output.
     * @param stop Optional cancellation signal checked before publication.
     */
    void Finish(Net::StopToken stop = {});

private:

    /**
     * @brief Create a context for a container with exactly one output destination.
     * @param format Explicit muxer name, if provided.
     * @param filename Destination basename for format inference.
     */
    void Open(const std::string& format, const std::string& filename);

    /**
     * @brief Surface a preserved callback exception or an FFmpeg error.
     * @param status FFmpeg operation status.
     * @param operation Description used for FFmpeg failures.
     */
    void Check(int status, const char* operation) const;

    /**
     * @brief Send one AVIO block to the active positional destination.
     * @param opaque Muxer owning this callback.
     * @param data Borrowed output bytes.
     * @param count Number of bytes to write.
     * @return Number of bytes written or an FFmpeg error.
     */
    static int WriteBytes(
        void* opaque,
#if FF_API_AVIO_WRITE_NONCONST
        std::uint8_t* data,
#else
        const std::uint8_t* data,
#endif
        int count) noexcept;

    /**
     * @brief Change the virtual write cursor or query the logical output size.
     * @param opaque Muxer owning this callback.
     * @param offset Byte displacement.
     * @param origin Seek origin and FFmpeg flags.
     * @return New offset, logical size, or an FFmpeg error.
     */
    static std::int64_t SeekBytes(void* opaque, std::int64_t offset, int origin) noexcept;

    /**
     * @brief File paths and sandbox for a destination staged alongside the final file.
     */
    std::filesystem::path                           destination_;
    std::optional<XOS::Common::TemporaryDirectory> staging_;
    std::filesystem::path                           temporary_;
    Common::File                                    file_;

    /**
     * @brief Optional in-memory destination and its private staging buffer.
     */
    std::vector<std::byte>* result_{};
    std::vector<std::byte>  bytes_;

    /**
     * @brief Callback destination, logical offsets, and last callback failure.
     */
    AudioWriteBytes    write_;
    std::int64_t       limit_{std::numeric_limits<std::int64_t>::max()};
    std::int64_t       cursor_{};
    std::int64_t       length_{};
    std::exception_ptr write_error_;

    /**
     * @brief Format and custom AVIO handles owned by the muxer.
     */
    std::unique_ptr<AVFormatContext, decltype(&avformat_free_context)> format_{
        nullptr,
        avformat_free_context};
    AVIOContext* io_{};
};

}  // namespace XOS::Detail

#endif
