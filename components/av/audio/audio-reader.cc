/**
 * @file audio-reader.cc
 * @brief Probes and decodes audio through portable, seekable input sources.
 */

#include "audio-reader.h"
#include "audio-remux-options.h"
#include "media-muxer.h"
#include "audio-task.h"
#include "ffmpeg.h"
#include "http-audio-source.h"
#include "common/files/file.h"
#include <net/core/error.h>
#include <net/protocol/http/downloader.h>
#if !defined(NXR_NET_NATIVE_DOWNLOADS)
#include <net/protocol/http/client.h>
#endif

extern "C" {
#include <libavutil/intreadwrite.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>

namespace XOS {
namespace {

using Detail::CheckAudioStatus;
using Detail::FfmpegPtr;

/**
 * @brief Records which representation owns the reader's current demux cursor.
 */
enum class ReadMode {
    NONE,    ///< No reader mode since opening or resetting the cursor.
    MIXER,   ///< Resampled stereo mixer PCM.
    SAMPLE,  ///< Decoded PCM in the source format.
    PACKET,  ///< Elementary packets.
};

/**
 * @brief Release the current AVIO buffer and the context that used it.
 * @param io Owned custom I/O context.
 */
void FreeInputIo(AVIOContext** io) {
    av_freep(&(*io)->buffer);
    avio_context_free(io);
}

/**
 * @brief Block format handlers from opening sidecar or remote resources outside the source.
 * @param format Format that requested another input.
 * @param io Destination for an additional I/O context.
 * @param url Requested auxiliary resource.
 * @param flags Requested access flags.
 * @param options Auxiliary I/O options.
 * @return Permission error for the additional input.
 */
int DenyAuxiliaryInput(
    AVFormatContext* format,
    AVIOContext**    io,
    const char*      url,
    int              flags,
    AVDictionary**   options) {
    (void)format;
    (void)io;
    (void)url;
    (void)flags;
    (void)options;
    return AVERROR(EACCES);
}

/**
 * @brief Copy UTF-8 tag keys and values from an input dictionary.
 * @param dictionary Nullable FFmpeg metadata dictionary.
 * @return A map independent of the input lifetime.
 */
std::map<std::string, std::string> CopyTags(const AVDictionary* dictionary) {
    // FFmpeg owns the entries, so take copies before closing the format.
    std::map<std::string, std::string> tags;
    const AVDictionaryEntry*           entry = nullptr;
    while ((entry = av_dict_get(dictionary, "", entry, AV_DICT_IGNORE_SUFFIX))) {
        tags.insert_or_assign(entry->key, entry->value);
    }
    return tags;
}

/**
 * @brief Convert a known media duration to seconds.
 * @param duration Timestamp count, or a negative value for an unknown duration.
 * @param timeBase Seconds per timestamp unit.
 * @return Duration in seconds if specified.
 */
std::optional<double> DurationSeconds(std::int64_t duration, AVRational timeBase) {
    if (duration < 0 || timeBase.num <= 0 || timeBase.den <= 0) {
        return std::nullopt;
    }
    return static_cast<double>(duration) * av_q2d(timeBase);
}

/**
 * @brief Convert a signed source timestamp with its original time base to microseconds.
 * @param timestamp Source timestamp, or AV_NOPTS_VALUE when unavailable.
 * @param timeBase Seconds per source tick.
 * @return Signed time, or no value if unknown or outside the representable range.
 */
std::optional<std::chrono::microseconds> Timestamp(std::int64_t timestamp, AVRational timeBase) {
    if (timestamp == AV_NOPTS_VALUE || timeBase.num <= 0 || timeBase.den <= 0) {
        return std::nullopt;
    }
    const auto microseconds = av_rescale_q(timestamp, timeBase, AVRational{1, AV_TIME_BASE});
    return microseconds == AV_NOPTS_VALUE ? std::nullopt
                                          : std::optional(std::chrono::microseconds(microseconds));
}

/**
 * @brief Describe the channel order carried by a decoded frame or stream.
 * @param layout Borrowed FFmpeg channel layout.
 * @return A description when the layout supplies one.
 */
std::string DescribeLayout(const AVChannelLayout& layout) {
    if (layout.order != AV_CHANNEL_ORDER_UNSPEC) {
        char       description[128]{};
        const auto length = av_channel_layout_describe(&layout, description, sizeof(description));
        if (length > 0 && static_cast<std::size_t>(length) < sizeof(description)) {
            return description;
        }
    }
    return {};
}

/**
 * @brief Map decoded sample encoding to the public PCM format.
 * @param format Packed or planar FFmpeg sample encoding.
 * @return Encoding of the native-endian PCM component.
 */
AudioSampleFormat SampleFormat(AVSampleFormat format) {
    switch (av_get_packed_sample_fmt(format)) {
    case AV_SAMPLE_FMT_U8:  return AudioSampleFormat::U8;
    case AV_SAMPLE_FMT_S16: return AudioSampleFormat::S16;
    case AV_SAMPLE_FMT_S32: return AudioSampleFormat::S32;
    case AV_SAMPLE_FMT_S64: return AudioSampleFormat::S64;
    case AV_SAMPLE_FMT_FLT: return AudioSampleFormat::F32;
    case AV_SAMPLE_FMT_DBL: return AudioSampleFormat::F64;
    default:                throw std::runtime_error("Unsupported decoded audio sample format");
    }
}

/**
 * @brief Read container metadata and all audio track properties.
 * @param format Probed input format with stream parameters.
 * @param length Encoded source length in bytes.
 * @return Snapshot of the container and audio tracks.
 */
AudioInfo InspectFormat(const AVFormatContext& format, std::int64_t length) {
    // Retain independent copies so the public metadata exposes only standard C++ types.
    AudioInfo info;
    info.format_    = format.iformat->name;
    info.duration_  = DurationSeconds(format.duration, AVRational{1, AV_TIME_BASE});
    info.byte_size_ = length;
    info.tags_      = CopyTags(format.metadata);
    if (format.bit_rate > 0) {
        info.bit_rate_ = format.bit_rate;
    }

    // Use container-wide indexes to keep selection stable when there are video tracks.
    for (unsigned index = 0; index < format.nb_streams; ++index) {
        const auto& stream = *format.streams[index];
        const auto& params = *stream.codecpar;
        if (params.codec_type != AVMEDIA_TYPE_AUDIO) {
            continue;
        }

        AudioTrackInfo track;
        track.index_      = stream.index;
        track.codec_      = avcodec_get_name(params.codec_id);
        track.can_decode_ = avcodec_find_decoder(params.codec_id) != nullptr;
        if (params.extradata && params.extradata_size > 0) {
            const auto bytes = std::as_bytes(
                std::span(params.extradata, static_cast<std::size_t>(params.extradata_size)));
            track.codec_config_.assign(bytes.begin(), bytes.end());
        }
        track.sample_rate_ = params.sample_rate;
        track.channels_    = params.ch_layout.nb_channels;
        track.duration_    = DurationSeconds(stream.duration, stream.time_base);
        track.tags_        = CopyTags(stream.metadata);
        if (params.bits_per_raw_sample > 0) {
            track.sample_bit_depth_ = params.bits_per_raw_sample;
        } else if (const auto bits = av_get_exact_bits_per_sample(params.codec_id); bits > 0) {
            track.sample_bit_depth_ = bits;
        }
        if (params.bit_rate > 0) {
            track.bit_rate_ = params.bit_rate;
        }
        track.channel_layout_ = DescribeLayout(params.ch_layout);
        info.tracks_.push_back(std::move(track));
    }
    return info;
}

}  // namespace

/**
 * @brief Owns I/O, FFmpeg state, and a partially consumed decoded frame for one reader.
 */
class AudioReader::Impl {
public:

    /**
     * @brief Set the input to a local file opened with a portable path.
     * @param path Local filesystem path.
     * @param stop Signal that can interrupt subsequent probing and reads.
     */
    Impl(const std::filesystem::path& path, Net::StopToken stop) : length_(-1), stop_(stop) {
        // Check the opened handle so a path change cannot turn a regular file into a blocking pipe.
        auto file = Common::File::Open(path);
        if (!file) {
            throw std::system_error(file.GetError(), "Open audio input file");
        }
        file_       = std::move(file).GetValue();
        auto length = file_.GetLength();
        if (!length) {
            throw std::system_error(length.GetError(), "Get audio input file length");
        }
        length_ = length.GetValue();
    }

    /**
     * @brief Set the input to borrowed encoded bytes.
     * @param bytes Encoded storage that outlives the reader.
     * @param stop Signal that can interrupt subsequent probing and reads.
     */
    Impl(std::span<const std::byte> bytes, Net::StopToken stop)
        : data_(bytes), length_(-1), stop_(stop) {
        if (std::in_range<std::int64_t>(bytes.size())) {
            length_ = static_cast<std::int64_t>(bytes.size());
        }
    }

    /**
     * @brief Set the input to a resource served through the Net session.
     * @param source Owned range reader borrowing the caller's Net session.
     * @param stop Signal shared with Net and the media decoder.
     */
    Impl(std::unique_ptr<Detail::HttpAudioSource> source, Net::StopToken stop)
        : http_(std::move(source)), length_(http_->Size()), stop_(stop) {
    }

    /**
     * @brief Adopt a seekable positional input callback.
     * @param byteSize Callback source length.
     * @param read Owned callback for source reads.
     * @param stop Signal checked between synchronous calls.
     */
    Impl(std::uint64_t byteSize, AudioReadBytes read, Net::StopToken stop)
        : read_(std::move(read)), length_(-1), stop_(stop) {
        if (!read_ || !std::in_range<std::int64_t>(byteSize)) {
            throw std::invalid_argument("Invalid audio byte source");
        }
        length_ = static_cast<std::int64_t>(byteSize);
    }

    /**
     * @brief Identify inputs whose byte-range requests can be cancelled by playback.
     * @return True for a Net-backed reader.
     */
    [[nodiscard]] bool HasRemoteInput() const noexcept {
        return static_cast<bool>(http_);
    }

    /**
     * @brief Apply the token for the current position and rebuild an interrupted demuxer.
     * @param stop Cancellation signal for this position.
     * @param interrupted Whether the previous operation left demuxer state incomplete.
     */
    void SetPlaybackReadStop(Net::StopToken stop, bool interrupted) {
        playback_read_stop_ = std::move(stop);
        http_->SetReadStop(playback_read_stop_);
        if (interrupted) {
            // FFmpeg may have consumed part of a packet before the transfer was cancelled.
            // Reopen the demuxer on the same source to preserve its cached bytes and validator.
            io_failure_ = {};
            at_start_   = false;
            Rewind();
        }
    }

    /**
     * @brief Probe audio metadata and select the requested stream.
     * @param track Absolute stream index or no value for the primary track.
     */
    void Open(std::optional<int> track) {
        if (length_ <= 0) {
            throw std::runtime_error("Audio source is unavailable or empty");
        }

        // FFmpeg owns the internal buffer after AVIO allocation succeeds.
        constexpr int kIoBufferSize = 32 * 1024;
        auto* const   buffer        = static_cast<std::uint8_t*>(av_malloc(kIoBufferSize));
        if (!buffer) {
            throw std::bad_alloc();
        }
        io_.reset(
            avio_alloc_context(buffer, kIoBufferSize, 0, this, ReadEncoded, nullptr, SeekEncoded));
        if (!io_) {
            av_free(buffer);
            throw std::bad_alloc();
        }

        // Install custom I/O before autodetection so file, memory, and Net share one demuxer.
        auto* context = avformat_alloc_context();
        if (!context) {
            throw std::bad_alloc();
        }
        context->pb = io_.get();
        context->flags |= AVFMT_FLAG_CUSTOM_IO;
        context->io_open            = DenyAuxiliaryInput;
        context->interrupt_callback = AVIOInterruptCB{Interrupted, this};
        // Bound the stream table and probe packet count before parsing untrusted containers.
        context->max_streams       = 128;
        context->max_probe_packets = 2500;

        const auto status = avformat_open_input(&context, nullptr, nullptr, nullptr);
        format_.reset(context);
        CheckInput(status, "Open audio input");

        // A complete fixed-width WAV header supplies the format before PCM is read.
        // Limit probing for both remote and application-provided I/O so later reads
        // do not delay the first playable samples.
        const auto probeSize = format_->probesize;
        if ((http_ || read_) && format_->nb_streams == 1 &&
            std::string_view(format_->iformat->name) == "wav") {
            const auto& stream = *format_->streams[0];
            const auto& codec  = *stream.codecpar;
            if (stream.duration > 0 && codec.codec_type == AVMEDIA_TYPE_AUDIO &&
                codec.sample_rate > 0 && codec.ch_layout.nb_channels > 0 && codec.block_align > 0 &&
                av_get_exact_bits_per_sample(codec.codec_id) >= 8) {
                constexpr std::int64_t kPcmProbeBytes = 64 * 1024;
                format_->probesize                    = std::min(probeSize, kPcmProbeBytes);
            }
        }
        const auto probeStatus = avformat_find_stream_info(format_.get(), nullptr);
        format_->probesize     = probeSize;
        CheckInput(probeStatus, "Probe audio tracks");

        // Explicit selection accepts container stream indexes. Default to FFmpeg's best audio
        // track.
        const auto selected = track.value_or(
            av_find_best_stream(format_.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0));
        if (selected < 0 || static_cast<unsigned>(selected) >= format_->nb_streams ||
            format_->streams[selected]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
            throw std::runtime_error("Requested audio track was not found");
        }
        if (track_ < 0) {
            // Preserve references to the original snapshot when rewinding the source later.
            info_ = InspectFormat(*format_, length_);
        }
        track_    = selected;
        at_start_ = true;
    }

    /**
     * @brief Get the container information cached at open time.
     * @return Metadata borrowed for the reader lifetime.
     */
    [[nodiscard]] const AudioInfo& Info() const noexcept {
        return info_;
    }

    /**
     * @brief Get the selected stream index.
     * @return An index present in the audio track metadata.
     */
    [[nodiscard]] int Track() const noexcept {
        return track_;
    }

    /**
     * @brief Detect a memory output that would invalidate the input on publication.
     * @param bytes Existing output storage.
     */
    void RequireSeparateStorage(std::span<const std::byte> bytes) const {
        const std::less<const std::byte*> less;
        if (!data_.empty() && !bytes.empty() && less(data_.data(), bytes.data() + bytes.size()) &&
            less(bytes.data(), data_.data() + data_.size())) {
            throw std::invalid_argument("Audio output overlaps the reader's input storage");
        }
    }

    /**
     * @brief Deliver consecutive mixer PCM, retaining the unused part of one frame.
     * @param samples Destination with complete stereo frames.
     * @return Number of frames returned.
     */
    std::size_t Read(std::span<float> samples) {
        CheckInput(format_ ? 0 : AVERROR(EIO), "Read audio");
        if (samples.empty()) {
            return 0;
        }
        SelectMode(ReadMode::MIXER);
        // Copy from one decoded block at a time. A caller may ask for any block size.
        std::size_t written = 0;
        while (written < samples.size()) {
            if (converted_offset_ == converted_size_) {
                if (!DecodeNext()) {
                    break;
                }
            }

            // Seeking discards decoded preroll before exposing the target sample to callers.
            if (seek_skip_ != 0) {
                const auto frames = (converted_size_ - converted_offset_) / kAudioChannelCount;
                const auto skip   = std::min(seek_skip_, static_cast<std::int64_t>(frames));
                seek_skip_ -= skip;
                converted_offset_ += static_cast<std::size_t>(skip) * kAudioChannelCount;
                if (converted_offset_ == converted_size_) {
                    continue;
                }
            }

            // Replace non-finite PCM and keep the same range as manually created buffers.
            const auto count =
                std::min(samples.size() - written, converted_size_ - converted_offset_);
            const auto* source = reinterpret_cast<const float*>(converted_->data[0]);
            for (std::size_t index = 0; index < count; ++index) {
                const auto value = source[converted_offset_ + index];
                samples[written + index] =
                    std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
            }
            written += count;
            converted_offset_ += count;
        }
        return written / kAudioChannelCount;
    }

    /**
     * @brief Read one decoded frame without remixing, resampling or sample conversion.
     * @return An owned native PCM block or no value after the decoder is drained.
     */
    std::optional<AudioSample> ReadSample() {
        SelectMode(ReadMode::SAMPLE);
        CheckInput(format_ ? 0 : AVERROR(EIO), "Read audio sample");
        if (!codec_) {
            OpenDecoder();
        }
        ReceiveFrame();
        if (decoder_done_) {
            return std::nullopt;
        }

        const auto  format = static_cast<AVSampleFormat>(frame_->format);
        AudioSample sample;
        sample.format_         = SampleFormat(format);
        sample.planar_         = av_sample_fmt_is_planar(format) != 0;
        sample.sample_rate_    = frame_->sample_rate;
        sample.channel_count_  = frame_->ch_layout.nb_channels;
        sample.channel_layout_ = DescribeLayout(frame_->ch_layout);
        sample.frame_count_    = static_cast<std::size_t>(frame_->nb_samples);
        sample.timestamp_ =
            Timestamp(frame_->best_effort_timestamp, format_->streams[track_]->time_base);

        constexpr std::size_t kMaxSampleBytes = 64 * 1024 * 1024;
        const auto            channelBytes = sample.frame_count_ * av_get_bytes_per_sample(format);
        if (channelBytes > kMaxSampleBytes / sample.channel_count_) {
            throw std::runtime_error("Decoded audio sample exceeds the PCM size limit");
        }
        const auto planes     = sample.planar_ ? sample.channel_count_ : 1;
        const auto total      = channelBytes * sample.channel_count_;
        const auto planeBytes = total / planes;
        sample.data_.resize(total);
        for (int plane = 0; plane < planes; ++plane) {
            std::memcpy(
                sample.data_.data() + plane * planeBytes, frame_->extended_data[plane], planeBytes);
        }
        av_frame_unref(frame_.get());
        pending_frame_ = false;
        return sample;
    }

    /**
     * @brief Copy one elementary audio packet from the selected stream.
     * @return Owned payload and timestamps, or no value at EOF.
     */
    std::optional<AudioPacket> ReadPacket() {
        SelectMode(ReadMode::PACKET);
        if (!packet_) {
            packet_.reset(av_packet_alloc());
            if (!packet_) {
                throw std::bad_alloc();
            }
        }
        if (!NextPacket(*packet_, track_)) {
            return std::nullopt;
        }
        const auto  timeBase = format_->streams[track_]->time_base;
        AudioPacket packet;
        packet.timestamp_        = Timestamp(packet_->pts, timeBase);
        packet.decode_timestamp_ = Timestamp(packet_->dts, timeBase);
        if (packet_->duration > 0) {
            packet.duration_ = Timestamp(packet_->duration, timeBase);
        }
        packet.key_ = (packet_->flags & AV_PKT_FLAG_KEY) != 0;
        std::size_t sideSize{};
        const auto* side =
            av_packet_get_side_data(packet_.get(), AV_PKT_DATA_SKIP_SAMPLES, &sideSize);
        if (sideSize >= 10) {
            packet.skip_samples_    = AV_RL32(side);
            packet.discard_samples_ = AV_RL32(side + 4);
        }
        constexpr int kMaxPacketBytes = 64 * 1024 * 1024;
        if (packet_->size < 0 || packet_->size > kMaxPacketBytes) {
            throw std::runtime_error("Encoded audio packet exceeds the size limit");
        }
        if (packet_->size > 0) {
            const auto bytes =
                std::as_bytes(std::span(packet_->data, static_cast<std::size_t>(packet_->size)));
            packet.data_.assign(bytes.begin(), bytes.end());
        }
        av_packet_unref(packet_.get());
        return packet;
    }

    /**
     * @brief Reestablish the original demux state, including negative-time preroll packets.
     */
    void Rewind() {
        CheckInput(0, "Rewind audio");
        if (!at_start_) {
            format_.reset();
            io_.reset();
            codec_.reset();
            CheckInput(static_cast<int>(SeekEncoded(this, 0, SEEK_SET)), "Rewind audio bytes");
            Open(track_);
        }
        ResetDecode();
        mode_ = ReadMode::NONE;
        seek_target_.reset();
        seek_skip_ = 0;
    }

    /**
     * @brief Seek by absolute source time with the demuxer's index.
     * @param timestamp Source timeline position in microseconds.
     */
    void SeekTimestamp(std::chrono::microseconds timestamp) {
        CheckInput(format_ ? 0 : AVERROR(EIO), "Seek audio timestamp");
        const auto time = av_rescale_q(
            timestamp.count(), AVRational{1, AV_TIME_BASE}, format_->streams[track_]->time_base);
        CheckInput(Reposition(time), "Seek audio timestamp");
        mode_ = ReadMode::NONE;
        seek_target_.reset();
        seek_skip_ = 0;
    }

    /**
     * @brief Reset demuxer and codec state and discard preroll until the requested frame.
     * @param frame Position in mixer-rate frames from the track start.
     */
    void Seek(std::size_t frame) {
        CheckInput(format_ ? 0 : AVERROR(EIO), "Seek audio");
        if (!std::in_range<std::int64_t>(frame)) {
            throw std::out_of_range("Audio seek position is too large");
        }

        // Seek slightly early to warm compressed decoders and resampling filters.
        constexpr std::int64_t kPrerollFrames = kAudioSampleRate;
        const auto             target         = static_cast<std::int64_t>(frame);
        const auto             anchor         = std::max<std::int64_t>(0, target - kPrerollFrames);
        const auto&            stream         = *format_->streams[track_];
        const auto             start = stream.start_time == AV_NOPTS_VALUE ? 0 : stream.start_time;
        const auto             relative =
            av_rescale_q(anchor, AVRational{1, kAudioSampleRate}, stream.time_base);
        if (anchor != 0 && relative >= 0 &&
            start <= std::numeric_limits<std::int64_t>::max() - relative &&
            Reposition(start + relative) >= 0) {
            seek_target_ = target;
            seek_skip_   = 0;
        } else {
            SeekFromStart(target);
        }
        mode_ = ReadMode::MIXER;
    }

    /**
     * @brief Copy packets from the chosen audio tracks into a compatible output container.
     * @param muxer Configured output destination.
     * @param options Track selection, metadata, and cancellation.
     */
    void Remux(Detail::MediaMuxer& muxer, const AudioRemuxOptions& options) {
        const auto checkStop = [this, &options] {
            CheckInput(options.stop_.stop_requested() ? AVERROR_EXIT : 0, "Copy audio packets");
        };
        checkStop();
        Rewind();
        SelectMode(ReadMode::PACKET);
        auto*                  output = muxer.Format();
        std::vector<AVStream*> outputs(format_->nb_streams);
        auto                   tracks = options.tracks_;
        if (tracks.empty()) {
            for (const auto& track : info_.tracks_) {
                tracks.push_back(track.index_);
            }
        }
        for (const auto index : tracks) {
            if (index < 0 || static_cast<std::size_t>(index) >= outputs.size() || outputs[index] ||
                format_->streams[index]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
                throw std::invalid_argument("Audio remux requires distinct audio stream indexes");
            }
            const auto* source = format_->streams[index];
            if (avformat_query_codec(
                    output->oformat, source->codecpar->codec_id, FF_COMPLIANCE_NORMAL) == 0) {
                throw std::invalid_argument(
                    "Audio codec is incompatible with the output container");
            }
            auto* target = avformat_new_stream(output, nullptr);
            if (!target) {
                throw std::bad_alloc();
            }
            CheckAudioStatus(
                avcodec_parameters_copy(target->codecpar, source->codecpar), "Copy audio codec");
            // Let the destination choose its own codec tag and time base.
            target->codecpar->codec_tag = 0;
            target->time_base           = source->time_base;
            target->disposition         = source->disposition;
            CheckAudioStatus(
                av_dict_copy(&target->metadata, source->metadata, 0), "Copy track metadata");
            outputs[index] = target;
        }

        if (options.tags_) {
            for (const auto& [key, value] : *options.tags_) {
                CheckAudioStatus(
                    av_dict_set(&output->metadata, key.c_str(), value.c_str(), 0),
                    "Set audio remux metadata");
            }
        } else {
            CheckAudioStatus(
                av_dict_copy(&output->metadata, format_->metadata, 0), "Copy audio metadata");
        }

        FfmpegPtr<AVPacket, av_packet_free> packet(av_packet_alloc());
        if (!packet) {
            throw std::bad_alloc();
        }
        muxer.WriteHeader();
        checkStop();
        while (NextPacket(*packet, std::nullopt)) {
            checkStop();
            const auto index = packet->stream_index;
            if (static_cast<std::size_t>(index) >= outputs.size() || !outputs[index]) {
                continue;
            }
            const auto* target = outputs[index];
            av_packet_rescale_ts(
                packet.get(), format_->streams[index]->time_base, target->time_base);
            packet->stream_index = target->index;
            packet->pos          = -1;
            muxer.WritePacket(packet.get());
        }
        checkStop();
        muxer.Finish(options.stop_);
    }

private:

    /**
     * @brief Prevent switching consumers while decoded frames are buffered.
     * @param mode Requested representation of the current cursor.
     */
    void SelectMode(ReadMode mode) {
        if (mode_ != ReadMode::NONE && mode_ != mode) {
            throw std::logic_error("Rewind or seek the audio reader before changing read methods");
        }
        mode_ = mode;
    }

    /**
     * @brief Seek to a stream timestamp and clear all pending decoder and converter state.
     * @param timestamp Signed position in stream time-base units.
     * @return FFmpeg seek result.
     */
    int Reposition(std::int64_t timestamp) {
        CheckInput(0, "Seek audio");
        if (timestamp == AV_NOPTS_VALUE) {
            return AVERROR(EINVAL);
        }
        at_start_         = false;
        const auto status = av_seek_frame(format_.get(), track_, timestamp, AVSEEK_FLAG_BACKWARD);
        if (status < 0) {
            return status;
        }

        ResetDecode();
        return status;
    }

    /**
     * @brief Drop buffered packets and PCM belonging to the previous timeline.
     */
    void ResetDecode() {
        if (packet_) {
            av_packet_unref(packet_.get());
        }
        if (codec_) {
            avcodec_flush_buffers(codec_.get());
            av_frame_unref(frame_.get());
            av_frame_unref(converted_.get());
            swr_close(resampler_.get());
        }
        input_done_ = decoder_done_ = pending_frame_ = reconfigure_ = false;
        converted_offset_ = converted_size_ = 0;
        io_->eof_reached = io_->error = 0;
    }

    /**
     * @brief Fall back to counting decoded samples from the beginning of the track.
     * @param frame Number of decoded frames to discard from the beginning.
     */
    void SeekFromStart(std::int64_t frame) {
        // A timestamp seek to zero can skip packets with negative timestamps.
        Rewind();
        seek_skip_ = frame;
        mode_      = ReadMode::MIXER;
    }

    /**
     * @brief Compute the number of samples to drop from a demuxer's seek landing point.
     * @param target Requested source frame from the track start.
     * @return True when the pending frame can be used, false when decoding restarted.
     */
    bool AlignSeek(std::int64_t target) {
        const auto& track     = *format_->streams[track_];
        const auto  start     = track.start_time == AV_NOPTS_VALUE ? 0 : track.start_time;
        const auto  timestamp = frame_->best_effort_timestamp;
        const auto  tolerance = static_cast<double>(target) / kAudioSampleRate;
        const auto  time =
            (static_cast<double>(timestamp) - static_cast<double>(start)) * av_q2d(track.time_base);
        if (timestamp == AV_NOPTS_VALUE || !std::isfinite(time) || time > tolerance || time < -60) {
            // An imprecise or absent index cannot establish the landing sample.
            SeekFromStart(target);
            return false;
        }
        const auto delta = (tolerance - time) * kAudioSampleRate;
        seek_skip_       = delta >= static_cast<double>(std::numeric_limits<std::int64_t>::max())
                               ? std::numeric_limits<std::int64_t>::max()
                               : static_cast<std::int64_t>(std::round(delta));
        seek_target_.reset();
        return true;
    }

    /**
     * @brief Open the decoder for the selected elementary stream.
     */
    void OpenDecoder() {
        // Keep ownership local until all allocation and setup has completed.
        const auto* stream  = format_->streams[track_];
        const auto* params  = stream->codecpar;
        const auto* decoder = avcodec_find_decoder(params->codec_id);
        if (!decoder) {
            throw std::runtime_error("No decoder is available for the selected audio codec");
        }
        FfmpegPtr<AVCodecContext, avcodec_free_context> context(avcodec_alloc_context3(decoder));
        packet_.reset(av_packet_alloc());
        frame_.reset(av_frame_alloc());
        converted_.reset(av_frame_alloc());
        resampler_.reset(swr_alloc());
        if (!context || !packet_ || !frame_ || !converted_ || !resampler_) {
            throw std::bad_alloc();
        }

        CheckAudioStatus(
            avcodec_parameters_to_context(context.get(), params), "Set audio codec parameters");
        context->pkt_timebase = stream->time_base;
        context->max_samples  = 4 * 1024 * 1024;
        CheckAudioStatus(avcodec_open2(context.get(), decoder, nullptr), "Open audio decoder");
        codec_ = std::move(context);
    }

    /**
     * @brief Decode until a block is available or all buffered media has been drained.
     * @return True when converted PCM is available.
     */
    bool DecodeNext() {
        // Drain delayed decoder frames before asking the demuxer for more packets.
        for (;;) {
            CheckInput(0, "Decode audio");
            // Initialize lazily for metadata-only readers and after reopening the source.
            if (!codec_) {
                OpenDecoder();
            }
            if (!pending_frame_ && !decoder_done_) {
                ReceiveFrame();
            }
            if (pending_frame_ && seek_target_ && !AlignSeek(*seek_target_)) {
                continue;
            }
            if (decoder_done_ && seek_target_) {
                // Some demuxers report a successful seek even when the index lands at EOF.
                SeekFromStart(*seek_target_);
                continue;
            }

            // Flush the old resampler before a mid-stream format change or the final end of input.
            if (decoder_done_ || reconfigure_) {
                if (swr_is_initialized(resampler_.get()) && Convert(nullptr)) {
                    return true;
                }
                if (decoder_done_) {
                    return false;
                }
                ConfigureResampler();
                reconfigure_ = false;
            }

            // Configure the first frame lazily because the stream header may lack its layout.
            if (!swr_is_initialized(resampler_.get())) {
                ConfigureResampler();
            }
            const auto status = ConvertFrame(frame_.get());
            if (status == AVERROR_INPUT_CHANGED) {
                reconfigure_ = true;
                continue;
            }

            CheckAudioStatus(status, "Convert decoded audio");
            av_frame_unref(frame_.get());
            pending_frame_ = false;
            if (SetConvertedRange()) {
                return true;
            }
        }
    }

    /**
     * @brief Read compressed packets until the decoder emits one frame or EOF.
     */
    void ReceiveFrame() {
        // Only submit a new packet when the decoder has consumed its pending input.
        for (;;) {
            const auto status = avcodec_receive_frame(codec_.get(), frame_.get());
            if (status == 0) {
                // Bound resampling expansion from hostile sample rates and oversized frames.
                constexpr std::int64_t kMaxConvertedFrames = 1024 * 1024;
                const auto             rate                = frame_->sample_rate;
                const auto             channels            = frame_->ch_layout.nb_channels;
                if (rate < 1000 || rate > 768000 || channels <= 0 || channels > 64 ||
                    frame_->nb_samples <= 0 ||
                    static_cast<std::int64_t>(frame_->nb_samples) * kAudioSampleRate >
                        kMaxConvertedFrames * rate) {
                    throw std::runtime_error("Decoded audio frame exceeds format limits");
                }
                // Some decoders report a channel count without a declared channel mapping.
                if (mode_ == ReadMode::MIXER &&
                    frame_->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
                    av_channel_layout_default(&frame_->ch_layout, channels);
                }
                pending_frame_ = true;
                return;
            }
            if (status == AVERROR_EOF) {
                decoder_done_ = true;
                return;
            }
            if (status != AVERROR(EAGAIN) || input_done_) {
                CheckAudioStatus(status, "Receive decoded audio frame");
            }

            // Send null once at end of input to drain decoder-delayed frames.
            if (NextPacket(*packet_, track_)) {
                const auto sent = avcodec_send_packet(codec_.get(), packet_.get());
                av_packet_unref(packet_.get());
                CheckAudioStatus(sent, "Send encoded audio packet");
            } else {
                input_done_ = true;
                CheckAudioStatus(avcodec_send_packet(codec_.get(), nullptr), "Flush audio decoder");
            }
        }
    }

    /**
     * @brief Read the next packet from the demuxer, skipping any unselected streams.
     * @param packet Packet that receives the next reference.
     * @param track Absolute stream index, or no value for all streams.
     * @return True when a packet is available, false at EOF.
     */
    bool NextPacket(AVPacket& packet, std::optional<int> track) {
        for (;;) {
            CheckInput(format_ ? 0 : AVERROR(EIO), "Read encoded audio");
            at_start_ = false;
            av_packet_unref(&packet);
            const auto status = av_read_frame(format_.get(), &packet);
            if (status == AVERROR_EOF) {
                CheckInput(io_->error, "Read encoded audio");
                return false;
            }
            CheckInput(status, "Read encoded audio");
            if (!track || packet.stream_index == *track) {
                return true;
            }
        }
    }

    /**
     * @brief Configure conversion from the current decoded frame to mixer format.
     */
    void ConfigureResampler() {
        // Reset the prior remix matrix as well as any old converter parameters.
        resampler_.reset(swr_alloc());
        if (!resampler_) {
            throw std::bad_alloc();
        }
        PrepareOutputFrame();
        CheckAudioStatus(
            swr_config_frame(resampler_.get(), converted_.get(), frame_.get()),
            "Configure audio resampler");
        if (frame_->ch_layout.nb_channels == 1) {
            // Duplicate mono at unity before stereo balance is applied in the mixer.
            const double matrix[]{1, 1};
            CheckAudioStatus(swr_set_matrix(resampler_.get(), matrix, 1), "Configure mono audio");
        }
        CheckAudioStatus(swr_init(resampler_.get()), "Start audio resampler");
    }

    /**
     * @brief Initialize an output frame without keeping its previous sample storage.
     */
    void PrepareOutputFrame() {
        av_frame_unref(converted_.get());
        converted_->format      = AV_SAMPLE_FMT_FLT;
        converted_->sample_rate = kAudioSampleRate;
        converted_->ch_layout   = AV_CHANNEL_LAYOUT_STEREO;
    }

    /**
     * @brief Convert an input frame or drain delayed PCM into the output frame.
     * @param input Decoded frame, or nullptr to drain the converter.
     * @return FFmpeg status, including input format changes.
     */
    int ConvertFrame(const AVFrame* input) {
        PrepareOutputFrame();
        return swr_convert_frame(resampler_.get(), converted_.get(), input);
    }

    /**
     * @brief Convert or drain and publish the resulting block to the PCM reader.
     * @param input Decoded frame or nullptr to drain remaining PCM.
     * @return True if the conversion produced any PCM.
     */
    bool Convert(const AVFrame* input) {
        CheckAudioStatus(ConvertFrame(input), "Drain resampled audio");
        return SetConvertedRange();
    }

    /**
     * @brief Reset the consumed sample count for a newly converted frame.
     * @return True if the frame contains any samples.
     */
    bool SetConvertedRange() noexcept {
        converted_offset_ = 0;
        converted_size_   = static_cast<std::size_t>(converted_->nb_samples) * kAudioChannelCount;
        return converted_size_ != 0;
    }

    /**
     * @brief Surface any C++ I/O failure preserved by the FFmpeg callback.
     * @param status FFmpeg operation status.
     * @param operation Context for a format or I/O failure.
     */
    void CheckInput(int status, const char* operation) {
        if (stop_.stop_requested()) {
            CheckAudioStatus(AVERROR_EXIT, operation);
        }
        if (playback_read_stop_.stop_requested() &&
            (status < 0 || io_failure_ || (io_ && io_->error < 0))) {
            throw Net::Error(Net::ErrorKind::CANCELLED, "Audio read superseded by a seek");
        }
        if (io_failure_) {
            std::rethrow_exception(io_failure_);
        }
        CheckAudioStatus(status, operation);
    }

    /**
     * @brief Supply compressed bytes to FFmpeg from the active source.
     * @param opaque Reader implementation passed to AVIO.
     * @param bytes Destination for compressed bytes.
     * @param capacity Maximum byte count to write.
     * @return Positive byte count or FFmpeg EOF or error.
     */
    static int ReadEncoded(void* opaque, std::uint8_t* bytes, int capacity) noexcept {
        // AVIO callbacks must return errors instead of throwing across the C boundary.
        auto& reader = *static_cast<Impl*>(opaque);
        if (reader.stop_.stop_requested() || reader.playback_read_stop_.stop_requested()) {
            return AVERROR_EXIT;
        }
        if (capacity <= 0) {
            return AVERROR(EINVAL);
        }
        try {
            return reader.ReadSource(
                std::as_writable_bytes(std::span(bytes, static_cast<std::size_t>(capacity))));
        } catch (...) {
            reader.io_failure_ = std::current_exception();
            return AVERROR(EIO);
        }
    }

    /**
     * @brief Let FFmpeg abort lengthy probing or I/O after cancellation.
     * @param opaque Reader implementation passed into the demuxer.
     * @return Nonzero when cancellation was requested.
     */
    static int Interrupted(void* opaque) noexcept {
        const auto& reader = *static_cast<const Impl*>(opaque);
        return reader.stop_.stop_requested() || reader.playback_read_stop_.stop_requested();
    }

    /**
     * @brief Read the next compressed bytes and advance the byte cursor.
     * @param bytes Destination for the source data.
     * @return Byte count or FFmpeg EOF or error.
     */
    int ReadSource(std::span<std::byte> bytes) {
        // Return EOF without trying to seek an HTTP range exactly at the end of the resource.
        auto count = static_cast<std::size_t>(
            std::min(length_ - cursor_, static_cast<std::int64_t>(bytes.size())));
        if (count == 0) {
            return AVERROR_EOF;
        }

        const auto block = bytes.first(count);
        if (http_) {
            count = http_->Read(cursor_, block);
        } else if (read_) {
            const auto copied = read_(static_cast<std::uint64_t>(cursor_), block);
            if (copied == 0 || copied > count) {
                throw std::runtime_error("Audio byte source returned an invalid read size");
            }
            count = copied;
        } else if (file_) {
            const auto result = file_.ReadAtBestEffort(
                cursor_, std::span(reinterpret_cast<std::uint8_t*>(block.data()), count));
            if (result.error_) {
                throw std::system_error(result.error_, "Read audio input file");
            }
            // The source changed after its size was recorded.
            if (!result.IsComplete(count)) {
                return AVERROR(EIO);
            }
        } else {
            std::memcpy(bytes.data(), data_.data() + static_cast<std::size_t>(cursor_), count);
        }
        cursor_ += static_cast<std::int64_t>(count);
        return static_cast<int>(count);
    }

    /**
     * @brief Reposition the compressed source or answer a length query from FFmpeg.
     * @param opaque Reader implementation passed to AVIO.
     * @param offset Signed byte offset relative to the origin.
     * @param origin Seek origin and FFmpeg seek flags.
     * @return New position, source length, or a negative FFmpeg error.
     */
    static std::int64_t SeekEncoded(void* opaque, std::int64_t offset, int origin) noexcept {
        auto& reader = *static_cast<Impl*>(opaque);
        if (origin == AVSEEK_SIZE) {
            return reader.length_;
        }

        // All positions must remain inside the input, including a seek to EOF.
        std::int64_t base = 0;
        switch (origin & ~AVSEEK_FORCE) {
        case SEEK_SET: break;
        case SEEK_CUR: base = reader.cursor_; break;
        case SEEK_END: base = reader.length_; break;
        default:       return AVERROR(EINVAL);
        }
        if (offset < -base || offset > reader.length_ - base) {
            return AVERROR(EINVAL);
        }

        // All sources are read at explicit offsets.
        reader.cursor_ = base + offset;
        return reader.cursor_;
    }

    /**
     * @brief The active source: local file, borrowed memory, or a Net byte window.
     */
    Common::File                             file_;
    std::span<const std::byte>               data_;
    std::unique_ptr<Detail::HttpAudioSource> http_;
    AudioReadBytes                           read_;

    /**
     * @brief Encoded length, current byte offset, and any I/O callback error.
     */
    std::int64_t       length_;
    std::int64_t       cursor_{};
    std::exception_ptr io_failure_;

    /**
     * @brief Cancellation and the pending timeline adjustment after a compressed seek.
     */
    Net::StopToken              stop_;
    Net::StopToken              playback_read_stop_;
    std::optional<std::int64_t> seek_target_;
    std::int64_t                seek_skip_{};

    /**
     * @brief Keep custom I/O alive until the demuxer is closed.
     */
    FfmpegPtr<AVIOContext, FreeInputIo>              io_;
    FfmpegPtr<AVFormatContext, avformat_close_input> format_;

    /**
     * @brief Selected stream metadata and elementary decoder state.
     */
    AudioInfo                                       info_;
    int                                             track_{-1};
    FfmpegPtr<AVCodecContext, avcodec_free_context> codec_;
    FfmpegPtr<AVPacket, av_packet_free>             packet_;
    FfmpegPtr<AVFrame, av_frame_free>               frame_;
    FfmpegPtr<AVFrame, av_frame_free>               converted_;
    FfmpegPtr<SwrContext, swr_free>                 resampler_;

    /**
     * @brief Number of interleaved samples already consumed and produced in converted_.
     */
    std::size_t converted_offset_{};
    std::size_t converted_size_{};

    /**
     * @brief Current read representation and whether the demux cursor still has its initial
     * packets.
     */
    ReadMode mode_{ReadMode::NONE};
    bool     at_start_{};

    /**
     * @brief Drain flags and whether frame_ is waiting to be consumed or reconfigured.
     */
    bool input_done_{false};
    bool decoder_done_{false};
    bool pending_frame_{false};
    bool reconfigure_{false};
};

/**
 * @brief Probe local media and select the desired audio stream.
 * @param path Local path to the media file.
 * @param track Optional absolute stream index.
 * @param stop Cancellation signal for media I/O.
 */
AudioReader::AudioReader(
    const std::filesystem::path& path,
    std::optional<int>           track,
    Net::StopToken               stop)
    : impl_(std::make_unique<Impl>(path, stop)) {
    impl_->Open(track);
}

/**
 * @brief Probe an encoded buffer borrowed from the caller.
 * @param bytes Encoded media kept alive for the reader lifetime.
 * @param track Optional absolute stream index.
 * @param stop Cancellation signal for media I/O.
 */
AudioReader::AudioReader(
    std::span<const std::byte> bytes,
    std::optional<int>         track,
    Net::StopToken             stop)
    : impl_(std::make_unique<Impl>(bytes, stop)) {
    impl_->Open(track);
}

/**
 * @brief Probe a seekable source supplied by the application.
 * @param byteSize Exact byte length of the source.
 * @param read Callback to read a span at a byte offset.
 * @param track Optional absolute audio track index.
 * @param stop Cancellation signal checked between callbacks.
 */
AudioReader::AudioReader(
    std::uint64_t      byteSize,
    AudioReadBytes     read,
    std::optional<int> track,
    Net::StopToken     stop)
    : impl_(std::make_unique<Impl>(byteSize, std::move(read), stop)) {
    impl_->Open(track);
}

/**
 * @brief Adopt a reader with its selected input already open.
 * @param impl Owned reader implementation.
 */
AudioReader::AudioReader(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {
}

/**
 * @brief Probe media through either of Net's HTTP transport profiles.
 * @tparam Session Net downloader or full HTTP client.
 * @param session HTTP session borrowed by the reader.
 * @param url Absolute URL or path relative to the session.
 * @param request Settings retained for later requests.
 * @param track Optional absolute audio stream index.
 * @return Reader with an open source and cached metadata.
 */
template <typename Session>
std::unique_ptr<AudioReader> AudioReader::OpenRemote(
    Session&                   session,
    std::string_view           url,
    const Net::RequestOptions& request,
    std::optional<int>         track) {
    auto download = [&session](std::string_view address, const Net::RequestOptions& options) {
        if constexpr (std::is_same_v<Session, Net::HttpDownloader>) {
            return session.DownloadToMemory(address, options);
        } else {
            return session.Get(address, options);
        }
    };
    auto impl = std::make_unique<Impl>(
        std::make_unique<Detail::HttpAudioSource>(std::move(download), url, request),
        request.stop_token_);
    impl->Open(track);
    return std::unique_ptr<AudioReader>(new AudioReader(std::move(impl)));
}

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
/**
 * @brief Open and probe a URL through the provided Net session.
 * @param client Session borrowed for the reader lifetime.
 * @param url URL or path relative to the Net session.
 * @param track Optional absolute stream index.
 * @return A reader for the selected track.
 */
std::unique_ptr<AudioReader>
AudioReader::OpenUrl(Net::Client& client, std::string_view url, std::optional<int> track) {
    return OpenUrl(client, url, Net::RequestOptions{}, track);
}

/**
 * @brief Open a network resource with application-supplied HTTP options.
 * @param client Session borrowed for the reader lifetime.
 * @param url URL or path relative to the Net session.
 * @param request Options copied for future range requests.
 * @param track Optional absolute stream index.
 * @return A reader for the selected audio track.
 */
std::unique_ptr<AudioReader> AudioReader::OpenUrl(
    Net::Client&               client,
    std::string_view           url,
    const Net::RequestOptions& request,
    std::optional<int>         track) {
    return OpenRemote(client, url, request, track);
}
#endif

/**
 * @brief Open and probe a media resource with the downloader's default settings.
 * @param downloader Net downloader borrowed until the reader closes.
 * @param url URL or path relative to the downloader.
 * @param track Optional absolute audio stream index.
 * @return Reader with an open Net source.
 */
std::unique_ptr<AudioReader> AudioReader::OpenUrl(
    Net::HttpDownloader& downloader,
    std::string_view     url,
    std::optional<int>   track) {
    return OpenRemote(downloader, url, Net::RequestOptions{}, track);
}

/**
 * @brief Open and probe a media resource configured with request overrides.
 * @param downloader Net downloader borrowed until the reader closes.
 * @param url URL or path relative to the downloader.
 * @param request Settings shared by source range requests.
 * @param track Optional absolute audio stream index.
 * @return Reader with an open Net source.
 */
std::unique_ptr<AudioReader> AudioReader::OpenUrl(
    Net::HttpDownloader&       downloader,
    std::string_view           url,
    const Net::RequestOptions& request,
    std::optional<int>         track) {
    return OpenRemote(downloader, url, request, track);
}

/**
 * @brief Close the file or HTTP source and release FFmpeg allocations.
 */
AudioReader::~AudioReader() = default;

/**
 * @brief Open and probe a local audio or video container on the shared worker queue.
 * @param path Local input owned by the submitted task.
 * @return Future with the complete metadata snapshot.
 */
std::future<AudioInfo> AudioReader::ReadInfoAsync(std::filesystem::path path) {
    return Detail::RunAudioTask([path = std::move(path)] { return AudioReader(path).Info(); });
}

/**
 * @brief Probe a remote audio track without doing network work on the caller's thread.
 * @param url Absolute HTTP(S) URL owned by the submitted task.
 * @return Future with the metadata snapshot or a probe failure.
 */
std::future<AudioInfo> AudioReader::ReadUrlInfoAsync(std::string url) {
    return Detail::RunAudioTask(
        [url = std::move(url)] { return OpenUrl(Detail::AudioNet(), url)->Info(); },
        Detail::NetworkAudioTasks());
}

/**
 * @brief Get the audio and container information found when opening the source.
 * @return The cached information borrowed for the reader lifetime.
 */
const AudioInfo& AudioReader::Info() const noexcept {
    return impl_->Info();
}

/**
 * @brief Read the selected stream index.
 * @return The selected absolute stream index.
 */
int AudioReader::Track() const noexcept {
    return impl_->Track();
}

/**
 * @brief Decode the next block in the canonical mixer format.
 * @param samples Destination containing complete interleaved stereo frames.
 * @return Number of frames written, or zero at EOF or when the destination is empty.
 * @throws std::invalid_argument If the destination contains a partial frame.
 */
std::size_t AudioReader::Read(std::span<float> samples) {
    if (samples.size() % kAudioChannelCount != 0) {
        throw std::invalid_argument("Audio reader requires complete stereo frames");
    }
    return impl_->Read(samples);
}

/**
 * @brief Decode the next source PCM frame with its original format and layout.
 * @return A self-contained PCM block or no value at EOF.
 */
std::optional<AudioSample> AudioReader::ReadSample() {
    return impl_->ReadSample();
}

/**
 * @brief Extract an elementary packet of the chosen stream.
 * @return An owned encoded packet or no value at EOF.
 */
std::optional<AudioPacket> AudioReader::ReadPacket() {
    return impl_->ReadPacket();
}

/**
 * @brief Rewind to the first demuxed packet and release pending decode buffers.
 */
void AudioReader::Rewind() {
    impl_->Rewind();
}

/**
 * @brief Move the demuxer to a source timestamp on its index.
 * @param timestamp Signed time on the source timeline.
 */
void AudioReader::SeekTimestamp(std::chrono::microseconds timestamp) {
    impl_->SeekTimestamp(timestamp);
}

/**
 * @brief Reposition the selected source and discard any compressed preroll.
 * @param frame Requested position relative to the audio track's start.
 */
void AudioReader::Seek(std::size_t frame) {
    impl_->Seek(frame);
}

/**
 * @brief Check whether the reader uses the interruptible HTTP transport.
 * @return True when reading an HTTP resource.
 */
bool AudioReader::HasRemoteInput() const noexcept {
    return impl_->HasRemoteInput();
}

/**
 * @brief Bind reads to the current playback position and recover from interrupted demuxing.
 * @param stop Operation cancellation signal.
 * @param interrupted Whether the previous position abandoned a decoder operation.
 */
void AudioReader::SetPlaybackReadStop(Net::StopToken stop, bool interrupted) {
    impl_->SetPlaybackReadStop(std::move(stop), interrupted);
}

/**
 * @brief Copy audio packets through the existing input demuxer.
 * @param muxer Configured output container.
 * @param options Stream selection and metadata settings.
 */
void AudioReader::CopyPackets(Detail::MediaMuxer& muxer, const AudioRemuxOptions& options) {
    impl_->Remux(muxer, options);
}

/**
 * @brief Verify that a memory output does not overlap the reader's borrowed storage.
 * @param bytes Existing destination storage.
 */
void AudioReader::RequireSeparateStorage(std::span<const std::byte> bytes) const {
    impl_->RequireSeparateStorage(bytes);
}

}  // namespace XOS
