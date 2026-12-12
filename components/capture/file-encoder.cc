/**
 * @file file-encoder.cc
 * @brief Encode PNG screenshots and video-only MP4 recordings to atomic files.
 */

#include "backend.h"

#include "common/files/atomic-file-writer.h"
#include "common/files/util.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cerrno>
#include <optional>

namespace XOS::Capture::Detail {
namespace {

using XOS::Common::AtomicFileWriter;
using namespace std::chrono_literals;
constexpr int kVideoTimescale = 60'000;
using VideoTicks = std::chrono::duration<std::int64_t, std::ratio<1, kVideoTimescale>>;

void FreeCodec(AVCodecContext* value) { avcodec_free_context(&value); }
void FreeFrame(AVFrame* value) { av_frame_free(&value); }
void FreePacket(AVPacket* value) { av_packet_free(&value); }
void FreeIO(AVIOContext* value) {
    av_freep(&value->buffer);
    avio_context_free(&value);
}

Result<void> CodecError(const char* operation, int status) {
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, message, sizeof(message));
    return Result<void>::Failure({ErrorCode::IO_ERROR, std::string(operation) + ": " + message});
}

Result<void> FileError(std::error_code error) {
    return Result<void>::Failure({ErrorCode::IO_ERROR, error.message()});
}

// The MP4 uses fragmented output so FFmpeg can stream it to a write-only atomic file.
int WriteBytes(void* context, const std::uint8_t* data, int size) {
    auto* output = static_cast<AtomicFileWriter*>(context);
    return output->Write({data, static_cast<std::size_t>(size)}) ? AVERROR(EIO) : size;
}

Result<void> ConvertRecordingFrame(VideoFrame source, AVFrame& output, SwsContext*& scaler) {
    const auto status = av_frame_make_writable(&output);
    if (status < 0) {
        return CodecError("Allocate video frame", status);
    }
    int width = output.width;
    int height = output.height;
    std::uint8_t* destination[4] = {output.data[0], output.data[1], output.data[2], output.data[3]};
    const auto horizontal = static_cast<std::int64_t>(width) * source.height_;
    const auto vertical = static_cast<std::int64_t>(height) * source.width_;
    // Tolerate the initial even-pixel rounding. Larger changes keep the window's aspect ratio.
    if (horizontal > vertical + 2LL * source.height_) {
        width = std::max(2, static_cast<int>(vertical / source.height_) & ~1);
    } else if (vertical > horizontal + 2LL * source.width_) {
        height = std::max(2, static_cast<int>(horizontal / source.width_) & ~1);
    }
    if (width != output.width || height != output.height) {
        const std::ptrdiff_t strides[4] = {output.linesize[0], output.linesize[1], output.linesize[2]};
        if (const auto black = av_image_fill_black(destination, strides, AV_PIX_FMT_YUV420P,
                AVCOL_RANGE_MPEG, output.width, output.height); black < 0) {
            return CodecError("Clear recording borders", black);
        }
        const int x = ((output.width - width) / 2) & ~1;
        const int y = ((output.height - height) / 2) & ~1;
        destination[0] += y * output.linesize[0] + x;
        destination[1] += (y / 2) * output.linesize[1] + x / 2;
        destination[2] += (y / 2) * output.linesize[2] + x / 2;
    }
    scaler = sws_getCachedContext(scaler, source.width_, source.height_, AV_PIX_FMT_BGRA,
        width, height, static_cast<AVPixelFormat>(output.format), SWS_BILINEAR,
        nullptr, nullptr, nullptr);
    if (!scaler) {
        return CodecError("Create pixel converter", AVERROR(ENOMEM));
    }
    static_assert(kPixelPadding >= AV_INPUT_BUFFER_PADDING_SIZE);
    source.bgra_.resize(source.bgra_.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    const std::uint8_t* pixels[4] = {source.bgra_.data()};
    const int stride[4] = {source.width_ * 4};
    if (sws_scale(scaler, pixels, stride, 0, source.height_, destination, output.linesize) != height) {
        return Result<void>::Failure({ErrorCode::IO_ERROR, "Pixel conversion failed"});
    }
    return Result<void>::Success();
}

Result<void> Drain(AVCodecContext& codec, AVFormatContext& mux, AVStream& track,
    AVPacket& packet, AVFrame* frame) {
    int status = avcodec_send_frame(&codec, frame);
    if (status < 0) {
        return CodecError("Submit recording frame", status);
    }
    while ((status = avcodec_receive_packet(&codec, &packet)) >= 0) {
        if (frame && packet.pts == frame->pts) {
            packet.duration = frame->duration;
        }
        av_packet_rescale_ts(&packet, codec.time_base, track.time_base);
        packet.stream_index = track.index;
        status = av_interleaved_write_frame(&mux, &packet);
        av_packet_unref(&packet);
        if (status < 0) {
            return CodecError("Write recording packet", status);
        }
    }
    if (status != AVERROR(EAGAIN) && status != AVERROR_EOF) {
        return CodecError("Encode recording packet", status);
    }
    return Result<void>::Success();
}

Result<void> EncodeRecording(Stream& stream, AtomicFileWriter& file, VideoFrame first,
    int frameRate, const std::atomic_bool& stop) {
    const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!encoder) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED, "This FFmpeg build lacks the MPEG-4 encoder"});
    }
    std::unique_ptr<AVCodecContext, decltype(&FreeCodec)> codec(avcodec_alloc_context3(encoder), FreeCodec);
    std::unique_ptr<AVFrame, decltype(&FreeFrame)> frame(av_frame_alloc(), FreeFrame);
    std::unique_ptr<AVPacket, decltype(&FreePacket)> packet(av_packet_alloc(), FreePacket);
    if (!codec || !frame || !packet) {
        return CodecError("Allocate recording encoder", AVERROR(ENOMEM));
    }
    const double scale = std::min({1.0, 3840.0 / first.width_, 2160.0 / first.height_});
    codec->width = std::max(2, static_cast<int>(first.width_ * scale) & ~1);
    codec->height = std::max(2, static_cast<int>(first.height_ * scale) & ~1);
    codec->pix_fmt = AV_PIX_FMT_YUV420P;
    codec->time_base = AVRational{1, kVideoTimescale};
    codec->framerate = AVRational{frameRate, 1};
    codec->gop_size = frameRate;
    codec->max_b_frames = 0;
    codec->thread_count = 1;
    codec->bit_rate = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(codec->width) * codec->height * frameRate / 8,
        100'000, 30'000'000);
    codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    int status = avcodec_open2(codec.get(), encoder, nullptr);
    if (status < 0) {
        return CodecError("Open MPEG-4 encoder", status);
    }

    AVFormatContext* output = nullptr;
    status = avformat_alloc_output_context2(&output, nullptr, "mp4", nullptr);
    if (status < 0) {
        return CodecError("Create MP4 container", status);
    }
    std::unique_ptr<AVFormatContext, decltype(&avformat_free_context)> mux(output, avformat_free_context);
    AVStream* track = avformat_new_stream(mux.get(), nullptr);
    if (!track) {
        return CodecError("Allocate MP4 track", AVERROR(ENOMEM));
    }
    status = avcodec_parameters_from_context(track->codecpar, codec.get());
    if (status < 0) {
        return CodecError("Configure MP4 track", status);
    }
    track->time_base = codec->time_base;
    track->avg_frame_rate = codec->framerate;

    constexpr int kIoBufferSize = 64 * 1024;
    auto* buffer = static_cast<std::uint8_t*>(av_malloc(kIoBufferSize));
    if (!buffer) {
        return CodecError("Allocate MP4 I/O buffer", AVERROR(ENOMEM));
    }
