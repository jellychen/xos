/**
 * @file capture-tests.cc
 * @brief Verify capture contract and file output without hardware or OS prompts.
 */

#include <components/capture/async-stream.h>
#if defined(__APPLE__)
#include <components/capture/pixels.h>
#endif

#include <common/files/temporary-directory.h>
#include <common/files/util.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

using namespace XOS::Capture;
using namespace std::chrono_literals;

VideoFrame Image(int width = 65, int height = 49) {
    VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(width * height * 4)};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto pixel = (y * width + x) * 4;
            frame.bgra_[pixel] = static_cast<std::uint8_t>(y * 4);
            frame.bgra_[pixel + 1] = static_cast<std::uint8_t>(x * 3);
            frame.bgra_[pixel + 2] = 128;
            frame.bgra_[pixel + 3] = 255;
        }
    }
    return frame;
}

class VideoSource final : public Stream {
public:
    VideoSource(std::atomic_bool& stop, bool fail) : stop_(stop), fail_(fail) {}

    Result<Sample> Read(Clock::time_point) override {
        if (index_ > 0 && fail_) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "Window closed"});
        }
        if (index_ > 0) {
            std::this_thread::sleep_for(35ms);
        }
        if (++index_ == 4) {
            stop_.store(true, std::memory_order_relaxed);
        }
        return Result<Sample>::Success(index_ > 2 ? Image(24, 70) : Image());
    }

private:
    std::atomic_bool& stop_;
    bool fail_;
    int index_ = 0;
};

class StaticSource final : public Stream {
public:
    explicit StaticSource(std::atomic_bool& stop) : stop_(stop) {}

    Result<Sample> Read(Clock::time_point deadline) override {
        if (reads_++ == 0) {
            return Result<Sample>::Success(Image());
        }
        std::this_thread::sleep_until(deadline);
        if (reads_ == 3) {
            stop_.store(true, std::memory_order_relaxed);
        }
        return Result<Sample>::Failure({ErrorCode::TIMEOUT, "Static window"});
    }

private:
    std::atomic_bool& stop_;
    int reads_ = 0;
};

bool InspectMp4(const std::filesystem::path& path, bool staticWindow) {
    AVFormatContext* raw = nullptr;
    const auto utf8 = path.u8string();
    if (avformat_open_input(&raw, reinterpret_cast<const char*>(utf8.c_str()), nullptr, nullptr) < 0) {
        return false;
    }
    const auto closeFile = [](AVFormatContext* file) { avformat_close_input(&file); };
    const std::unique_ptr<AVFormatContext, decltype(closeFile)> file(raw, closeFile);
    if (avformat_find_stream_info(raw, nullptr) < 0 || raw->nb_streams != 1) {
        return false;
    }
    const AVStream& track = *raw->streams[0];
    if (track.codecpar->codec_type != AVMEDIA_TYPE_VIDEO || track.codecpar->width != 64 || track.codecpar->height != 48) {
        return false;
    }
    const auto* decoder = avcodec_find_decoder(track.codecpar->codec_id);
    if (!decoder) {
        return false;
    }
    const auto closeCodec = [](AVCodecContext* codec) { avcodec_free_context(&codec); };
    const auto freePacket = [](AVPacket* packet) { av_packet_free(&packet); };
    const auto freeFrame = [](AVFrame* frame) { av_frame_free(&frame); };
    const std::unique_ptr<AVCodecContext, decltype(closeCodec)> codec(avcodec_alloc_context3(decoder), closeCodec);
    const std::unique_ptr<AVPacket, decltype(freePacket)> packet(av_packet_alloc(), freePacket);
    const std::unique_ptr<AVFrame, decltype(freeFrame)> frame(av_frame_alloc(), freeFrame);
    if (!codec || !packet || !frame || avcodec_parameters_to_context(codec.get(), track.codecpar) < 0 ||
        avcodec_open2(codec.get(), decoder, nullptr) < 0) {
        return false;
    }
    int packets = 0;
    int frames = 0;
    bool letterbox = false;
    bool timings = true;
    std::int64_t end = 0;
    while (av_read_frame(raw, packet.get()) >= 0) {
        timings &= packet->pts >= end && packet->duration > 0;
        end = packet->pts + packet->duration;
        ++packets;
        if (avcodec_send_packet(codec.get(), packet.get()) < 0) {
            return false;
        }
        av_packet_unref(packet.get());
        while (avcodec_receive_frame(codec.get(), frame.get()) >= 0) {
            ++frames;
            const auto* row = frame->data[0] + frame->linesize[0] * 24;
            letterbox |= row[0] <= 22 && row[63] <= 22 && row[32] > 45;
        }
    }
    if (staticWindow) {
        return timings && packets == 1 && frames == 1 && end * av_q2d(track.time_base) >= 0.17;
    }
    return timings && packets >= 3 && frames == packets && letterbox;
}

