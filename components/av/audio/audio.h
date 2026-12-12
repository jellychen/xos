/**
 * @file audio.h
 * @brief Exposes the audio component's decoding, mixing, and playback interfaces.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_H
#define NXR_COMPONENTS_AUDIO_AUDIO_H

#include "system-support.h"
#include "../async.h"
#include "audio-context.h"

#if XOS_AV_HAS_ASYNC
#include "audio-buffer.h"
#include "audio-mixer.h"
#include "audio-reader.h"
#include "audio-writer.h"
#endif

#endif
