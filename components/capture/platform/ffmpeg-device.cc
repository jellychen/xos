/**
 * @file ffmpeg-device.cc
 * @brief Native device demuxers for Windows and Unix desktops.
 */

#include "ffmpeg-device.h"
#include "../pixels.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavdevice/avdevice.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <string_view>
#include <thread>

namespace XOS::Capture::Detail {

#if defined(_WIN32) && !defined(__CYGWIN__)
std::string DefaultWindowsInput(bool camera);
#endif

namespace {

using OpenResult = Result<std::unique_ptr<Stream>>;
using namespace std::chrono_literals;

Error DeviceError(int status, const char* operation) {
    char reason[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, reason, sizeof(reason));
    const auto code = status == AVERROR(EACCES) || status == AVERROR(EPERM)
        ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE;
    return {code, std::string(operation) + ": " + reason};
}

class DeviceStream final : public Stream {
public:
    ~DeviceStream() override {
        swr_free(&resampler_);
        av_channel_layout_uninit(&audio_layout_);
        sws_freeContext(scaler_);
        av_packet_free(&packet_);
        av_frame_free(&frame_);
        avcodec_free_context(&codec_);
        avformat_close_input(&input_);
    }

    Result<void> Start(const AVInputFormat& format, const std::string& device,
        AVDictionary*& options, AVMediaType media, const OpenControl& control) {
        input_ = avformat_alloc_context();
        if (!input_ || !frame_ || !packet_) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "Could not allocate input buffers"});
        }
        deadline_ = std::min(Clock::now() + 10s, control.deadline_);
        open_cancel_ = control.cancel_;
        input_->interrupt_callback = {[](void* context) -> int {
            const auto& stream = *static_cast<DeviceStream*>(context);
            return Clock::now() >= stream.deadline_ ||
                (stream.open_cancel_ && stream.open_cancel_->load(std::memory_order_relaxed));
        }, this};
        input_->flags |= AVFMT_FLAG_NONBLOCK;
        const auto opened = avformat_open_input(&input_, device.c_str(), &format, &options);
        open_cancel_ = nullptr;
        if (opened < 0) {
            if (auto error = control.Interruption()) {
                return Result<void>::Failure(std::move(*error));
            }
            if (opened == AVERROR_EXIT && Clock::now() >= deadline_) {
                return Result<void>::Failure({ErrorCode::TIMEOUT, "Opening the capture device timed out"});
            }
            return Result<void>::Failure(DeviceError(opened, "Open capture device"));
        }
        track_ = av_find_best_stream(input_, media, -1, -1, nullptr, 0);
        if (track_ < 0) {
            return Result<void>::Failure(DeviceError(track_, "Find requested capture stream"));
        }
        const auto* parameters = input_->streams[track_]->codecpar;
        const auto* decoder = avcodec_find_decoder(parameters->codec_id);
        if (!decoder) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "FFmpeg lacks the capture device's decoder"});
        }
        codec_ = avcodec_alloc_context3(decoder);
        if (!codec_) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "Could not allocate capture decoder"});
        }
        auto status = avcodec_parameters_to_context(codec_, parameters);
        codec_->max_pixels = kMaxVideoPixels;
        codec_->thread_count = 1;
        if (status >= 0) {
            status = avcodec_open2(codec_, decoder, nullptr);
        }
        if (status < 0) {
            return Result<void>::Failure(DeviceError(status, "Open capture decoder"));
        }
        return Result<void>::Success();
    }

    Result<Sample> Read(Clock::time_point deadline) override {
        deadline_ = deadline;
        while (Clock::now() < deadline_) {
            auto status = avcodec_receive_frame(codec_, frame_);
            if (status >= 0) {
                auto result = codec_->codec_type == AVMEDIA_TYPE_VIDEO ? ConvertVideo() : ConvertAudio();
                av_frame_unref(frame_);
                return result;
            }
            if (status != AVERROR(EAGAIN)) {
                return Result<Sample>::Failure(DeviceError(status, "Decode capture frame"));
            }
            status = av_read_frame(input_, packet_);
            if (status == AVERROR(EAGAIN)) {
                std::this_thread::sleep_until(std::min(deadline_, Clock::now() + 2ms));
                continue;
            }
            if (status < 0) {
                if (Clock::now() >= deadline_ && (status == AVERROR_EXIT || status == AVERROR(ETIMEDOUT))) {
                    break;
                }
                return Result<Sample>::Failure(DeviceError(status, "Read capture device"));
            }
            if (packet_->stream_index == track_) {
                status = avcodec_send_packet(codec_, packet_);
            }
            av_packet_unref(packet_);
            if (status < 0) {
                return Result<Sample>::Failure(DeviceError(status, "Submit capture packet"));
            }
        }
        return Result<Sample>::Failure({ErrorCode::TIMEOUT, "No device sample arrived before the deadline"});
    }