#if LIBAVFORMAT_VERSION_MAJOR < 61
    auto writer = [](void* context, std::uint8_t* bytes, int size) { return WriteBytes(context, bytes, size); };
#else
    auto writer = WriteBytes;
#endif
    std::unique_ptr<AVIOContext, decltype(&FreeIO)> io(
        avio_alloc_context(buffer, kIoBufferSize, 1, &file, nullptr, writer, nullptr), FreeIO);
    if (!io) {
        av_free(buffer);
        return CodecError("Create MP4 I/O", AVERROR(ENOMEM));
    }
    mux->pb = io.get();
    mux->flags |= AVFMT_FLAG_CUSTOM_IO;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
    status = avformat_write_header(mux.get(), &options);
    av_dict_free(&options);
    if (status < 0) {
        return CodecError("Write MP4 header", status);
    }

    frame->format = codec->pix_fmt;
    frame->width = codec->width;
    frame->height = codec->height;
    status = av_frame_get_buffer(frame.get(), 0);
    if (status < 0) {
        return CodecError("Allocate recording pixels", status);
    }
    SwsContext* scaler = nullptr;
    const auto releaseScaler = [&scaler](void*) { sws_freeContext(scaler); };
    const std::unique_ptr<void, decltype(releaseScaler)> scalerScope(&scaler, releaseScaler);
    auto converted = ConvertRecordingFrame(std::move(first), *frame, scaler);
    if (!converted) {
        return converted;
    }
    const auto begin = Clock::now();
    frame->pts = 0;
    const auto interval = (kVideoTimescale + frameRate - 1) / frameRate;

    while (!stop.load(std::memory_order_relaxed)) {
        auto sample = stream.Read(Clock::now() + 100ms);
        if (stop.load(std::memory_order_relaxed)) {
            break;
        }
        if (!sample) {
            if (sample.GetError().code_ == ErrorCode::TIMEOUT) {
                continue;
            }
            return Result<void>::Failure(std::move(sample).GetError());
        }
        auto* image = std::get_if<VideoFrame>(&sample.GetValue());
        if (!image || !ValidFrame(*image)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "The window returned an invalid video frame"});
        }
        const auto pts = std::chrono::duration_cast<VideoTicks>(Clock::now() - begin).count();
        if (pts - frame->pts < interval) {
            continue;
        }
        frame->duration = pts - frame->pts;
        auto encoded = Drain(*codec, *mux, *track, *packet, frame.get());
        if (!encoded) {
            return encoded;
        }
        auto next = ConvertRecordingFrame(std::move(*image), *frame, scaler);
        if (!next) {
            return next;
        }
        frame->pts = pts;
    }
    // A static window may produce only one frame. Hold its last pixel data through stop.
    const auto end = std::chrono::duration_cast<VideoTicks>(Clock::now() - begin).count();
    frame->duration = std::max<std::int64_t>(1, end - frame->pts);
    auto last = Drain(*codec, *mux, *track, *packet, frame.get());
    if (!last) {
        return last;
    }
    auto flushed = Drain(*codec, *mux, *track, *packet, nullptr);
    if (!flushed) {
        return flushed;
    }
    status = av_write_trailer(mux.get());
    avio_flush(io.get());
    if (status < 0 || io->error < 0) {
        return CodecError("Finalize MP4", status < 0 ? status : io->error);
    }
    return Result<void>::Success();
}

}  // namespace

