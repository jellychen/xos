/**
 * @file gif-animation.h
 * @brief Decodes timed GIF frames through the Skia codec registry.
 */

#ifndef NXR_UI_RENDERER_GIF_ANIMATION_H
#define NXR_UI_RENDERER_GIF_ANIMATION_H

#include "include/codec/SkCodec.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"

#include <chrono>
#include <memory>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Stores an encoded GIF and decodes only requested compositions.
 */
class GifAnimation final {
public:

    /**
     * @brief Largest encoded document accepted from either memory or disk.
     */
    static constexpr std::size_t max_encoded_bytes_ = 32 * 1024 * 1024;

    /**
     * @brief Read complete frame metadata from owned GIF data.
     * @param data Immutable encoded bytes retained by the codec.
     * @return Animation or null for invalid input, unsupported codecs or excessive dimensions.
     */
    [[nodiscard]] static std::unique_ptr<GifAnimation> Load(sk_sp<const SkData> data);

    /**
     * @brief Decode and compose a requested frame into an immutable image.
     * @param index Zero-based frame index.
     * @return Shareable image or null on decoding failure.
     */
    [[nodiscard]] sk_sp<SkImage> Decode(int index);

    /**
     * @brief Look up the visible frame in a single play-through.
     * @param milliseconds Position within the animation. The exact end maps to the last frame.
     * @return Zero-based frame index.
     */
    [[nodiscard]] int FrameAt(double milliseconds) const noexcept;

    /**
     * @brief Read the exclusive end time of a frame in one play-through.
     * @param index Valid zero-based frame index.
     * @return Time measured from the beginning of the animation.
     */
    [[nodiscard]] std::chrono::milliseconds FrameEnd(int index) const noexcept;

    /**
     * @brief Query the original logical image dimensions.
     * @return Unscaled GIF size.
     */
    [[nodiscard]] SkSize GetSize() const noexcept;

    /**
     * @brief Query the number of available frames.
     * @return A positive count, including one for a still GIF.
     */
    [[nodiscard]] int GetFrameCount() const noexcept;

    /**
     * @brief Read the repeat count stored in the GIF data.
     * @return Additional passes after the first, or negative for indefinite repetition.
     */
    [[nodiscard]] int GetRepetitionCount() const noexcept;

private:

    /**
     * @brief Decoder owning the encoded bytes and frame dependency metadata.
     */
    std::unique_ptr<SkCodec> codec_;

    /**
     * @brief Frame descriptions for disposal and dependencies.
     */
    std::vector<SkCodec::FrameInfo> frames_;

    /**
     * @brief End times sorted in frame order for constant-time delays and logarithmic seeking.
     */
    std::vector<std::chrono::milliseconds> ends_;

    /**
     * @brief Pixel configuration shared by all composed frames.
     */
    SkImageInfo info_;

    /**
     * @brief Most recent immutable composition eligible to seed later frames.
     */
    SkBitmap prior_;

    /**
     * @brief Frame number of the reusable composition, or negative when empty.
     */
    int prior_index_ = -1;

    /**
     * @brief Additional play-throughs selected by the encoded metadata.
     */
    int source_repetitions_ = 0;
};

}

#endif
