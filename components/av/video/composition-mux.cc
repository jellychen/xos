/**
 * @file composition-mux.cc
 * @brief Combines encoded audio and video using bounded packet interleaving.
 */

#include "composition.h"
#include "export-control.h"
#include "media-input.h"
#include "operation.h"

#include <limits>
#include <utility>

namespace XOS::AV {
namespace {

/**
 * @brief One packet cursor over a specified stream in a local media file.
 */
class PacketTrack final {
public:

    /**
     * @brief Open the selected source track.
     * @param path Input file path.
     * @param type Media type required by the destination.
     * @param index Optional absolute input stream index.
     * @param stop Cancellation signal for input I/O.
     */
    PacketTrack(
        const std::filesystem::path& path,
        AVMediaType                  type,
        std::optional<int>           index,
        Common::StopToken            stop)
        : input_(path, stop), source_(input_.Find(type, index)) {
        if (!source_) {
            throw Error{
                Error::Code::NO_TRACK,
                type == AVMEDIA_TYPE_VIDEO ? "Missing video track" : "Missing audio track"};
        }
        if (!packet_) {
            throw std::bad_alloc();
        }
        start_ = source_->start_time == AV_NOPTS_VALUE
                     ? av_rescale_q(
                           std::max<std::int64_t>(0, input_.Format()->start_time),
                           Detail::kMediaTimeBase,
                           source_->time_base)
                     : source_->start_time;
    }

    /**
     * @brief Copy track settings and codec configuration into the destination.
     * @param context Destination muxer.
     * @param delay Placement on the output timeline.
     */
    void AddTo(AVFormatContext& context, MediaTime delay) {
        if (avformat_query_codec(
                context.oformat, source_->codecpar->codec_id, FF_COMPLIANCE_NORMAL) == 0) {
            throw Error{
                Error::Code::UNSUPPORTED,
                std::string("Output container does not support ") +
                    avcodec_get_name(source_->codecpar->codec_id) +
                    "; export a composition to transcode"};
        }
        target_ = avformat_new_stream(&context, nullptr);
        if (!target_) {
            throw std::bad_alloc();
        }
        Detail::Check(
            avcodec_parameters_copy(target_->codecpar, source_->codecpar),
            Error::Code::OUTPUT,
            "Copy stream format");
        target_->codecpar->codec_tag = 0;
        target_->time_base           = source_->time_base;
        target_->avg_frame_rate      = source_->avg_frame_rate;
        target_->sample_aspect_ratio = source_->sample_aspect_ratio;
        target_->disposition         = source_->disposition;
        Detail::Check(
            av_dict_copy(&target_->metadata, source_->metadata, 0),
            Error::Code::OUTPUT,
            "Copy stream metadata");
        delay_ = delay;
    }

    /**
     * @brief Read the next selected packet, skipping all other tracks.
     * @return True if one packet is ready for muxing.
     */
    bool Load() {
        while (input_.Read(packet_.get())) {
            if (packet_->stream_index == source_->index) {
                return true;
            }
            av_packet_unref(packet_.get());
        }
        return false;
    }

    /**
     * @brief Compute the sort key of the next packet in the output time base.
     * @return Relative decode time used for interleaving.
     */
    MediaTime Time() const {
        const auto ticks = packet_->dts != AV_NOPTS_VALUE ? packet_->dts : packet_->pts;
        return MediaTime(av_sat_add64(
            delay_.count(),
            ticks == AV_NOPTS_VALUE
                ? 0
                : av_rescale_q(
                      av_sat_sub64(ticks, start_), source_->time_base, Detail::kMediaTimeBase)));
    }

    /**
     * @brief Get the estimated timeline end of this track.
     * @return Duration including placement, when known.
     */
    MediaTime End() const {
        return MediaTime(av_sat_add64(
            delay_.count(), Detail::TrackDuration(*source_).value_or(MediaTime{}).count()));
    }

