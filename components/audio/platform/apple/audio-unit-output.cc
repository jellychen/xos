/**
 * @file audio-unit-output.cc
 * @brief Implements the Apple Audio Unit data callback and lifecycle.
 */

#include "audio-unit-output.h"
#include "../../audio-format.h"

#include <stdexcept>
#include <string>

namespace XOS::Detail {

/**
 * @brief Construct a device owner with no native output open.
 * @param mixer Mixer that supplies stereo samples.
 * @param nativeError Controller slot for runtime device failures.
 */
AudioUnitOutput::AudioUnitOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
    : AudioOutput(mixer, nativeError) {
}

/**
 * @brief Stop requesting samples before the Audio Unit owner is destroyed.
 */
AudioUnitOutput::~AudioUnitOutput() {
    if (unit_) {
        AudioOutputUnitStop(unit_);
        AudioUnitUninitialize(unit_);
        AudioComponentInstanceDispose(unit_);
    }
}

/**
 * @brief Configure one interleaved stereo input bus and start the native output.
 * @param subtype DefaultOutput on macOS or RemoteIO on iOS.
 */
void AudioUnitOutput::Start(OSType subtype) {
    // Find the system's output unit without embedding an OS-specific choice in the mixer.
    const AudioComponentDescription description{
        kAudioUnitType_Output, subtype, kAudioUnitManufacturer_Apple, 0, 0};
    const auto component = AudioComponentFindNext(nullptr, &description);
    if (!component) {
        throw std::runtime_error("Apple audio output unit was not found");
    }
    CheckOutputStatus(AudioComponentInstanceNew(component, &unit_));

    // Describe the input into the device bus. The unit handles native device rate conversion.
    AudioStreamBasicDescription format{};
    format.mSampleRate       = kAudioSampleRate;
    format.mFormatID         = kAudioFormatLinearPCM;
    format.mFormatFlags      = kAudioFormatFlagsNativeFloatPacked;
    format.mBytesPerPacket   = kAudioChannelCount * sizeof(float);
    format.mFramesPerPacket  = 1;
    format.mBytesPerFrame    = format.mBytesPerPacket;
    format.mChannelsPerFrame = kAudioChannelCount;
    format.mBitsPerChannel   = 8 * sizeof(float);
    CheckOutputStatus(AudioUnitSetProperty(
        unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format)));

    // Install the callback before starting the device so the first request can fill its buffer.
    const AURenderCallbackStruct callback{RenderCallback, this};
    CheckOutputStatus(AudioUnitSetProperty(
        unit_,
        kAudioUnitProperty_SetRenderCallback,
        kAudioUnitScope_Input,
        0,
        &callback,
        sizeof(callback)));
    CheckOutputStatus(AudioUnitInitialize(unit_));
    CheckOutputStatus(AudioOutputUnitStart(unit_));
}

/**
 * @brief Record and propagate a failed Audio Unit operation.
 * @param status Returned Apple status.
 * @throws std::runtime_error If the Audio Unit call returned an error.
 */
void AudioUnitOutput::CheckOutputStatus(OSStatus status) {
    if (status != noErr) {
        ReportFailure(status);
        throw std::runtime_error("Apple audio output failed with status " + std::to_string(status));
    }
}

/**
 * @brief Fill the stereo buffer requested by the native render thread.
 * @param state Borrowed output owner.
 * @param flags Audio Unit render flags.
 * @param time Timestamp of the render request.
 * @param bus Native bus index.
 * @param frames Requested frame count.
 * @param buffers Writable device buffer list.
 * @return noErr or a parameter error if the interleaved buffer is inconsistent.
 */
OSStatus AudioUnitOutput::RenderCallback(
    void*                       state,
    AudioUnitRenderActionFlags* flags,
    const AudioTimeStamp*       time,
    UInt32                      bus,
    UInt32                      frames,
    AudioBufferList*            buffers) noexcept {
    (void)flags;
    (void)time;
    (void)bus;

    if (frames == 0) {
        return noErr;
    }
    // The configured format uses one interleaved buffer for both channels.
    auto& output = *static_cast<AudioUnitOutput*>(state);
    if (!buffers || buffers->mNumberBuffers != 1 || !buffers->mBuffers[0].mData ||
        buffers->mBuffers[0].mDataByteSize / (sizeof(float) * kAudioChannelCount) < frames) {
        output.ReportFailure(kAudio_ParamError);
        return kAudio_ParamError;
    }
    output.Mix(
        std::span(
            static_cast<float*>(buffers->mBuffers[0].mData),
            static_cast<std::size_t>(frames) * kAudioChannelCount));
    output.ReportSubmission();
    return noErr;
}

}  // namespace XOS::Detail
