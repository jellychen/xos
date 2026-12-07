/**
 * @file audio-reader.h
 * @brief Declares an incremental decoder for an audio stream from disk, memory, or HTTP.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_READER_H
#define NXR_COMPONENTS_AUDIO_AUDIO_READER_H

#include "audio-byte-io.h"
#include "audio-format.h"
#include "audio-info.h"
#include "audio-packet.h"
#include "audio-sample.h"
#include <net/core/stop-token.h>

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <span>
#include <string_view>

namespace Net {

class Client;
class HttpDownloader;
struct RequestOptions;

}  // namespace Net

namespace XOS {

struct AudioRemuxOptions;

namespace Detail {

class AudioMuxer;
class AudioStream;

}  // namespace Detail

/**
 * @brief Probes audio metadata and incrementally decodes a selected track as stereo PCM.
 * @details Keep each reader on one worker or control thread. Calls may block on I/O.
 */
class AudioReader final {
public:

    /**
     * @brief Probe a local file and select an audio track.
     * @param path Path to a local media file.
     * @param track Absolute stream index, or no value to select the primary audio track.
     * @param stop Optional cancellation signal for reads and probing.
     * @throws std::runtime_error If the input cannot be opened or the track cannot be found.
     */
    explicit AudioReader(
        const std::filesystem::path& path,
        std::optional<int>           track = std::nullopt,
        Net::StopToken               stop  = {});

    /**
     * @brief Probe an encoded clip already in memory and select an audio track.
     * @param bytes Complete encoded bytes. Keep the storage alive until the reader is destroyed.
     * @param track Absolute stream index, or no value to select the primary audio track.
     * @param stop Optional cancellation signal for reads and probing.
     * @throws std::runtime_error If the input cannot be opened or the track cannot be found.
     */
    explicit AudioReader(
        std::span<const std::byte> bytes,
        std::optional<int>         track = std::nullopt,
        Net::StopToken             stop  = {});

    /**
     * @brief Probe a seekable application-owned byte source of known length.
     * @param byteSize Exact source size in bytes.
     * @param read Positional callback called synchronously on the reader's thread.
     * @param track Absolute stream index, or no value for the primary audio track.
     * @param stop Optional cancellation signal checked between reads.
     */
    AudioReader(
        std::uint64_t      byteSize,
        AudioReadBytes     read,
        std::optional<int> track = std::nullopt,
        Net::StopToken     stop  = {});

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
    /**
     * @brief Open an HTTP(S) media resource using the application's Net session.
     * @param client Session kept alive until the reader is destroyed.
     * @param url URL or path relative to that session.
     * @param track Absolute stream index, or no value to select the primary audio track.
     * @return An owned reader opened on the selected audio track.
     */
    [[nodiscard]] static std::unique_ptr<AudioReader>
    OpenUrl(Net::Client& client, std::string_view url, std::optional<int> track = std::nullopt);

    /**
     * @brief Open an HTTP(S) media resource with request overrides.
     * @param client Session kept alive until the reader is destroyed.
     * @param url URL or path relative to that session.
     * @param request Overrides such as authorization headers and cancellation.
     * @param track Absolute stream index, or no value to select the primary audio track.
     * @return An owned reader opened on the selected audio track.
     */
    [[nodiscard]] static std::unique_ptr<AudioReader> OpenUrl(
        Net::Client&               client,
        std::string_view           url,
        const Net::RequestOptions& request,
        std::optional<int>         track = std::nullopt);
#endif

    /**
     * @brief Open and probe an HTTP(S) source using Net's downloader.
     * @param downloader Session that outlives the reader.
     * @param url URL or path relative to the session.
     * @param track Absolute stream index, or no value for the primary track.
     * @return Owned reader for the selected track.
     */
    [[nodiscard]] static std::unique_ptr<AudioReader> OpenUrl(
        Net::HttpDownloader& downloader,
        std::string_view     url,
        std::optional<int>   track = std::nullopt);

    /**
     * @brief Open and probe an HTTP(S) source with downloader request overrides.
     * @param downloader Session that outlives the reader.
     * @param url URL or path relative to the session.
     * @param request HTTP headers, deadline, and cancellation.
     * @param track Absolute stream index, or no value for the primary track.
     * @return Owned reader for the selected track.
     */
    [[nodiscard]] static std::unique_ptr<AudioReader> OpenUrl(
        Net::HttpDownloader&       downloader,
        std::string_view           url,
        const Net::RequestOptions& request,
        std::optional<int>         track = std::nullopt);