    /**
     * @brief Rewrite timestamps in the muxer's chosen track time base and submit the packet.
     * @param muxer Open container accepting interleaved packets.
     */
    void Write(XOS::Detail::MediaMuxer& muxer) {
        const auto delay = av_rescale_q(delay_.count(), Detail::kMediaTimeBase, target_->time_base);
        auto       adjust = [&](std::int64_t ticks) {
            return ticks == AV_NOPTS_VALUE ? ticks
                                                 : av_sat_add64(
                                                 delay,
                                                 av_rescale_q(
                                                     av_sat_sub64(ticks, start_),
                                                     source_->time_base,
                                                     target_->time_base));
        };
        packet_->pts      = adjust(packet_->pts);
        packet_->dts      = adjust(packet_->dts);
        packet_->duration = av_rescale_q(packet_->duration, source_->time_base, target_->time_base);
        packet_->stream_index = target_->index;
        packet_->pos          = -1;
        muxer.WritePacket(packet_.get());
    }

private:

    Detail::MediaInput input_;     ///< Source demuxer.
    AVStream*          source_;    ///< Selected source stream.
    AVStream*          target_{};  ///< Counterpart in the output container.
    std::int64_t       start_{};   ///< Source origin in source track ticks.
    MediaTime          delay_{};   ///< Output placement measured from the start.
    XOS::Detail::FfmpegPtr<AVPacket, av_packet_free> packet_{
        av_packet_alloc()};  ///< Pending packet.
};

}  // namespace

/**
 * @brief Combine one selected track from each input without decoding.
 * @param video Video source.
 * @param audio Audio source.
 * @param output Destination, with extension used for muxer selection.
 * @param options Track selection and export controls.
 * @return Result of publishing the muxed file.
 */
Result<> Composition::Mux(
    const std::filesystem::path& video,
    const std::filesystem::path& audio,
    const std::filesystem::path& output,
    const MuxOptions&            options) {
    return Detail::Run(Error::Code::OUTPUT, [&] {
        if (output.empty() || options.audio_delay_ < MediaTime::zero()) {
            throw Error{
                Error::Code::INVALID_ARGUMENT, "Mux requires a destination and nonnegative delay"};
        }
        Detail::Report(options.control_, 0);
        PacketTrack picture(
            video, AVMEDIA_TYPE_VIDEO, options.video_track_, options.control_.stop_);
        PacketTrack sound(audio, AVMEDIA_TYPE_AUDIO, options.audio_track_, options.control_.stop_);
        XOS::Detail::MediaMuxer muxer(output, {});
        picture.AddTo(*muxer.Format(), {});
        sound.AddTo(*muxer.Format(), options.audio_delay_);
        auto videoReady = picture.Load();
        auto audioReady = sound.Load();
        if (!videoReady || !audioReady) {
            throw Error{Error::Code::NO_TRACK, "A selected track contains no packets"};
        }
        muxer.WriteHeader();
        const auto end      = std::max(picture.End(), sound.End());
        double     reported = 0;  // Throttle notifications and keep progress monotonic.
        while (videoReady || audioReady) {
            const auto useVideo = videoReady && (!audioReady || picture.Time() <= sound.Time());
            auto&      track    = useVideo ? picture : sound;
            const auto time     = track.Time();
            track.Write(muxer);
            (useVideo ? videoReady : audioReady) = track.Load();
            if (options.control_.progress_ && end > MediaTime::zero()) {
                const auto progress =
                    std::min(0.99, static_cast<double>(time.count()) / end.count());
                if (progress - reported >= 0.01) {
                    Detail::Report(options.control_, progress);
                    reported = progress;
                }
            }
        }
        Detail::Publish(muxer, options.control_);
    });
}

/**
 * @brief Queue a compressed packet mux.
 * @param video Owned video source.
 * @param audio Owned audio source.
 * @param output Owned destination path.
 * @param options Owned export options.
 * @return Future with the packet mux result.
 */
std::future<Result<>> Composition::MuxAsync(
    std::filesystem::path video,
    std::filesystem::path audio,
    std::filesystem::path output,
    MuxOptions            options) {
    return Detail::RunAsync(
        [video   = std::move(video),
         audio   = std::move(audio),
         output  = std::move(output),
         options = std::move(options)] { return Mux(video, audio, output, options); });
}

}  // namespace XOS::AV
