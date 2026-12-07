/**
 * @file audio-writer.cc
 * @brief Encodes audio in bounded blocks and writes the selected container.
 */

#include "audio-writer.h"
#include "audio-reader.h"
#include "audio-muxer.h"
#include "audio-task.h"
#include "ffmpeg.h"
#include <net/protocol/http/request-options.h>

extern "C" {
#include <libavutil/audio_fifo.h>
}

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS {
namespace {

using Detail::CheckAudioStatus;
using Detail::FfmpegPtr;

/**
 * @brief Largest number of PCM channels accepted by the reader and writer.
 */
constexpr int kMaxAudioChannels = 64;

/**
 * @brief Translate the public PCM encoding to a format recognized by the resampler.
 * @param format Native-endian PCM component encoding.
 * @param planar Whether component planes are contiguous.
 * @return FFmpeg packed or planar format.
 */
AVSampleFormat InputSampleFormat(AudioSampleFormat format, bool planar) {
    AVSampleFormat packed = AV_SAMPLE_FMT_NONE;
    switch (format) {
    case AudioSampleFormat::U8:  packed = AV_SAMPLE_FMT_U8; break;
    case AudioSampleFormat::S16: packed = AV_SAMPLE_FMT_S16; break;
    case AudioSampleFormat::S32: packed = AV_SAMPLE_FMT_S32; break;
    case AudioSampleFormat::S64: packed = AV_SAMPLE_FMT_S64; break;
    case AudioSampleFormat::F32: packed = AV_SAMPLE_FMT_FLT; break;
    case AudioSampleFormat::F64: packed = AV_SAMPLE_FMT_DBL; break;
    }
    if (packed == AV_SAMPLE_FMT_NONE) {
        throw std::invalid_argument("Invalid native audio sample format");
    }
    return planar ? av_get_planar_sample_fmt(packed) : packed;
}

/**
 * @brief Initialize a channel layout in a frame or codec context that owns its resources.
 * @param layout Destination layout.
 * @param channels Required channel count.
 * @param name Optional explicit mapping understood by FFmpeg.
 */
void SetLayout(AVChannelLayout& layout, int channels, const std::string& name) {
    if (name.empty()) {
        av_channel_layout_default(&layout, channels);
    } else {
        CheckAudioStatus(
            av_channel_layout_from_string(&layout, name.c_str()), "Parse audio layout");
        if (layout.nb_channels != channels) {
            throw std::invalid_argument("Audio layout does not match its channel count");
        }
    }
}

/**
 * @brief Obtain plane addresses in the type required by the FFmpeg audio FIFO.
 * @param frame Frame with interleaved or planar sample storage.
 * @return Array with one interleaved pointer or one pointer per channel.
 */
std::array<void*, kMaxAudioChannels> FramePlanes(const AVFrame& frame) {
    std::array<void*, kMaxAudioChannels> planes{};
    const auto                           format = static_cast<AVSampleFormat>(frame.format);
    const auto count = av_sample_fmt_is_planar(format) ? frame.ch_layout.nb_channels : 1;
    std::copy_n(frame.extended_data, count, planes.begin());
    return planes;
}

/**
 * @brief Choose the default audio encoder for the muxer or resolve an explicit encoder.
 * @param format Selected output container.
 * @param name Optional explicit encoder name.
 * @return Registered audio encoder, or nullptr if none is installed.
 */
const AVCodec* SelectEncoder(const AVOutputFormat& format, const std::string& name) {
    if (!name.empty()) {
        return avcodec_find_encoder_by_name(name.c_str());
    }

    // Use standard production encoders when FFmpeg includes optional libraries.
    if (format.audio_codec == AV_CODEC_ID_VORBIS) {
        if (const auto* vorbis = avcodec_find_encoder_by_name("libvorbis")) {
            return vorbis;
        }
    } else if (format.audio_codec == AV_CODEC_ID_OPUS) {
        if (const auto* opus = avcodec_find_encoder_by_name("libopus")) {
            return opus;
        }
    }
    return avcodec_find_encoder(format.audio_codec);
}

/**
 * @brief Choose a sample format accepted by the encoder.
 * @param codec Registered audio encoder.
 * @return Supported FFmpeg sample format.
 */
AVSampleFormat SelectSampleFormat(const AVCodec* codec) {
    // FFmpeg 6.1 and 7.0 expose capabilities directly. Later builds use a query function.
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* formats = nullptr;
    CheckAudioStatus(
        avcodec_get_supported_config(
            nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &formats, nullptr),
        "Query encoder formats");
    const auto* list = static_cast<const AVSampleFormat*>(formats);
#else
    const auto* list = codec->sample_fmts;
#endif
    return list ? list[0] : AV_SAMPLE_FMT_FLT;
}

/**
 * @brief Release an audio FIFO owned by a pointer with FFmpeg-style deletion.
 * @param fifo Owned sample queue.
 */
void FreeFifo(AVAudioFifo** fifo) {
    av_audio_fifo_free(*fifo);
    *fifo = nullptr;
}

/**
 * @brief Inherit tags from the source unless the caller supplies output tags.
 * @param input Open source and selected track.
 * @param options Requested output settings.
 * @return Settings to pass to the new writer.
 */
AudioWriteOptions ConversionSettings(const AudioReader& input, const AudioWriteOptions& options) {
    auto settings = options;
    if (settings.tags_.empty()) {
        settings.tags_ = input.Info().tags_;
        for (const auto& track : input.Info().tracks_) {
            if (track.index_ == input.Track()) {
                settings.tags_.insert(track.tags_.begin(), track.tags_.end());
                break;
            }
        }
    }
    return settings;
}

/**
 * @brief Reject replacing an input that may still be open when the output is published.
 * @param input Local input pathname.
 * @param output Local output pathname.
 */
void RequireDistinctFiles(const std::filesystem::path& input, const std::filesystem::path& output) {
    std::error_code error;
    if (std::filesystem::equivalent(input, output, error)) {
        throw std::invalid_argument("Audio conversion requires a separate destination file");
    }
}

}  // namespace

/**
 * @brief Owns the state of one incremental single-track audio output.
 */
class AudioWriter::Impl {
public:

    /**
     * @brief Adopt a configured muxer before setting up the encoder.
     * @param muxer Owned container output.
     */
    explicit Impl(std::unique_ptr<Detail::AudioMuxer> muxer)
        : muxer_(std::move(muxer)), format_(muxer_->Format()) {
    }

    /**
     * @brief Configure the encoder and open a temporary file for its muxer.
     * @param options Requested output settings.
     */
    void Open(const AudioWriteOptions& options) {
        if (options.sample_rate_ <= 0 || options.sample_rate_ > 384000 ||
            options.channel_count_ < 1 || options.channel_count_ > kMaxAudioChannels ||
            options.bit_rate_ < 0) {
            throw std::invalid_argument(
                "Audio output requires a valid sample rate, channel count, and bit rate");
        }

        // Set up the stream, sample queue and muxer before exposing it to subsequent Write calls.
        OpenEncoder(options);
        for (const auto& [key, value] : options.tags_) {
            CheckAudioStatus(
                av_dict_set(&format_->metadata, key.c_str(), value.c_str(), 0),
                "Set audio metadata");
        }
        muxer_->WriteHeader();
    }

    /**
     * @brief Convert and queue successive blocks of canonical PCM.
     * @param samples Complete normalized interleaved stereo PCM.
     */
    void Write(std::span<const float> samples) {
        RequireWritable();
        if (samples.size() % kAudioChannelCount != 0 ||
            !std::all_of(samples.begin(), samples.end(), [](float sample) {
                return sample >= -1 && sample <= 1;
            })) {
            throw std::invalid_argument("Audio write requires normalized, complete stereo frames");
        }

        // A failure after accepting any portion of a block leaves this writer unusable.
        failed_                             = true;
        constexpr std::size_t kBlockSamples = 4096 * kAudioChannelCount;
        while (!samples.empty()) {
            const auto block = samples.first(std::min(samples.size(), kBlockSamples));
            AVFrame    input{};
            input.format        = AV_SAMPLE_FMT_FLT;
            input.sample_rate   = kAudioSampleRate;
            input.ch_layout     = AV_CHANNEL_LAYOUT_STEREO;
            input.nb_samples    = static_cast<int>(block.size() / kAudioChannelCount);
            input.data[0]       = reinterpret_cast<std::uint8_t*>(const_cast<float*>(block.data()));
            input.extended_data = input.data;
            WriteFrame(input);
            samples = samples.subspan(block.size());
        }
        failed_ = false;
    }

    /**
     * @brief Submit native PCM in bounded blocks while preserving channel order.
     * @param sample Fully populated source PCM and layout description.
     */
    void WriteSample(const AudioSample& sample) {
        RequireWritable();
        if (sample.sample_rate_ < 1000 || sample.sample_rate_ > 768000 ||
            sample.channel_count_ < 1 || sample.channel_count_ > kMaxAudioChannels) {
            throw std::invalid_argument("Invalid native sample rate or channel count");
        }
        const auto format         = InputSampleFormat(sample.format_, sample.planar_);
        const auto bytesPerSample = static_cast<std::size_t>(av_get_bytes_per_sample(format));
        const auto bytesPerFrame  = bytesPerSample * sample.channel_count_;
        if (sample.data_.size() % bytesPerFrame != 0 ||
            sample.frame_count_ != sample.data_.size() / bytesPerFrame) {
            throw std::invalid_argument("Native sample data size does not match its frame count");
        }
        if (sample.frame_count_ == 0) {
            return;
        }
        FfmpegPtr<AVFrame, av_frame_free> frame(av_frame_alloc());
        if (!frame) {
            throw std::bad_alloc();
        }
        frame->format      = format;
        frame->sample_rate = sample.sample_rate_;
        SetLayout(frame->ch_layout, sample.channel_count_, sample.channel_layout_);

        // Size input blocks so resampling at a high ratio stays bounded.
        constexpr std::int64_t kMaxOutputBlockFrames = 16384;
        const auto             blockFrames = static_cast<std::size_t>(std::clamp<std::int64_t>(
            kMaxOutputBlockFrames * sample.sample_rate_ / codec_->sample_rate, 1, 4096));
        frame->nb_samples = static_cast<int>(std::min(blockFrames, sample.frame_count_));
        CheckAudioStatus(av_frame_get_buffer(frame.get(), 0), "Allocate native audio input");
        const auto planes     = sample.planar_ ? sample.channel_count_ : 1;
        const auto stride     = bytesPerFrame / planes;
        const auto planeBytes = sample.frame_count_ * stride;

        // Copy each active plane without consuming alignment padding or channel boundaries.
        failed_ = true;
        for (std::size_t position = 0; position < sample.frame_count_;) {
            const auto count  = std::min(blockFrames, sample.frame_count_ - position);
            frame->nb_samples = static_cast<int>(count);
            for (int plane = 0; plane < planes; ++plane) {
                std::memcpy(
                    frame->extended_data[plane],
                    sample.data_.data() + plane * planeBytes + position * stride,
                    count * stride);
            }
            WriteFrame(*frame);
            position += count;
        }
        failed_ = false;
    }

    /**
     * @brief Drain all pending frames and publish the finished audio.
     * @param stop Optional cancellation signal checked before publication.
     */
    void Finish(Net::StopToken stop = {}) {
        if (finished_) {
            return;
        }
        RequireWritable();
        failed_ = true;

        // Drain resampling before submitting the encoder's final, possibly partial frame.
        DrainResampler();
        const int remaining = av_audio_fifo_size(fifo_.get());
        if (remaining > 0) {
            const bool shortFrame =
                codec_->codec->capabilities &
                (AV_CODEC_CAP_SMALL_LAST_FRAME | AV_CODEC_CAP_VARIABLE_FRAME_SIZE);
            EncodeFrame(remaining, shortFrame ? remaining : frame_size_);
        }
        SendFrame(nullptr);

        muxer_->Finish(stop);
        finished_ = true;
        failed_   = false;
    }

private:

    /**
     * @brief Initialize FFmpeg encoding, container parameters, and input conversion.
     * @param options Output audio format and encoding settings.
     */
    void OpenEncoder(const AudioWriteOptions& options) {
        const auto* encoder = SelectEncoder(*format_->oformat, options.encoder_);
        if (!encoder || encoder->type != AVMEDIA_TYPE_AUDIO) {
            throw std::runtime_error("Requested audio encoder is unavailable");
        }
        if (avformat_query_codec(format_->oformat, encoder->id, FF_COMPLIANCE_NORMAL) == 0) {
            throw std::invalid_argument("Audio encoder is incompatible with the output container");
        }

        // Initialize the codec before copying its parameters, including codec setup bytes.
        codec_.reset(avcodec_alloc_context3(encoder));
        packet_.reset(av_packet_alloc());
        converted_.reset(av_frame_alloc());
        if (!codec_ || !packet_ || !converted_) {
            throw std::bad_alloc();
        }
        codec_->sample_fmt  = SelectSampleFormat(encoder);
        codec_->sample_rate = options.sample_rate_;
        codec_->time_base   = AVRational{1, codec_->sample_rate};
        SetLayout(codec_->ch_layout, options.channel_count_, options.channel_layout_);
        if (options.bit_rate_ != 0) {
            codec_->bit_rate = options.bit_rate_;
        }
        if (encoder->capabilities & AV_CODEC_CAP_EXPERIMENTAL) {
            codec_->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
        }
        if (format_->oformat->flags & AVFMT_GLOBALHEADER) {
            codec_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        CheckAudioStatus(avcodec_open2(codec_.get(), encoder, nullptr), "Open audio encoder");
        if (codec_->sample_rate <= 0 || codec_->ch_layout.nb_channels < 1 ||
            codec_->ch_layout.nb_channels > kMaxAudioChannels) {
            throw std::runtime_error("Audio encoder negotiated an invalid sample rate or layout");
        }

        stream_ = avformat_new_stream(format_, nullptr);
        if (!stream_) {
            throw std::bad_alloc();
        }
        stream_->time_base = codec_->time_base;
        CheckAudioStatus(
            avcodec_parameters_from_context(stream_->codecpar, codec_.get()),
            "Configure output audio track");

        // Queue converted samples until an encoder-sized block can be submitted.
        frame_size_ = codec_->frame_size > 0 ? codec_->frame_size : 1024;
        fifo_.reset(
            av_audio_fifo_alloc(codec_->sample_fmt, codec_->ch_layout.nb_channels, frame_size_));
        if (!fifo_) {
            throw std::bad_alloc();
        }

        resampler_.reset(swr_alloc());
        if (!resampler_) {
            throw std::bad_alloc();
        }
    }

    /**
     * @brief Feed one block to the writer, draining the prior resampler on a format change.
     * @param input Source PCM block and format information.
     */
    void WriteFrame(const AVFrame& input) {
        if (swr_is_initialized(resampler_.get())) {
            const auto status = ConvertBlock(&input);
            if (status != AVERROR_INPUT_CHANGED) {
                CheckAudioStatus(status, "Resample output audio");
                WriteReadyFrames();
                return;
            }
            DrainResampler();
        }
        PrepareConvertedFrame();
        CheckAudioStatus(
            swr_config_frame(resampler_.get(), converted_.get(), &input),
            "Configure output audio resampling");
        CheckAudioStatus(swr_init(resampler_.get()), "Start output audio resampling");
        CheckAudioStatus(ConvertBlock(&input), "Resample output audio");
        WriteReadyFrames();
    }

    /**
     * @brief Drain and encode remaining resampled frames, if input was received.
     */
    void DrainResampler() {
        if (!swr_is_initialized(resampler_.get())) {
            return;
        }
        for (;;) {
            const auto count = ConvertBlock(nullptr);
            CheckAudioStatus(count, "Drain resampled output audio");
            if (count == 0) {
                return;
            }
            WriteReadyFrames();
        }
    }

    /**
     * @brief Set the encoder output layout before the resampler allocates its buffers.
     */
    void PrepareConvertedFrame() {
        av_frame_unref(converted_.get());
        converted_->format      = codec_->sample_fmt;
        converted_->sample_rate = codec_->sample_rate;
        CheckAudioStatus(
            av_channel_layout_copy(&converted_->ch_layout, &codec_->ch_layout),
            "Set output audio layout");
    }

    /**
     * @brief Convert one input frame and append the result to the sample queue.
     * @param input PCM frame or nullptr to drain remaining samples.
     * @return Frames appended, or the FFmpeg error status.
     */
    int ConvertBlock(const AVFrame* input) {
        PrepareConvertedFrame();
        const auto status = swr_convert_frame(resampler_.get(), converted_.get(), input);
        if (status < 0) {
            return status;
        }
        const auto count = converted_->nb_samples;
        if (count > 0) {
            auto       channels = FramePlanes(*converted_);
            const auto written  = av_audio_fifo_write(fifo_.get(), channels.data(), count);
            CheckAudioStatus(written, "Buffer resampled audio");
            if (written != count) {
                throw std::runtime_error("Could not queue all converted audio samples");
            }
        }
        return count;
    }

    /**
     * @brief Encode all complete frames currently available in the sample queue.
     */
    void WriteReadyFrames() {
        while (av_audio_fifo_size(fifo_.get()) >= frame_size_) {
            EncodeFrame(frame_size_, frame_size_);
        }
    }

    /**
     * @brief Submit one encoder frame assembled from the sample queue.
     * @param available Sample frames to remove from the queue.
     * @param length Final frame size including any codec-required padding.
     */
    void EncodeFrame(int available, int length) {
        // Use encoder-native buffers and fill padding only when a fixed frame size requires it.
        FfmpegPtr<AVFrame, av_frame_free> frame(av_frame_alloc());
        if (!frame) {
            throw std::bad_alloc();
        }
        frame->format      = codec_->sample_fmt;
        frame->sample_rate = codec_->sample_rate;
        frame->nb_samples  = length;
        frame->pts         = next_frame_;
        CheckAudioStatus(
            av_channel_layout_copy(&frame->ch_layout, &codec_->ch_layout),
            "Set encoder audio layout");
        CheckAudioStatus(av_frame_get_buffer(frame.get(), 0), "Allocate encoded audio input");
        auto       channels = FramePlanes(*frame);
        const auto read     = av_audio_fifo_read(fifo_.get(), channels.data(), available);
        CheckAudioStatus(read, "Consume output PCM");
        if (read != available) {
            throw std::runtime_error("Audio sample queue unexpectedly ended");
        }
        if (length != available) {
            CheckAudioStatus(
                av_samples_set_silence(
                    frame->extended_data,
                    available,
                    length - available,
                    codec_->ch_layout.nb_channels,
                    codec_->sample_fmt),
                "Pad output audio frame");
        }
        SendFrame(frame.get());
        next_frame_ += length;
    }

    /**
     * @brief Send an input frame and write all packets immediately available from the encoder.
     * @param frame Encoder frame, or nullptr to flush.
     */
    void SendFrame(const AVFrame* frame) {
        CheckAudioStatus(avcodec_send_frame(codec_.get(), frame), "Send audio frame to encoder");
        for (;;) {
            const auto status = avcodec_receive_packet(codec_.get(), packet_.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) {
                break;
            }
            CheckAudioStatus(status, "Receive encoded audio packets");

            // The muxer may change the time base when it writes its header.
            av_packet_rescale_ts(packet_.get(), codec_->time_base, stream_->time_base);
            packet_->stream_index = stream_->index;
            muxer_->WritePacket(packet_.get());
        }
    }

    /**
     * @brief Reject writes after finalization or a previous encoding or publishing failure.
     */
    void RequireWritable() const {
        if (failed_ || finished_) {
            throw std::logic_error("Audio writer is no longer writable");
        }
    }

    /**
     * @brief Container output and encoder resources that borrow its stream.
     */
    std::unique_ptr<Detail::AudioMuxer>             muxer_;
    AVFormatContext* const                          format_;
    AVStream*                                       stream_{nullptr};
    FfmpegPtr<AVCodecContext, avcodec_free_context> codec_;
    FfmpegPtr<AVPacket, av_packet_free>             packet_;

    /**
     * @brief Resampling state and pending output samples.
     */
    FfmpegPtr<SwrContext, swr_free>   resampler_;
    FfmpegPtr<AVFrame, av_frame_free> converted_;
    FfmpegPtr<AVAudioFifo, FreeFifo>  fifo_;

    /**
     * @brief Preferred encoder block size and timestamp of the next frame.
     */
    int          frame_size_{};
    std::int64_t next_frame_{};

    /**
     * @brief Whether output failed or was finalized and published.
     */
    bool failed_{false};
    bool finished_{false};
};

/**
 * @brief Set up the output container, encoder, and staging file.
 * @param path Destination path after successful finalization.
 * @param options Encoding settings.
 */
AudioWriter::AudioWriter(const std::filesystem::path& path, const AudioWriteOptions& options)
    : impl_(std::make_unique<Impl>(std::make_unique<Detail::AudioMuxer>(path, options.format_))) {
    impl_->Open(options);
}

/**
 * @brief Encode into a private staging buffer with a bounded output size.
 * @param bytes Destination for the completed container.
 * @param options Encoding settings including the container name.
 * @param byteLimit Maximum output size.
 */
AudioWriter::AudioWriter(
    std::vector<std::byte>&  bytes,
    const AudioWriteOptions& options,
    std::size_t              byteLimit)
    : impl_(std::make_unique<Impl>(
          std::make_unique<Detail::AudioMuxer>(bytes, options.format_, byteLimit))) {
    impl_->Open(options);
}

/**
 * @brief Configure the encoder with a positional output callback.
 * @param write Callback to store each block.
 * @param options Encoding settings including the container name.
 */
AudioWriter::AudioWriter(AudioWriteBytes write, const AudioWriteOptions& options)
    : impl_(std::make_unique<Impl>(
          std::make_unique<Detail::AudioMuxer>(std::move(write), options.format_))) {
    impl_->Open(options);
}

/**
 * @brief Release native resources and any unpublished file.
 */
AudioWriter::~AudioWriter() = default;

/**
 * @brief Check whether the current FFmpeg build supplies the requested audio encoder.
 * @param name Exact FFmpeg encoder name.
 * @return True when the name identifies an audio encoder.
 */
bool AudioWriter::HasEncoder(std::string_view name) {
    const std::string spelling(name);
    const auto*       codec = avcodec_find_encoder_by_name(spelling.c_str());
    return codec && codec->type == AVMEDIA_TYPE_AUDIO;
}

/**
 * @brief Write a block of normalized mixer PCM.
 * @param samples Source containing consecutive complete 48 kHz stereo frames.
 */
void AudioWriter::Write(std::span<const float> samples) {
    impl_->Write(samples);
}

/**
 * @brief Append source PCM with its existing sample format and layout.
 * @param sample Borrowed native sample and format metadata.
 */
void AudioWriter::WriteSample(const AudioSample& sample) {
    impl_->WriteSample(sample);
}

/**
 * @brief Flush and publish the staged audio file.
 */
void AudioWriter::Finish() {
    impl_->Finish();
}

/**
 * @brief Decode and encode successive audio blocks.
 * @param input Reader positioned at the start of the audio to write.
 * @param path Final file path.
 * @param options Output settings. Empty tags inherit metadata from the input.
 */
void AudioWriter::Convert(
    AudioReader&                 input,
    const std::filesystem::path& path,
    const AudioWriteOptions&     options) {
    Transcode(input, path, {.output_ = options});
}

/**
 * @brief Open a local input and convert its selected audio track.
 * @param inputPath Local source path.
 * @param outputPath Final file path, distinct from the source.
 * @param options Encoding settings.
 */
void AudioWriter::ConvertFile(
    const std::filesystem::path& inputPath,
    const std::filesystem::path& outputPath,
    const AudioWriteOptions&     options) {
    RequireDistinctFiles(inputPath, outputPath);
    AudioReader reader(inputPath);
    Convert(reader, outputPath, options);
}

/**
 * @brief Submit background file conversion with all paths and settings owned by the task.
 * @param inputPath Local source path.
 * @param outputPath Local destination path.
 * @param options Output settings and optional metadata.
 * @return A future completed after successful conversion, or containing an error.
 */
std::future<void> AudioWriter::ConvertFileAsync(
    std::filesystem::path inputPath,
    std::filesystem::path outputPath,
    AudioWriteOptions     options) {
    return TranscodeFileAsync(
        std::move(inputPath), std::move(outputPath), {.output_ = std::move(options)});
}

/**
 * @brief Decode and process bounded blocks until the requested range or source ends.
 * @param input Reader supplying canonical PCM.
 * @param writer Encoder owning the destination.
 * @param options Trim, PCM processing, progress, and cancellation.
 */
void AudioWriter::WriteConverted(
    AudioReader&               input,
    AudioWriter&               writer,
    const AudioConvertOptions& options) {
    const auto checkStop = [&options] {
        if (options.stop_.stop_requested()) {
            CheckAudioStatus(AVERROR_EXIT, "Convert audio");
        }
    };
    checkStop();
    std::array<float, 4096 * kAudioChannelCount> block;
    if (options.first_frame_) {
        // Count from the first decoded frame to retain the original resampling phase.
        input.Seek(0);
        auto remaining = *options.first_frame_;
        while (remaining != 0) {
            checkStop();
            const auto available = std::min(remaining, block.size() / kAudioChannelCount);
            const auto count = input.Read(std::span(block).first(available * kAudioChannelCount));
            if (count == 0) {
                break;
            }
            remaining -= count;
        }
    }
    const auto  limit   = options.frame_count_.value_or(std::numeric_limits<std::size_t>::max());
    std::size_t written = 0;
    while (written < limit) {
        checkStop();
        const auto available = std::min(limit - written, block.size() / kAudioChannelCount);
        const auto frames    = input.Read(std::span(block).first(available * kAudioChannelCount));
        if (frames == 0) {
            break;
        }
        auto pcm = std::span(block).first(frames * kAudioChannelCount);
        if (options.process_) {
            options.process_(pcm);
        }
        checkStop();
        writer.Write(pcm);
        written += frames;
        if (options.on_progress_) {
            options.on_progress_(written);
        }
    }
    writer.impl_->Finish(options.stop_);
}

/**
 * @brief Convert audio into a staged local destination.
 * @param input Open reader in mixer format.
 * @param path Final local path.
 * @param options Encoder and processing settings.
 */
void AudioWriter::Transcode(
    AudioReader&                 input,
    const std::filesystem::path& path,
    const AudioConvertOptions&   options) {
    AudioWriter writer(path, ConversionSettings(input, options.output_));
    WriteConverted(input, writer, options);
}

/**
 * @brief Convert audio into a staged, bounded memory buffer.
 * @param input Open reader in mixer format.
 * @param bytes Destination replaced after finalization.
 * @param options Encoder and processing settings.
 * @param byteLimit Maximum encoded output size.
 */
void AudioWriter::Transcode(
    AudioReader&               input,
    std::vector<std::byte>&    bytes,
    const AudioConvertOptions& options,
    std::size_t                byteLimit) {
    input.RequireSeparateStorage(bytes);
    AudioWriter writer(bytes, ConversionSettings(input, options.output_), byteLimit);
    WriteConverted(input, writer, options);
}

/**
 * @brief Execute a local transcode on the shared audio worker queue.
 * @param inputPath Owned input path.
 * @param outputPath Owned output path.
 * @param options Output and processing settings.
 * @param track Optional absolute input stream index.
 * @return Future completed after publication or failure.
 */
std::future<void> AudioWriter::TranscodeFileAsync(
    std::filesystem::path inputPath,
    std::filesystem::path outputPath,
    AudioConvertOptions   options,
    std::optional<int>    track) {
    return Detail::RunAudioTask([input   = std::move(inputPath),
                                 output  = std::move(outputPath),
                                 options = std::move(options),
                                 track] {
        RequireDistinctFiles(input, output);
        AudioReader reader(input, track, options.stop_);
        Transcode(reader, output, options);
    });
}

/**
 * @brief Run a Net-backed transcode without occupying a local file worker.
 * @param url Absolute HTTP(S) URL of the source.
 * @param outputPath Final local destination.
 * @param options Encoder and processing settings, including the Net stop signal.
 * @param track Optional absolute audio stream index.
 * @return Future resolved after publication or failure.
 */
std::future<void> AudioWriter::TranscodeUrlAsync(
    std::string           url,
    std::filesystem::path outputPath,
    AudioConvertOptions   options,
    std::optional<int>    track) {
    return Detail::RunAudioTask(
        [url     = std::move(url),
         output  = std::move(outputPath),
         options = std::move(options),
         track] {
            Net::RequestOptions request;
            request.stop_token_ = options.stop_;
            auto reader         = AudioReader::OpenUrl(Detail::AudioNet(), url, request, track);
            Transcode(*reader, output, options);
        },
        Detail::NetworkAudioTasks());
}

/**
 * @brief Copy audio streams from an existing reader into a staged file.
 * @param input Reader whose demuxer is rewound and consumed.
 * @param path Final filesystem destination.
 * @param options Output container, track selection, and metadata.
 */
void AudioWriter::Remux(
    AudioReader&                 input,
    const std::filesystem::path& path,
    const AudioRemuxOptions&     options) {
    Detail::AudioMuxer muxer(path, options.format_);
    input.CopyPackets(muxer, options);
}

/**
 * @brief Copy audio streams to caller-owned seekable storage.
 * @param input Reader whose demuxer is rewound and consumed.
 * @param write Positional writer for container bytes.
 * @param options Output container, track selection, and metadata.
 */
void AudioWriter::Remux(
    AudioReader&             input,
    AudioWriteBytes          write,
    const AudioRemuxOptions& options) {
    Detail::AudioMuxer muxer(std::move(write), options.format_);
    input.CopyPackets(muxer, options);
}

/**
 * @brief Copy audio streams from an existing reader into staged memory.
 * @param input Reader whose demuxer is rewound and consumed.
 * @param bytes Destination replaced on successful finalization.
 * @param options Output container, track selection, and metadata.
 * @param byteLimit Maximum encoded output size in bytes.
 */
void AudioWriter::Remux(
    AudioReader&             input,
    std::vector<std::byte>&  bytes,
    const AudioRemuxOptions& options,
    std::size_t              byteLimit) {
    input.RequireSeparateStorage(bytes);
    Detail::AudioMuxer muxer(bytes, options.format_, byteLimit);
    input.CopyPackets(muxer, options);
}

/**
 * @brief Run a local packet copy on the background audio queue.
 * @param inputPath Owned source path.
 * @param outputPath Owned final destination path.
 * @param options Output settings with one cancellation signal for reading and muxing.
 * @return Future resolved after finalization or failure.
 */
std::future<void> AudioWriter::RemuxFileAsync(
    std::filesystem::path inputPath,
    std::filesystem::path outputPath,
    AudioRemuxOptions     options) {
    return Detail::RunAudioTask([inputPath  = std::move(inputPath),
                                 outputPath = std::move(outputPath),
                                 options    = std::move(options)] {
        RequireDistinctFiles(inputPath, outputPath);
        AudioReader reader(inputPath, std::nullopt, options.stop_);
        Remux(reader, outputPath, options);
    });
}

}  // namespace XOS
