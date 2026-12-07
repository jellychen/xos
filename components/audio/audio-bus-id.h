/**
 * @file audio-bus-id.h
 * @brief Defines the mixer-local group identifier used to route voices.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_BUS_ID_H
#define NXR_COMPONENTS_AUDIO_AUDIO_BUS_ID_H

#include <cstddef>

namespace XOS {

/**
 * @brief Identifies a gain group within the mixer that created it.
 */
using AudioBusId = std::size_t;

/**
 * @brief Gain group present in every mixer before any custom buses are created.
 */
inline constexpr AudioBusId kDefaultAudioBus = 0;

}  // namespace XOS

#endif
