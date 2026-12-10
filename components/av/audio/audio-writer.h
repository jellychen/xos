/**
 * @file audio-writer.h
 * @brief Declares incremental encoding and conversion to a local audio file.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_WRITER_H
#define NXR_COMPONENTS_AUDIO_AUDIO_WRITER_H

#include "audio-byte-io.h"
#include "audio-convert-options.h"
#include "audio-remux-options.h"
#include "audio-sample.h"
#include "audio-write-options.h"

#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS {

class AudioReader;

/**
 * @brief Encodes mixer PCM into a file, memory buffer, or application-owned destination.
 * @details Use one thread per writer. Files and memory buffers are replaced only on successful
 * finalization.
 */
class AudioWriter final {
public:

    /**
     * @brief Open an encoder and a temporary output in the destination directory.
     * @param path Final local file path.
     * @param options Container, encoder, sample format, and metadata settings.
     */
    explicit AudioWriter(const std::filesystem::path& path, const AudioWriteOptions& options = {});

    /**
     * @brief Encode into a size-limited memory buffer.
     * @param bytes Destination replaced by Finish. Keep it alive for the writer lifetime.
     * @param options Encoding options with an explicit container name.
     * @param byteLimit Maximum encoded size in bytes.
     */
    AudioWriter(
        std::vector<std::byte>&  bytes,
        const AudioWriteOptions& options,
        std::size_t              byteLimit = 64 * 1024 * 1024);

    /**
     * @brief Encode to application-owned seekable storage.
     * @param write Positional write callback called on the writer's thread.
     * @param options Encoding options with an explicit container name.
     */
    AudioWriter(AudioWriteBytes write, const AudioWriteOptions& options);

    /**
     * @brief Discard any unpublished output and release the encoder.
     */
    ~AudioWriter();

    /**
     * @brief Check whether an explicit FFmpeg encoder is available in this build.
     * @param name Encoder name, for example libmp3lame or flac.
     * @return True when the named audio encoder is registered.
     */
    [[nodiscard]] static bool HasEncoder(std::string_view name);

    /**
     * @brief Write consecutive frames to the encoder.
     * @param samples Complete 48 kHz interleaved stereo frames with values in [-1, 1].
     * @throws std::invalid_argument If the samples are invalid.
     * @throws std::runtime_error If the encoder or destination fails.
     */
    void Write(std::span<const float> samples);

    /**
     * @brief Encode native interleaved or planar PCM at its supplied rate and channel layout.
     * @param sample Complete PCM frame block returned by ReadSample or provided by the caller.
     * @details Samples are appended consecutively. The encoder assigns timestamps from zero.
     */
    void WriteSample(const AudioSample& sample);

    /**
     * @brief Flush the encoder, write the trailer, and finalize the destination.
     * @throws std::runtime_error If the output cannot be finalized or published.
     */
    void Finish();

    /**
     * @brief Convert an open audio source to a local output using bounded PCM blocks.
     * @param input Open reader positioned at the first frame to write.
     * @param path Final local file path.
     * @param options Output settings. Empty tags preserve the source's container tags.
     */
    static void Convert(
        AudioReader&                 input,
        const std::filesystem::path& path,
        const AudioWriteOptions&     options = {});

    /**
     * @brief Convert the primary audio track of a local source to a new file.
     * @param inputPath Local media source.
     * @param outputPath Final local file path.
     * @param options Output settings. Empty tags preserve the source's container tags.
     */
    static void ConvertFile(
        const std::filesystem::path& inputPath,
        const std::filesystem::path& outputPath,
        const AudioWriteOptions&     options = {});

    /**
     * @brief Convert a local file on the background audio queue.
     * @param inputPath Owned path to the input file.
     * @param outputPath Owned path to the destination file.
     * @param options Encoder settings copied for the background operation.
     * @return A future completed after publishing the result or reporting a failure.
     */
    [[nodiscard]] static std::future<void> ConvertFileAsync(
        std::filesystem::path inputPath,
        std::filesystem::path outputPath,
        AudioWriteOptions     options = {});

