/**
 * @file composition-clips.cc
 * @brief Stores edit decisions independently of the renderer and codecs.
 */

#include "composition.h"

namespace XOS::AV {

/**
 * @brief Add one cut or overlay to the edit.
 * @param clip Source trim, optional timeline placement and compositing settings.
 * @return This composition.
 */
Composition& Composition::AddVideo(const VideoClip& clip) {
    video_.push_back(clip);
    return *this;
}

/**
 * @brief Add an audio clip to the mix.
 * @param clip Source, placement, trim and gain.
 * @return This composition.
 */
Composition& Composition::AddAudio(const AudioClip& clip) {
    audio_.push_back(clip);
    return *this;
}

/**
 * @brief Append a whole file with default placement.
 * @param path Local video file.
 * @return This composition.
 */
Composition& Composition::Append(const std::filesystem::path& path) {
    return AddVideo({.path_ = path});
}

}  // namespace XOS::AV