Result<void> WritePng(const std::filesystem::path& path, const VideoFrame& source) {
    if (!ValidFrame(source)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Invalid screenshot pixels"});
    }
    const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_PNG);
    if (!encoder) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED, "This FFmpeg build lacks the PNG encoder"});
    }
    std::unique_ptr<AVCodecContext, decltype(&FreeCodec)> codec(avcodec_alloc_context3(encoder), FreeCodec);
    std::unique_ptr<AVFrame, decltype(&FreeFrame)> frame(av_frame_alloc(), FreeFrame);
    std::unique_ptr<AVPacket, decltype(&FreePacket)> packet(av_packet_alloc(), FreePacket);
    if (!codec || !frame || !packet) {
        return CodecError("Allocate PNG encoder", AVERROR(ENOMEM));
    }
    codec->width = frame->width = source.width_;
    codec->height = frame->height = source.height_;
    codec->pix_fmt = AV_PIX_FMT_RGB24;
    frame->format = codec->pix_fmt;
    codec->time_base = AVRational{1, 1};
    int status = avcodec_open2(codec.get(), encoder, nullptr);
    if (status >= 0) {
        status = av_frame_get_buffer(frame.get(), 0);
    }
    if (status < 0) {
        return CodecError("Initialize PNG encoder", status);
    }
    // PNG takes RGB24 at the source size. Copy only visible pixels into the
    // encoder's aligned rows, including when the last source row has no padding.
    for (int y = 0; y < source.height_; ++y) {
        const auto* in = source.bgra_.data() + static_cast<std::size_t>(y) * source.width_ * 4;
        auto* out = frame->data[0] + static_cast<std::size_t>(y) * frame->linesize[0];
        for (int x = 0; x < source.width_; ++x) {
            out[x * 3] = in[x * 4 + 2];
            out[x * 3 + 1] = in[x * 4 + 1];
            out[x * 3 + 2] = in[x * 4];
        }
    }
    status = avcodec_send_frame(codec.get(), frame.get());
    if (status >= 0) {
        status = avcodec_receive_packet(codec.get(), packet.get());
    }
    if (status < 0) {
        return CodecError("Encode PNG", status);
    }
    auto saved = XOS::Common::WriteFileAtomically(path, {packet->data, static_cast<std::size_t>(packet->size)});
    return saved ? Result<void>::Success() : FileError(saved.GetError());
}