    /**
     * @brief Transcode a selected audio track with optional trim, PCM processing, and progress.
     * @param input Open reader in mixer PCM mode or reset to an unused read position.
     * @param path Final local destination.
     * @param options Output settings, trim, processing, and cancellation.
     */
    static void Transcode(
        AudioReader&                 input,
        const std::filesystem::path& path,
        const AudioConvertOptions&   options = {});

    /**
     * @brief Transcode an open source into a size-limited memory buffer.
     * @param input Open reader in mixer PCM mode or reset to an unused read position.
     * @param bytes Destination replaced after successful finalization.
     * @param options Processing and output settings with an explicit container name.
     * @param byteLimit Maximum encoded size in bytes.
     */
    static void Transcode(
        AudioReader&               input,
        std::vector<std::byte>&    bytes,
        const AudioConvertOptions& options,
        std::size_t                byteLimit = 64 * 1024 * 1024);

    /**
     * @brief Run conversion on the background audio queue.
     * @param inputPath Owned path to the local source.
     * @param outputPath Owned path to the final destination.
     * @param options Output settings, trim, processing, and cancellation.
     * @param track Absolute audio stream index, or no value for the primary track.
     * @return Future completed after successful publication or failure.
     */
    [[nodiscard]] static std::future<void> TranscodeFileAsync(
        std::filesystem::path inputPath,
        std::filesystem::path outputPath,
        AudioConvertOptions   options = {},
        std::optional<int>    track   = std::nullopt);

    /**
     * @brief Transcode an HTTP(S) source through Net on the background network audio queue.
     * @param url Absolute HTTP(S) media URL owned by the task.
     * @param outputPath Final local destination.
     * @param options Output settings, trim, processing, and cancellation of Net reads.
     * @param track Absolute audio stream index, or no value for the primary track.
     * @return Future completed after publication or failure.
     */
    [[nodiscard]] static std::future<void> TranscodeUrlAsync(
        std::string           url,
        std::filesystem::path outputPath,
        AudioConvertOptions   options = {},
        std::optional<int>    track   = std::nullopt);

    /**
     * @brief Copy selected audio tracks to a compatible file without decoding or re-encoding.
     * @param input Reader rewound and consumed by this operation regardless of its selected track.
     * @param path Final path published after successful finalization.
     * @param options Container, track selection, tags, and cancellation.
     */
    static void Remux(
        AudioReader&                 input,
        const std::filesystem::path& path,
        const AudioRemuxOptions&     options = {});

    /**
     * @brief Copy selected audio tracks into a size-limited memory buffer.
     * @param input Reader rewound and consumed by this operation.
     * @param bytes Destination replaced after successful finalization.
     * @param options Track selection, explicit container name, tags, and cancellation.
     * @param byteLimit Maximum encoded output size.
     */
    static void Remux(
        AudioReader&             input,
        std::vector<std::byte>&  bytes,
        const AudioRemuxOptions& options,
        std::size_t              byteLimit = 64 * 1024 * 1024);

    /**
     * @brief Copy selected tracks to application-owned seekable storage without re-encoding.
     * @param input Reader rewound and consumed by this operation.
     * @param write Positional write callback.
     * @param options Track selection, explicit container name, tags, and cancellation.
     */
    static void Remux(AudioReader& input, AudioWriteBytes write, const AudioRemuxOptions& options);

    /**
     * @brief Copy selected tracks of a local media file on the audio worker queue.
     * @param inputPath Local media source owned by the task.
     * @param outputPath Final destination owned by the task.
     * @param options Container, track selection, tags, and cancellation.
     * @return Future completed after publication or failure.
     */
    [[nodiscard]] static std::future<void> RemuxFileAsync(
        std::filesystem::path inputPath,
        std::filesystem::path outputPath,
        AudioRemuxOptions     options = {});

private:

    class Impl;

    /**
     * @brief Process bounded PCM blocks into an already-open writer.
     * @param input Reader providing decoded PCM.
     * @param writer Encoder and destination for the converted stream.
     * @param options Trim, processing, and cancellation.
     */
    static void
    WriteConverted(AudioReader& input, AudioWriter& writer, const AudioConvertOptions& options);

    /**
     * @brief Owns the muxer, encoder, sample queue, and unpublished output.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace XOS

#endif