private:
    Result<Sample> ConvertVideo() {
        if (!ValidDimensions(frame_->width, frame_->height)) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "The device reported invalid video dimensions"});
        }
        if ((frame_->format == AV_PIX_FMT_BGRA || frame_->format == AV_PIX_FMT_BGR0) &&
            frame_->linesize[0] >= frame_->width * 4) {
            auto result = AllocateFrame(frame_->width, frame_->height);
            if (!ConvertPixels(result, PixelFormat::BGRA, {frame_->data[0]}, {frame_->linesize[0]})) {
                return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Invalid device pixel layout"});
            }
            return Result<Sample>::Success(std::move(result));
        }
        scaler_ = sws_getCachedContext(scaler_, frame_->width, frame_->height,
            static_cast<AVPixelFormat>(frame_->format), frame_->width, frame_->height, AV_PIX_FMT_BGRA,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!scaler_) {
            return Result<Sample>::Failure({ErrorCode::UNSUPPORTED, "Unsupported FFmpeg device pixel format"});
        }
        auto result = AllocateFrame(frame_->width, frame_->height);
        std::uint8_t* destination[4] = {result.bgra_.data()};
        const int stride[4] = {result.width_ * 4};
        if (sws_scale(scaler_, frame_->data, frame_->linesize, 0, frame_->height,
                destination, stride) != result.height_) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not convert capture pixels"});
        }
        for (std::size_t i = 3; i < result.bgra_.size(); i += 4) {
            result.bgra_[i] = 255;
        }
        return Result<Sample>::Success(std::move(result));
    }

    int ConfigureAudio() {
        if (resampler_ && audio_rate_ == frame_->sample_rate && audio_format_ == frame_->format &&
            av_channel_layout_compare(&audio_layout_, &frame_->ch_layout) == 0) {
            return 0;
        }
        swr_free(&resampler_);
        av_channel_layout_uninit(&audio_layout_);
        int status = av_channel_layout_copy(&audio_layout_, &frame_->ch_layout);
        if (status < 0) {
            return status;
        }
        AVChannelLayout fallback{};
        auto* layout = &audio_layout_;
        if (layout->order == AV_CHANNEL_ORDER_UNSPEC) {
            av_channel_layout_default(&fallback, layout->nb_channels);
            layout = &fallback;
        }
        audio_rate_ = frame_->sample_rate;
        audio_format_ = frame_->format;
        status = swr_alloc_set_opts2(&resampler_, layout, AV_SAMPLE_FMT_FLT, audio_rate_,
            layout, static_cast<AVSampleFormat>(audio_format_), audio_rate_, 0, nullptr);
        av_channel_layout_uninit(&fallback);
        if (status >= 0) {
            status = swr_init(resampler_);
        }
        if (status < 0) {
            swr_free(&resampler_);
        }
        return status;
    }

    Result<Sample> ConvertAudio() {
        const auto channels = frame_->ch_layout.nb_channels;
        const auto rate = frame_->sample_rate;
        if (channels < 1 || channels > 32 || rate < 1 || rate > 768000 ||
            frame_->nb_samples < 1 || frame_->nb_samples > rate) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "The microphone reported invalid PCM parameters"});
        }
        auto status = ConfigureAudio();
        if (status < 0) {
            return Result<Sample>::Failure(DeviceError(status, "Configure PCM conversion"));
        }
        AudioBlock result{rate, channels, Clock::now(),
            std::vector<float>(static_cast<std::size_t>(frame_->nb_samples) * channels)};
        std::uint8_t* data = reinterpret_cast<std::uint8_t*>(result.samples_.data());
        status = swr_convert(resampler_, &data, frame_->nb_samples,
            const_cast<const std::uint8_t**>(frame_->extended_data), frame_->nb_samples);
        if (status < 0) {
            swr_free(&resampler_);
            return Result<Sample>::Failure(DeviceError(status, "Convert microphone PCM"));
        }
        result.samples_.resize(static_cast<std::size_t>(status) * channels);
        for (auto& value : result.samples_) {
            value = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
        }
        return Result<Sample>::Success(std::move(result));
    }

    AVFormatContext* input_ = nullptr;
    AVCodecContext* codec_ = nullptr;
    AVFrame* frame_ = av_frame_alloc();
    AVPacket* packet_ = av_packet_alloc();
    SwsContext* scaler_ = nullptr;
    SwrContext* resampler_ = nullptr;
    AVChannelLayout audio_layout_{};
    int audio_rate_ = 0;
    int audio_format_ = AV_SAMPLE_FMT_NONE;
    Clock::time_point deadline_;
    const std::atomic_bool* open_cancel_ = nullptr;
    int track_ = -1;
};

const AVInputFormat* FindInput(const char* name) {
    static const bool registered = [] { avdevice_register_all(); return true; }();
    (void)registered;
    return av_find_input_format(name);
}

}  // namespace

bool HasDeviceInput(const char* name) noexcept {
    return FindInput(name) != nullptr;
}

OpenResult OpenDevice(const char* name, std::string device, const Options& source,
    const OpenControl& control, std::uint64_t window) {
    if (auto error = control.Interruption()) {
        return OpenResult::Failure(std::move(*error));
    }
    const auto media = source.source_ == Source::MICROPHONE ? AVMEDIA_TYPE_AUDIO : AVMEDIA_TYPE_VIDEO;
    const auto* format = FindInput(name);
    if (!format) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, std::string("FFmpeg lacks the capture input ") + name});
    }
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (std::string_view(name) == "dshow") {
        if (device.empty()) {
            device = DefaultWindowsInput(media == AVMEDIA_TYPE_VIDEO);
            if (device.empty()) {
                return OpenResult::Failure({ErrorCode::UNAVAILABLE, "No matching DirectShow input device"});
            }
        }
        device = (media == AVMEDIA_TYPE_VIDEO ? "video=" : "audio=") + device;
    }
#endif
    AVDictionary* options = nullptr;
    if (source.source_ == Source::SCREEN || source.source_ == Source::WINDOW) {
        av_dict_set_int(&options, "framerate", source.frames_per_second_, 0);
        av_dict_set(&options, "draw_mouse", "0", 0);
        if (window != 0) {
            av_dict_set_int(&options, "window_id", static_cast<std::int64_t>(window), 0);
        }
    }
    auto stream = std::make_unique<DeviceStream>();
    auto started = stream->Start(*format, device, options, media, control);
    av_dict_free(&options);
    return started ? OpenResult::Success(std::move(stream)) : OpenResult::Failure(std::move(started).GetError());
}

}  // namespace XOS::Capture::Detail