Result<void> Record(Stream& stream, const std::filesystem::path& path,
    int frameRate, const std::atomic_bool& stop) {
    const auto deadline = Clock::now() + 10s;
    std::optional<VideoFrame> first;
    while (!stop.load(std::memory_order_relaxed) && Clock::now() < deadline) {
        auto sample = stream.Read(std::min(deadline, Clock::now() + 100ms));
        if (stop.load(std::memory_order_relaxed)) {
            break;
        }
        if (!sample) {
            if (sample.GetError().code_ == ErrorCode::TIMEOUT) {
                continue;
            }
            return Result<void>::Failure(std::move(sample).GetError());
        }
        auto* image = std::get_if<VideoFrame>(&sample.GetValue());
        if (!image || !ValidFrame(*image)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "The window returned an invalid first frame"});
        }
        first.emplace(std::move(*image));
        break;
    }
    if (!first) {
        if (stop.load(std::memory_order_relaxed)) {
            return Result<void>::Failure({ErrorCode::CANCELLED, "Recording stopped before the first frame"});
        }
        return Result<void>::Failure({ErrorCode::TIMEOUT, "The window produced no frames"});
    }
    std::error_code error;
    const auto destination = std::filesystem::absolute(path, error);
    if (error) {
        return FileError(error);
    }
    auto output = AtomicFileWriter::Open(destination);
    if (!output) {
        return FileError(output.GetError());
    }
    auto& file = output.GetValue();
    auto encoded = EncodeRecording(stream, file, std::move(*first), frameRate, stop);
    if (!encoded) {
        return encoded;
    }
    if (auto flushError = file.Flush()) {
        return FileError(flushError);
    }
    if (auto publishError = file.Publish()) {
        return FileError(publishError);
    }
    return Result<void>::Success();
}

}  // namespace XOS::Capture::Detail

namespace XOS::Capture {
namespace {

bool ValidPath(const std::filesystem::path& path) {
    return path.has_filename() && XOS::Common::IsValidFilePath(path);
}

}  // namespace

Result<void> SaveScreenshot(const std::filesystem::path& path, const Options& options,
    std::chrono::milliseconds timeout) {
    if (!ValidPath(path)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Invalid screenshot destination"});
    }
    if (!avcodec_find_encoder(AV_CODEC_ID_PNG)) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED, "This FFmpeg build lacks the PNG encoder"});
    }
    auto frame = Screenshot(options, timeout);
    if (!frame) {
        return Result<void>::Failure(std::move(frame).GetError());
    }
    return Detail::WritePng(path, frame.GetValue());
}

Result<void> RecordWindow(const Options& options, const std::filesystem::path& path,
    const std::atomic_bool& stop) {
    if (options.source_ != Source::WINDOW || !ValidPath(path)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a window source and a destination"});
    }
    if (stop.load(std::memory_order_relaxed)) {
        return Result<void>::Failure({ErrorCode::CANCELLED, "Recording cancelled before opening the window"});
    }
    if (!avcodec_find_encoder(AV_CODEC_ID_MPEG4) || !av_guess_format("mp4", nullptr, nullptr)) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED, "This FFmpeg build lacks MPEG-4 or MP4 output"});
    }
    auto stream = Open(options, stop);
    if (!stream) {
        return Result<void>::Failure(std::move(stream).GetError());
    }
    return Detail::Record(*stream.GetValue(), path, options.frames_per_second_, stop);
}

}  // namespace XOS::Capture