    /**
     * @brief Probe container and track metadata on a background worker.
     * @param path Local source path copied for background access.
     * @return A future containing the metadata or any open error.
     */
    [[nodiscard]] static std::future<AudioInfo> ReadInfoAsync(std::filesystem::path path);

    /**
     * @brief Probe remote media metadata on a background worker using Net.
     * @param url Absolute HTTP(S) URL transferred to the worker.
     * @return A future containing the metadata or any HTTP or format error.
     */
    [[nodiscard]] static std::future<AudioInfo> ReadUrlInfoAsync(std::string url);

    /**
     * @brief Close the input and release all decoder resources.
     */
    ~AudioReader();

    /**
     * @brief Get container metadata and the available audio tracks.
     * @return Information borrowed for the lifetime of the reader.
     */
    [[nodiscard]] const AudioInfo& Info() const noexcept;

    /**
     * @brief Get the selected audio track index.
     * @return The index matching one entry in Info().tracks_.
     */
    [[nodiscard]] int Track() const noexcept;

    /**
     * @brief Read consecutive decoded stereo frames at 48 kHz.
     * @param samples Destination containing a whole number of stereo frames.
     * @return Number of frames written, or zero at the end of the stream.
     * @throws std::invalid_argument If samples contains a partial frame.
     * @throws std::runtime_error If decoding or input fails.
     */
    std::size_t Read(std::span<float> samples);

    /**
     * @brief Read the next decoded frame in source PCM format, or no value at EOF.
     * @details Read, ReadSample, and ReadPacket share a cursor. Rewind or SeekTimestamp before
     * changing the read method.
     * @return Owned frame with format, channel layout, and presentation time.
     */
    [[nodiscard]] std::optional<AudioSample> ReadSample();

    /**
     * @brief Read the next encoded packet of the selected track without decoding.
     * @details Use Rewind or SeekTimestamp before switching from a decoded read method.
     * @return Owned packet, or no value at EOF.
     */
    [[nodiscard]] std::optional<AudioPacket> ReadPacket();

    /**
     * @brief Reset the cursor to the original first packet, including decoder preroll.
     */
    void Rewind();

    /**
     * @brief Seek to a demuxer index position at or before an absolute source timestamp.
     * @param timestamp Signed source timeline position, as reported by samples and packets.
     * @throws std::runtime_error If the container cannot seek by timestamp.
     */
    void SeekTimestamp(std::chrono::microseconds timestamp);

    /**
     * @brief Reposition decoded output relative to the start of the selected track.
     * @param frame Requested frame at 48 kHz.
     * @throws std::runtime_error If the source cannot be repositioned or read.
     */
    void Seek(std::size_t frame);

private:

    friend class AudioWriter;
    friend class Detail::AudioStream;
    class Impl;

    /**
     * @brief Check whether playback can interrupt outstanding network reads.
     * @return True for an HTTP input.
     */
    [[nodiscard]] bool HasRemoteInput() const noexcept;

    /**
     * @brief Install the token for a new network playback position.
     * @param stop Cancellation signal shared between the decoder and network requests.
     * @param interrupted Whether to rebuild the demuxer after an aborted read.
     */
    void SetPlaybackReadStop(Net::StopToken stop, bool interrupted);

    /**
     * @brief Probe an input opened through an available Net transport.
     * @tparam Session Net downloader or full HTTP client.
     * @param session Borrowed HTTP session.
     * @param url URL or path relative to session.
     * @param request Overrides shared by all range requests.
     * @param track Optional absolute stream index.
     * @return Owned reader for the selected audio track.
     */
    template <typename Session>
    [[nodiscard]] static std::unique_ptr<AudioReader> OpenRemote(
        Session&                   session,
        std::string_view           url,
        const Net::RequestOptions& request,
        std::optional<int>         track);

    /**
     * @brief Copy selected tracks through the reader's demuxer.
     * @param muxer Single-container output.
     * @param options Track selection and metadata policy.
     */
    void CopyPackets(Detail::AudioMuxer& muxer, const AudioRemuxOptions& options);

    /**
     * @brief Reject publication that would invalidate borrowed input bytes.
     * @param bytes Existing destination storage.
     */
    void RequireSeparateStorage(std::span<const std::byte> bytes) const;

    /**
     * @brief Adopt an opened reader implementation.
     * @param impl Owned reader state.
     */
    explicit AudioReader(std::unique_ptr<Impl> impl);

    /**
     * @brief Input, decoder, resampler, and metadata state.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace XOS

#endif