bool Check(bool pass, const char* message) {
    if (!pass) {
        std::fprintf(stderr, "%s\n", message);
    }
    return pass;
}

#if defined(__APPLE__)
bool TestNativePixels() {
    using Detail::ConvertPixels;
    using Detail::PixelFormat;

    // The last row ends at its last pixel, as with an Android Image plane.
    const std::array<std::uint8_t, 11> y{126, 126, 126, 0, 126, 126, 126, 0, 126, 126, 126};
    const std::array<std::uint8_t, 5> u{96, 96, 0, 96, 96};
    const std::array<std::uint8_t, 5> v{160, 160, 0, 160, 160};
    const std::array<std::uint8_t, 10> uv{96, 160, 96, 160, 0, 0, 96, 160, 96, 160};
    const std::array<std::uint8_t, 10> vu{160, 96, 160, 96, 0, 0, 160, 96, 160, 96};
    auto planar = Image(3, 3);
    auto nv12 = Image(3, 3);
    auto nv21 = Image(3, 3);
    if (!ConvertPixels(planar, PixelFormat::I420, {y.data(), u.data(), v.data()}, {4, 3, 3}) ||
        !ConvertPixels(nv12, PixelFormat::NV12, {y.data(), uv.data()}, {4, 6}) ||
        !ConvertPixels(nv21, PixelFormat::NV21, {y.data(), vu.data()}, {4, 6}) ||
        ConvertPixels(nv21, PixelFormat::NV21, {y.data(), vu.data()}, {4, 3})) {
        return false;
    }
    for (std::size_t i = 0; i < planar.bgra_.size(); i += 4) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const auto value = planar.bgra_[i + channel];
            if (std::abs(value - nv12.bgra_[i + channel]) > 2 || std::abs(value - nv21.bgra_[i + channel]) > 2) {
                return false;
            }
        }
        if (planar.bgra_[i + 2] <= planar.bgra_[i] ||
            planar.bgra_[i + 3] != 255 || nv12.bgra_[i + 3] != 255 || nv21.bgra_[i + 3] != 255) {
            return false;
        }
    }
    const std::array<std::uint8_t, 12> rgba{1, 2, 3, 4, 0, 0, 0, 0, 5, 6, 7, 8};
    auto packed = Image(1, 2);
    return ConvertPixels(packed, PixelFormat::RGBA, {rgba.data()}, {8}) &&
        packed.bgra_ == std::vector<std::uint8_t>{3, 2, 1, 255, 7, 6, 5, 255};
}
#endif

}  // namespace

