/**
 * @file media.h
 * @brief Seekable, read-only media playback without a host path.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_MEDIA_H
#define APP_POCKET_FOLDER_PLATFORM_MEDIA_H

#include <include/core/SkImage.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Exact byte range reads. The provider can revoke access on navigation.
 */
struct MediaSource {
    std::string                                                 extension_;
    std::int64_t                                                size_  = 0;
    bool                                                        video_ = false;
    std::function<bool(std::int64_t, std::span<unsigned char>)> read_;
};

/**
 * @brief Progress in seconds and an optional newly decoded video frame.
 */
struct Playback {
    double         position_ = 0;
    double         duration_ = 0;
    bool           failed_   = false;
    bool           ended_    = false;
    sk_sp<SkImage> frame_;
};

/**
 * @brief One native decoder. All transport commands originate on the UI thread.
 */
class MediaPlayer final {
public:

    /**
     * @brief Prepare a paused source and cap rendered frame dimensions.
     * @param source Asynchronous decoder input.
     * @param edge Longest output side in physical pixels.
     */
    MediaPlayer(MediaSource source, int edge);

    /** @brief Stop playback and release all background reads. */
    ~MediaPlayer();

    /** @brief Read the latest available presentation without waiting for decoding. */
    [[nodiscard]] Playback Poll();

    /** @brief Start or pause playback. */
    void Play(bool enabled);

    /** @brief Seek to a position in seconds. */
    void Seek(double seconds);

private:

    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_MEDIA_H
