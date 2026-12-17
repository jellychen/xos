/**
 * @file media-input.h
 * @brief Opens one seekable local source for video decoding or remuxing.
 */

#ifndef XOS_AV_VIDEO_MEDIA_INPUT_H
#define XOS_AV_VIDEO_MEDIA_INPUT_H

#include "../error.h"
#include "video-info.h"
#include "media-source.h"
#include <exception>
#include "common/files/file.h"
#include "common/thread/stop-token.h"
#include "../audio/ffmpeg.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>

namespace XOS::Detail {
class HttpAudioSource;
}

namespace XOS::AV::Detail {

/**
 * @brief Owns a demuxer over a single local file with portable positional I/O.
 */
class MediaInput final {
public:

    /**
     * @brief Probe a seekable local media file.
     * @param path Path to the source file.
     * @param stop Optional cooperative I/O cancellation signal.
     * @param operation Optional per-request cancellation for initial probing.
     */
    explicit MediaInput(
        const std::filesystem::path& path,
        Common::StopToken            stop      = {},
        Common::StopToken            operation = {});

    /**
     * @brief Open an owned file, memory or HTTP(S) source.
     * @param source Media source description.
     * @param stop Lifetime cancellation token.
     * @param operation Optional cancellation for initial probing.
     * @param waiting Optional video range observer.
     */
    explicit MediaInput(
        const MediaSource&        source,
        Common::StopToken         stop      = {},
        Common::StopToken         operation = {},
        std::function<void(bool)> waiting   = {});

    /**
     * @brief Close the demuxer and release its I/O buffer.
     */
    ~MediaInput();

    /**
     * @brief Borrow the probed context while this input is alive.
     * @return The opened FFmpeg context.
     */
    [[nodiscard]] AVFormatContext* Format() const noexcept;

    /**
     * @brief Select a stream of the requested media type.
     * @param type Audio or video.
     * @param track Absolute index, or no value to select the default.
     * @return Borrowed track, or null for a missing default.
     */
    [[nodiscard]] AVStream* Find(AVMediaType type, std::optional<int> track = {}) const;

    /**
     * @brief Query a stream's start on the normalized container timeline.
     * @param stream Stream belonging to this input.
     * @return Stream offset from the container start.
     */
    [[nodiscard]] MediaTime Start(const AVStream& stream) const noexcept;

    /**
     * @brief Read a packet and check the cancellation signal.
     * @param packet Destination for the next demuxed packet.
     * @return True for a packet or false at EOF.
     */
    bool Read(AVPacket* packet);

    /**
     * @brief Reposition to a keyframe at or before the target time.
     * @param stream Stream used for the demuxer index.
     * @param time Container-relative presentation time.
     */
    void Seek(const AVStream& stream, MediaTime time);

    /**
     * @brief Look up the index timestamp, which can precede the keyframe's presentation time.
     * @param stream Track whose index to search.
     * @param time Container-relative target.
     * @return Indexed time at or before the target, if available.
     */
    [[nodiscard]] std::optional<MediaTime> KeyframeAtOrBefore(AVStream& stream, MediaTime time)
        const noexcept;

    /**
     * @brief Reprobe the original open file using a new demuxer at byte zero.
     * @details If reopening fails, retain the previous demuxer and its descriptors.
     */
    void Restart();

    /**
     * @brief Associate per-request cancellation with this input on its owner thread.
     * @param stop Token in addition to the source's lifetime cancellation.
     * @param transfersOnly During dragging, interrupt only blocking HTTP reads inside the demuxer.
     */
    void SetOperationStop(Common::StopToken stop, bool transfersOnly = false) noexcept;

    /**
     * @brief Convert stream ticks to container-relative time.
     * @param stream Stream defining the timestamp units.
     * @param ticks A valid stream timestamp.
     * @return Signed time relative to the container origin.
     */
    [[nodiscard]] MediaTime ToTime(const AVStream& stream, std::int64_t ticks) const noexcept;

private:

    /**
     * @brief Allow FFmpeg to read the opened file.
     * @param opaque Borrowed input.
     * @param data Destination bytes.
     * @param count Requested bytes.
     * @return Bytes read, EOF, or a negative FFmpeg error.
     */
    static int ReadBytes(void* opaque, std::uint8_t* data, int count) noexcept;

    /**
     * @brief Implement seeking and original input length queries.
     * @param opaque Borrowed input.
     * @param offset Requested byte offset.
     * @param origin Seek origin and FFmpeg flags.
     * @return Resulting offset, file length, or a negative FFmpeg error.
     */
    static std::int64_t SeekBytes(void* opaque, std::int64_t offset, int origin) noexcept;

    /**
     * @brief Close FFmpeg state and release the custom AVIO context.
     */
    void Close() noexcept;

    /**
     * @brief Probe the existing file with a fresh FFmpeg context.
     */
    void Open();

    /**
     * @brief Inspect whether either lifetime or per-request cancellation was requested.
     * @return True if the demuxer should stop.
     */
    [[nodiscard]] bool IsCancelled() const noexcept;

    /**
     * @brief Report cancellation as a typed error.
     */
    void CheckCancellation() const;

    /**
     * @brief Re-throw an original I/O error before translating an FFmpeg status.
     * @param status FFmpeg return value.
     * @param operation Diagnostic for an independent demuxer failure.
     */
    void CheckInput(int status, const char* operation, Error::Code code);

    /**
     * @brief Read a byte window from the selected backing store.
     * @param target Writable bytes to fill.
     * @return Count read, or zero at EOF.
     */
    std::size_t ReadSource(std::span<std::uint8_t> target);

    MediaSource::SharedBytes                      bytes_;   ///< Shared immutable encoded memory.
    std::unique_ptr<XOS::Detail::HttpAudioSource> remote_;  ///< Bounded HTTP byte windows.
    std::exception_ptr read_error_;  ///< Preserved error from the C I/O callback.
    Common::File       file_;        ///< Sole input file.
    std::u8string      filename_;    ///< Source basename used as a probe hint.
    std::int64_t       length_{};    ///< Original byte length.
    std::int64_t       cursor_{};    ///< Read cursor used by the AVIO callbacks.
    Common::StopToken  stop_;        ///< Cancellation owned by the caller.
    Common::StopToken  operation_;   ///< Cancellation scoped to the current operation.
    bool transfers_only_{};  ///< Preserve complete local and cached packets during scrubbing.
    AVFormatContext*   format_{};    ///< Demuxer owning the stream descriptors.
    AVIOContext*       io_{};        ///< Caller-owned FFmpeg I/O context.
};

/**
 * @brief Get a positive reported track duration if available.
 * @param stream Stream to inspect.
 * @return Duration relative to the track start.
 */
[[nodiscard]] std::optional<MediaTime> TrackDuration(const AVStream& stream) noexcept;

}  // namespace XOS::AV::Detail

#endif