int main(int argc, char** argv) {
    const auto bad = Screenshot(Options{.source_ = Source::CAMERA});
    bool pass = Check(!bad && bad.GetError().code_ == ErrorCode::INVALID_ARGUMENT, "Camera accepted as screenshot source");
#if defined(__APPLE__)
    pass &= Check(TestNativePixels(), "Native pixel conversion failed with odd dimensions or exact-sized rows");
#endif
    const auto badRate = Open(Options{.frames_per_second_ = 0});
    pass &= Check(!badRate && badRate.GetError().code_ == ErrorCode::INVALID_ARGUMENT, "Invalid rate accepted");
    const auto badTimeout = Open(Options{.open_timeout_ = 0ms});
    pass &= Check(!badTimeout && badTimeout.GetError().code_ == ErrorCode::INVALID_ARGUMENT, "Invalid startup timeout accepted");
    const std::atomic_bool cancelled{true};
    const auto preCancelled = Open(Options{}, cancelled);
    pass &= Check(!preCancelled && preCancelled.GetError().code_ == ErrorCode::CANCELLED, "Pre-cancelled startup reached the native backend");
    pass &= Check(Detail::WaitForFrame(Clock::time_point::min(), Clock::now() + 100ms),
        "The first paced frame could not be read immediately");
    pass &= Check(!Detail::WaitForFrame(Clock::time_point::min(), Clock::time_point::min()),
        "A paced frame was allowed after an expired deadline");
    Detail::SampleQueue queue;
    queue.Push(Image(2, 2));
    queue.Push(Image(3, 3));
    pass &= Check(static_cast<bool>(queue.WaitReady({Clock::now() + 1s, nullptr})), "Startup did not detect the first frame");
    auto recent = queue.Read(Clock::now());
    pass &= Check(recent && std::get<VideoFrame>(recent.GetValue()).width_ == 3, "Video queue did not keep the latest frame");
    auto empty = queue.Read(Clock::now());
    pass &= Check(!empty && empty.GetError().code_ == ErrorCode::TIMEOUT, "Empty queue did not time out");
    auto startupTimeout = queue.WaitReady({Clock::now() + 5ms, nullptr});
    pass &= Check(!startupTimeout && startupTimeout.GetError().code_ == ErrorCode::TIMEOUT, "Empty startup did not time out");
    std::atomic_bool cancelStartup{false};
    std::thread cancelWorker([&] { std::this_thread::sleep_for(10ms); cancelStartup.store(true); });
    auto startupCancelled = queue.WaitReady({Clock::now() + 1s, &cancelStartup});
    cancelWorker.join();
    pass &= Check(!startupCancelled && startupCancelled.GetError().code_ == ErrorCode::CANCELLED, "Startup ignored cancellation");
    queue.Push(Image());
    queue.Fail({ErrorCode::PERMISSION_DENIED, "Denied"});
    queue.Push(Image());
    auto denied = queue.Read(Clock::now());
    pass &= Check(!denied && denied.GetError().code_ == ErrorCode::PERMISSION_DENIED, "Queue lost terminal error");
    auto startupDenied = queue.WaitReady({Clock::now() + 1s, nullptr});
    pass &= Check(!startupDenied && startupDenied.GetError().code_ == ErrorCode::PERMISSION_DENIED, "Startup lost the permission denial");

    auto temp = XOS::Common::TemporaryDirectory::Create();
    if (!Check(static_cast<bool>(temp), "Could not create test directory")) {
        return 1;
    }
    const auto parent = argc == 2 ? std::filesystem::path(argv[1]) : temp.GetValue().Path();
    const auto png = parent / "capture.png";
    const auto mp4 = parent / "capture.mp4";
    const auto written = Detail::WritePng(png, Image());
    pass &= Check(static_cast<bool>(written), written ? "" : written.GetError().message_.c_str());
    const std::array<std::uint8_t, 8> signature{137, 'P', 'N', 'G', 13, 10, 26, 10};
    auto pngBytes = XOS::Common::ReadFile(png, 1024 * 1024);
    pass &= Check(pngBytes && pngBytes.GetValue().size() > signature.size() &&
        std::equal(signature.begin(), signature.end(), pngBytes.GetValue().begin()), "Invalid PNG output");

    std::atomic_bool stop{false};
    VideoSource source(stop, false);
    const auto recorded = Detail::Record(source, mp4, 30, stop);
    pass &= Check(static_cast<bool>(recorded), recorded ? "" : recorded.GetError().message_.c_str());
    pass &= Check(InspectMp4(mp4, false), "Resized window MP4 does not decode with stable geometry and timestamps");
    auto before = XOS::Common::ReadFile(mp4, 1024 * 1024);
    pass &= Check(before && before.GetValue().size() > 512 &&
        std::string_view(reinterpret_cast<const char*>(before.GetValue().data()) + 4, 4) == "ftyp", "Invalid MP4 output");

    std::atomic_bool failureStop{false};
    VideoSource failedSource(failureStop, true);
    const auto failure = Detail::Record(failedSource, mp4, 30, failureStop);
    pass &= Check(!failure && failure.GetError().code_ == ErrorCode::UNAVAILABLE, "Capture loss did not fail the recording");
    const auto after = XOS::Common::ReadFile(mp4, 1024 * 1024);
    pass &= Check(before && after && before.GetValue() == after.GetValue(), "Failed recording replaced the destination");

    std::atomic_bool staticStop{false};
    StaticSource staticSource(staticStop);
    const auto still = parent / "capture-static.mp4";
    auto staticRecording = Detail::Record(staticSource, still, 30, staticStop);
    pass &= Check(staticRecording && InspectMp4(still, true), "Static window MP4 lost its duration or added a duplicate image");
    VideoSource cancelledSource(staticStop, false);
    const auto cancelledRecording = Detail::Record(cancelledSource, still, 30, staticStop);
    pass &= Check(!cancelledRecording && cancelledRecording.GetError().code_ == ErrorCode::CANCELLED && InspectMp4(still, true),
        "Cancelled recording overwrote a completed file");
    return pass ? 0 : 1;
}
