/**
 * @file timeline-audio.h
 * @brief Defines a seekable clip of the timeline's shared stereo mix.
 */

#ifndef XOS_AV_VIDEO_TIMELINE_AUDIO_H
#define XOS_AV_VIDEO_TIMELINE_AUDIO_H

#include "clip-fade.h"
#include "../audio/audio-reader.h"

#include <span>

namespace XOS::AV::Detail {

/**
 * @brief Audio contribution decoded on demand at the shared mixer sample rate.
 */
class TimelineAudio final {
public:

    /**
     * @brief Position a source audio range on the output timeline.
     * @param path Local file copied into the timeline.
     * @param index Absolute stream index.
     * @param begin Start on the output timeline.
     * @param end Exclusive end on the output timeline.
     * @param source First offset relative to the stream start.
     * @param gain Per-clip volume in [0, 4].
     * @param fade Validated fades relative to the audible range.
     */
    TimelineAudio(
        const std::filesystem::path& path,
        int                          index,
        MediaTime                    begin,
        MediaTime                    end,
        MediaTime                    source,
        float                        gain,
        ClipFade                     fade);

    /**
     * @brief Decode the part of this clip overlapping a mix block.
     * @param mix Interleaved stereo accumulation buffer.
     * @param scratch Reusable PCM scratch, at least as large as mix.
     * @param first Starting sample frame on the output timeline.
     * @param stop Cooperative cancellation for decoder I/O.
     */
    void
    Mix(std::span<float> mix, std::span<float> scratch, std::int64_t first, Common::StopToken stop);

private:

    std::filesystem::path path_;           ///< Resolved source path owned by the timeline.
    int                   index_;          ///< Stream index validated at preparation.
    std::int64_t          begin_;          ///< First sample on the output timeline.
    std::int64_t          end_;            ///< Exclusive last output sample.
    std::int64_t          start_;          ///< First relative sample in the source audio.
    float                 gain_;           ///< Linear clip gain.
    std::int64_t          fade_in_;        ///< Rising edge in sample frames.
    std::int64_t          fade_out_;       ///< Falling edge in sample frames.
    std::int64_t          position_{};     ///< Next relative source sample when the reader is live.
    std::optional<std::int64_t>  eof_;     ///< Earliest known exhausted sample in the clip.
    std::unique_ptr<AudioReader> reader_;  ///< Reused across contiguous reads and seeks.
};

}  // namespace XOS::AV::Detail

#endif
