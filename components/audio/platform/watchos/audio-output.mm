/**
 * @file audio-output.mm
 * @brief Supplies PCM to an AVAudioEngine source node on watchOS.
 */

#include "../audio-output.h"
#include "../../audio-format.h"

#import <AVFAudio/AVFAudio.h>
#import <Foundation/Foundation.h>

#include <stdexcept>
#include <string>

namespace XOS::Detail {
namespace {

/**
 * @brief Owns the engine and its source node until the render block stops.
 */
class WatchAudioOutput final : public AudioOutput {
public:

    /**
     * @brief Initialize an output that borrows the shared mixer.
     * @param mixer Mixer that outlives the engine's render block.
     * @param nativeError Controller slot for playback faults.
     */
    WatchAudioOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Stop the engine before releasing the render block and its borrowed mixer.
     */
    ~WatchAudioOutput() override {
        @autoreleasepool {
            [engine_ stop];
            engine_ = nil;
        }
    }

    /**
     * @brief Connect the shared PCM stream to the current watchOS audio route.
     */
    void Start() {
        @autoreleasepool {
            @try {
                engine_ = [[AVAudioEngine alloc] init];
                AVAudioFormat* sourceFormat =
                    [[AVAudioFormat alloc] initWithCommonFormat:AVAudioPCMFormatFloat32
                                                     sampleRate:kAudioSampleRate
                                                       channels:kAudioChannelCount
                                                    interleaved:YES];
                AVAudioFormat* engineFormat =
                    [[AVAudioFormat alloc] initStandardFormatWithSampleRate:kAudioSampleRate
                                                                   channels:kAudioChannelCount];
                if (!engine_ || !sourceFormat || !engineFormat) {
                    throw std::runtime_error("Could not allocate the watchOS audio engine");
                }
                AVAudioSourceNode* source =
                    [[AVAudioSourceNode alloc] initWithFormat:sourceFormat
                                                  renderBlock:^OSStatus(
                                                      BOOL*                 silence,
                                                      const AudioTimeStamp* time,
                                                      AVAudioFrameCount     frames,
                                                      AudioBufferList*      buffers) {
                                                    (void)silence;
                                                    (void)time;
                                                    return RenderFrames(frames, buffers);
                                                  }];
                if (!source) {
                    throw std::runtime_error("Could not allocate the watchOS PCM source");
                }
                [engine_ attachNode:source];
                [engine_ connect:source to:engine_.mainMixerNode format:engineFormat];
                NSError* error = nil;
                if (![engine_ startAndReturnError:&error]) {
                    ReportFailure(static_cast<int>(error.code));
                    const auto* description = error.localizedDescription.UTF8String;
                    throw std::runtime_error(description ? description : "watchOS audio failed");
                }
            } @catch (NSException* exception) {
                const auto* reason = exception.reason.UTF8String;
                throw std::runtime_error(
                    reason ? reason : "watchOS audio engine threw an exception");
            }
        }
    }

private:

    /**
     * @brief Render an interleaved PCM buffer supplied to the source node.
     * @param frames Number of requested frames.
     * @param buffers Device-owned output storage.
     * @return Zero on success, or a parameter error for an invalid buffer.
     */
    OSStatus RenderFrames(AVAudioFrameCount frames, AudioBufferList* buffers) noexcept {
        if (frames == 0) {
            return 0;
        }
        constexpr OSStatus kInvalidBuffer = -50;
        if (!buffers || buffers->mNumberBuffers != 1 || !buffers->mBuffers[0].mData ||
            buffers->mBuffers[0].mDataByteSize / (sizeof(float) * kAudioChannelCount) < frames) {
            ReportFailure(kInvalidBuffer);
            return kInvalidBuffer;
        }
        Mix(std::span(
            static_cast<float*>(buffers->mBuffers[0].mData),
            static_cast<std::size_t>(frames) * kAudioChannelCount));
        ReportSubmission();
        return 0;
    }

    /**
     * @brief Engine that retains the connected source node and its render block.
     */
    AVAudioEngine* engine_{nil};
};

}  // namespace

/**
 * @brief Open watchOS playback using the application's active audio session.
 * @param mixer Mixer that supplies PCM until the engine stops.
 * @param nativeError Controller slot for playback faults.
 * @return Running watchOS output engine.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<WatchAudioOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail
