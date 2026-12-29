/**
 * @file gif.h
 * @brief Declares a timed GIF view with file and memory inputs.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_GIF_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_GIF_H

#include "../../base/element.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

class SkData;
class SkImage;

namespace XOS::UI {
namespace Detail {
class GifAnimation;
}

/**
 * @brief Displays GIF images and schedules redraws at encoded frame boundaries.
 */
class GifView final : public Element {
public:

    /**
     * @brief Current playback state.
     */
    enum class State {
        /**
         * @brief No GIF is loaded.
         */
        EMPTY,

        /**
         * @brief The first frame is ready for playback.
         */
        STOPPED,

        /**
         * @brief Frame deadlines are active.
         */
        PLAYING,

        /**
         * @brief The current position is held.
         */
        PAUSED,

        /**
         * @brief Playback reached the end of its last scheduled loop.
         */
        FINISHED,

        /**
         * @brief Decoding failed after playback began. The last good frame is still visible.
         */
        ERROR,
    };

    /**
     * @brief Create an empty GIF view.
     */
    GifView();

    /**
     * @brief Release codec data and cached pixels.
     */
    ~GifView() override;

    /**
     * @brief Apply a GIF property or an ordinary element attribute.
     * @param name Declarative property name.
     * @param value Borrowed property value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibleImageRole();
    }

    /**
     * @brief Load a regular local GIF file.
     * @param path Native filesystem path.
     * @return True on successful loading. Failure preserves the previous asset.
     */
    [[nodiscard]] bool LoadFile(const std::filesystem::path& path);

    /**
     * @brief Copy encoded bytes and load the GIF.
     * @param bytes Caller-owned input valid for the duration of this call.
     * @return True on successful loading. Failure preserves the previous asset.
     */
    [[nodiscard]] bool LoadMemory(std::span<const std::uint8_t> bytes);

    /**
     * @brief Load and retain immutable GIF data without copying its encoded bytes.
     * @param data Owned or shared GIF data.
     * @return True on successful loading. Failure preserves the previous asset.
     */
    [[nodiscard]] bool LoadData(sk_sp<const SkData> data);

    /**
     * @brief Play or resume the current GIF. Completed animations restart from the beginning.
     * @return True when an animated asset can play.
     */
    bool Play();

    /**
     * @brief Pause on the current picture.
     */
    void Pause() noexcept;

    /**
     * @brief Rewind and remain stopped.
     * @return True when the first frame was established.
     */
    bool Stop();

    /**
     * @brief Seek within one play-through without starting paused playback.
     * @param position Time offset clamped to the duration of one play-through.
     * @return True when the picture at that position was decoded.
     */
    [[nodiscard]] bool Seek(std::chrono::milliseconds position);

    /**
     * @brief Choose how a subsequently loaded animation begins.
     * @param autoplay True to play automatically after loading.
     */
    void SetAutoplay(bool autoplay) noexcept;

    /**
     * @brief Override repetition or use the GIF's own loop metadata.
     * @param loop True for indefinite looping, false for one pass, or empty for the source policy.
     */
    void SetLoop(std::optional<bool> loop) noexcept;

    /**
     * @brief Set the playback speed.
     * @param rate Positive finite multiplier.
     * @return True when accepted.
     */
    bool SetPlaybackRate(double rate) noexcept;

    /**
     * @brief Set how the full frame fits the assigned rectangle.
     * @param cover True to cover and crop centered overflow.
     */
    void SetCover(bool cover) noexcept;

    /**
     * @brief Query the playback state.
     * @return Current GIF state.
     */
    [[nodiscard]] State GetState() const noexcept;

    /**
     * @brief Query the number of frames.
     * @return Zero if no GIF is loaded.
     */
    [[nodiscard]] int GetFrameCount() const noexcept;

    /**
     * @brief Query the visible frame number.
     * @return Zero-based frame index, or negative when the view is empty.
     */
    [[nodiscard]] int GetCurrentFrame() const noexcept;

    /**
     * @brief Query the duration of one play-through.
     * @return Duration, or zero for an empty view.
     */
    [[nodiscard]] std::chrono::milliseconds GetDuration() const noexcept;

    /**
     * @brief Read the time position in the current play-through.
     * @return Current position in milliseconds.
     */
    [[nodiscard]] std::chrono::milliseconds GetPosition() const noexcept;

private:

    /**
     * @brief Release pending animation state when the host stops advancing frames.
     */
    void OnAnimationsStopped() noexcept override {
        Pause();
    }

    /**
     * @brief Change state and register or unregister native frame preparation.
     * @param state Next playback state.
     */
    void SetState(State state) noexcept;

    /**
     * @brief Update the visible picture only if its frame index changed.
     * @param index Next frame index.
     * @return True when the frame is available.
     */
    bool ShowFrame(int index);

    /**
     * @brief Calculate the visible position, including repeat boundaries.
     * @return Time in the current play-through in milliseconds.
     */
    [[nodiscard]] double Position() const noexcept;

    /**
     * @brief Advance playback once and schedule the next encoded frame boundary.
     * @param now Current native draw timestamp.
     * @return False to avoid continuous display-paced redraws between GIF frames.
     */
    bool OnFrame(Window::Clock::time_point now) override;

    /**
     * @brief Measure the GIF's natural logical size.
     * @return Dimensions, or zero if no asset is installed.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Composite the current immutable picture through Skia.
     * @param canvas Active view canvas.
     * @param bounds Element-local layout bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief GIF decoder and frame dependency index.
     */
    std::unique_ptr<Detail::GifAnimation> animation_;

    /**
     * @brief Current immutable frame, retained by any tile recordings.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Time of the last native paint used for playback.
     */
    std::optional<Window::Clock::time_point> last_tick_;

    /**
     * @brief Playback time across all loops in milliseconds.
     */
    double elapsed_ = 0;

    /**
     * @brief Playback speed multiplier.
     */
    double rate_ = 1;

    /**
     * @brief Current frame index, or negative before loading.
     */
    int frame_ = -1;

    /**
     * @brief Current playback state.
     */
    State state_ = State::EMPTY;

    /**
     * @brief Repeat override, or empty to honor the GIF file.
     */
    std::optional<bool> loop_;

    /**
     * @brief Whether newly loaded animations start automatically.
     */
    bool autoplay_ = true;

    /**
     * @brief Whether frames fill and crop to the view bounds.
     */
    bool cover_ = false;
};

}

#endif
