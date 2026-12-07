/**
 * @file apple.mm
 * @brief ScreenCaptureKit, ReplayKit and AVFoundation capture for Apple targets.
 */

#include "../async-stream.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <TargetConditionals.h>
#if !TARGET_OS_WATCH
#include "../pixels.h"
#endif
#if TARGET_OS_OSX
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <dlfcn.h>
#elif TARGET_OS_IOS || TARGET_OS_TV || TARGET_OS_VISION
#import <ReplayKit/ReplayKit.h>
#endif

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstring>
#include <optional>

namespace XOS::Capture::Detail {
namespace {

using OpenResult = Result<std::unique_ptr<Stream>>;

#if !TARGET_OS_WATCH
std::optional<Error> WaitForStartup(dispatch_semaphore_t signal, const OpenControl& control) {
    using namespace std::chrono_literals;
    for (;;) {
        if (auto error = control.Interruption()) {
            return error;
        }
        const auto delay = std::min(control.deadline_ - Clock::now(),
            std::chrono::duration_cast<Clock::duration>(25ms));
        const auto nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(delay).count();
        if (dispatch_semaphore_wait(signal, dispatch_time(DISPATCH_TIME_NOW, std::max<std::int64_t>(0, nanoseconds))) == 0) {
            return std::nullopt;
        }
    }
}
void PushVideo(const std::shared_ptr<SampleQueue>& queue, CMSampleBufferRef buffer) {
    if (!buffer) {
        return;
    }
    CVPixelBufferRef pixel = CMSampleBufferGetImageBuffer(buffer);
    if (!pixel ||
        CVPixelBufferGetWidth(pixel) > kMaxVideoDimension || CVPixelBufferGetHeight(pixel) > kMaxVideoDimension) {
        return;
    }
    const auto width = static_cast<int>(CVPixelBufferGetWidth(pixel));
    const auto height = static_cast<int>(CVPixelBufferGetHeight(pixel));
    if (!ValidDimensions(width, height)) {
        return;
    }
    VideoFrame frame{width, height, Clock::now(),
        std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    if (CVPixelBufferLockBaseAddress(pixel, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
        return;
    }
    const auto format = CVPixelBufferGetPixelFormatType(pixel);
    bool copied = false;
    if (format == kCVPixelFormatType_32BGRA) {
        const auto stride = CVPixelBufferGetBytesPerRow(pixel);
        const auto* data = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddress(pixel));
        const auto rowSize = static_cast<std::size_t>(width) * 4;
        if (data && stride >= rowSize) {
            for (int y = 0; y < height; ++y) {
                std::memcpy(frame.bgra_.data() + y * rowSize, data + y * stride, rowSize);
            }
            copied = true;
        }
    } else if ((format == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) && CVPixelBufferGetPlaneCount(pixel) == 2) {
        const std::array<const std::uint8_t*, 4> planes = {
            static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pixel, 0)),
            static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pixel, 1))};
        const std::array<int, 4> strides = {static_cast<int>(CVPixelBufferGetBytesPerRowOfPlane(pixel, 0)),
            static_cast<int>(CVPixelBufferGetBytesPerRowOfPlane(pixel, 1))};
        if (planes[0] && planes[1] && strides[0] >= width && strides[1] >= ((width + 1) & ~1)) {
            copied = ConvertPixels(frame, PixelFormat::NV12, planes, strides,
                format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
        }
    }
    CVPixelBufferUnlockBaseAddress(pixel, kCVPixelBufferLock_ReadOnly);
    if (copied) {
        for (std::size_t i = 3; i < frame.bgra_.size(); i += 4) {
            frame.bgra_[i] = 255;
        }
        queue->Push(std::move(frame));
    }
}
#endif

Error AppleError(NSError* error, ErrorCode code, const char* fallback) {
    const auto message = error.localizedDescription.UTF8String;
    return {code, message ? message : fallback};
}

#if !TARGET_OS_WATCH && !TARGET_OS_VISION
void PushAudio(const std::shared_ptr<SampleQueue>& queue, CMSampleBufferRef buffer) {
    const auto* format = CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(buffer));
    if (!format || format->mFormatID != kAudioFormatLinearPCM || format->mSampleRate < 1 ||
        format->mSampleRate > 768000 || format->mChannelsPerFrame < 1 || format->mChannelsPerFrame > 32) {
        return;
    }
    const auto channels = format->mChannelsPerFrame;
    const auto count = CMSampleBufferGetNumSamples(buffer);
    if (count < 1 || count > static_cast<CMItemCount>(format->mSampleRate)) {
        return;
    }
    const bool planar = (format->mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const bool floating = (format->mFormatFlags & kAudioFormatFlagIsFloat) != 0;
    const auto bytes = format->mBitsPerChannel / 8;
    if ((format->mFormatFlags & kAudioFormatFlagIsBigEndian) != 0 ||
        ((floating && bytes != 4) || (!floating && (bytes != 2 && bytes != 4))) ||
        format->mBytesPerFrame != bytes * (planar ? 1 : channels)) {
        queue->Fail({ErrorCode::UNSUPPORTED, "The Apple audio device returned an unsupported PCM format"});
        return;
    }
    const auto listSize = offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer) * channels;
    std::vector<std::uint64_t> storage((listSize + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t));
    auto* buffers = reinterpret_cast<AudioBufferList*>(storage.data());
    CMBlockBufferRef owner = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(buffer, nullptr, buffers, listSize,
            nullptr, nullptr, 0, &owner) != noErr) {
        if (owner) {
            CFRelease(owner);
        }
        return;
    }
    const std::unique_ptr<std::remove_pointer_t<CMBlockBufferRef>, decltype(&CFRelease)> retained(owner, CFRelease);
    if (buffers->mNumberBuffers != (planar ? channels : 1)) {
        return;
    }
    AudioBlock result{static_cast<int>(format->mSampleRate), static_cast<int>(channels), Clock::now(),
        std::vector<float>(static_cast<std::size_t>(count) * channels)};
    for (unsigned int c = 0; c < channels; ++c) {
        const auto& plane = buffers->mBuffers[planar ? c : 0];
        const auto* data = static_cast<const std::uint8_t*>(plane.mData);
        if (!data || plane.mDataByteSize < count * format->mBytesPerFrame) {
            return;
        }
        for (CMItemCount i = 0; i < count; ++i) {
            const auto* sample = data + i * format->mBytesPerFrame + (planar ? 0 : c * bytes);
            float value = 0;
            if (floating) {
                std::memcpy(&value, sample, sizeof(value));
            } else if (bytes == 2) {
                std::int16_t raw;
                std::memcpy(&raw, sample, sizeof(raw));
                value = raw / 32768.0f;
            } else {
                std::int32_t raw;
                std::memcpy(&raw, sample, sizeof(raw));
                value = raw / 2147483648.0f;
            }
            result.samples_[i * channels + c] = std::clamp(value, -1.0f, 1.0f);
        }
    }
    queue->Push(std::move(result));
}
#endif

}  // namespace
}  // namespace XOS::Capture::Detail

using namespace XOS::Capture;
using namespace XOS::Capture::Detail;

#if !TARGET_OS_WATCH
API_AVAILABLE(tvos(17.0), visionos(2.1))
@interface NXRCaptureDeviceOutput : NSObject<AVCaptureVideoDataOutputSampleBufferDelegate
#if !TARGET_OS_VISION
    , AVCaptureAudioDataOutputSampleBufferDelegate
#endif
    > {
@public
    std::shared_ptr<SampleQueue> queue_;
    bool audio_;
}
@end

@implementation NXRCaptureDeviceOutput
- (void)captureOutput:(AVCaptureOutput*)output
    didOutputSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection*)connection {
#if !TARGET_OS_VISION
    if (audio_) {
        PushAudio(queue_, buffer);
        return;
    }
#endif
    PushVideo(queue_, buffer);
}
@end
#endif

#if TARGET_OS_OSX
API_AVAILABLE(macos(12.3))
@interface NXRCaptureScreenOutput : NSObject<SCStreamOutput, SCStreamDelegate> {
@public
    std::shared_ptr<SampleQueue> queue_;
}
@end

@implementation NXRCaptureScreenOutput
- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)buffer
    ofType:(SCStreamOutputType)type {
    if (type != SCStreamOutputTypeScreen) {
        return;
    }
    const auto attachments = CMSampleBufferGetSampleAttachmentsArray(buffer, false);
    if (attachments && CFArrayGetCount(attachments) > 0) {
        NSDictionary* metadata = (__bridge NSDictionary*)CFArrayGetValueAtIndex(attachments, 0);
        NSNumber* status = metadata[SCStreamFrameInfoStatus];
        if (status && status.integerValue != SCFrameStatusComplete && status.integerValue != SCFrameStatusStarted) {
            return;
        }
    }
    PushVideo(queue_, buffer);
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    queue_->Fail(AppleError(error, ErrorCode::UNAVAILABLE, "Screen capture ended"));
}
@end
#endif

namespace XOS::Capture::Detail {
namespace {

#if !TARGET_OS_WATCH
API_AVAILABLE(tvos(17.0), visionos(2.1))
OpenResult OpenDevice(const Options& options) {
    const bool audio = options.source_ == Source::MICROPHONE;
    const auto media = audio ? AVMediaTypeAudio : AVMediaTypeVideo;
    AVCaptureDevice* device = nullptr;
    if (options.id_.empty()) {
        device = [AVCaptureDevice defaultDeviceWithMediaType:media];
    } else {
        NSString* identifier = [NSString stringWithUTF8String:options.id_.c_str()];
        device = identifier ? [AVCaptureDevice deviceWithUniqueID:identifier] : nil;
        if (![device hasMediaType:media]) {
            device = nil;
        }
    }
    if (!device) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "No matching Apple input device"});
    }
    // The host owns the usage descriptions and explicitly requests permission from its UI.
    if ([AVCaptureDevice authorizationStatusForMediaType:media] != AVAuthorizationStatusAuthorized) {
        return OpenResult::Failure({ErrorCode::PERMISSION_DENIED, "Request camera or microphone access in the host first"});
    }
    NSError* error = nil;
    AVCaptureDeviceInput* input = [[AVCaptureDeviceInput alloc] initWithDevice:device error:&error];
    if (!input) {
        return OpenResult::Failure(AppleError(error, ErrorCode::UNAVAILABLE, "Could not open Apple input device"));
    }
    auto queue = std::make_shared<SampleQueue>(audio ? 32 : 1);
    NXRCaptureDeviceOutput* delegate = [NXRCaptureDeviceOutput new];
    delegate->queue_ = queue;
    delegate->audio_ = audio;
    dispatch_queue_t callbacks = dispatch_queue_create("nxr.capture.device", DISPATCH_QUEUE_SERIAL);
    AVCaptureSession* session = [AVCaptureSession new];
    AVCaptureOutput* output = nil;
#if !TARGET_OS_VISION
    if (audio) {
        AVCaptureAudioDataOutput* microphone = [AVCaptureAudioDataOutput new];
        [microphone setSampleBufferDelegate:delegate queue:callbacks];
        output = microphone;
    } else
#endif
    {
        AVCaptureVideoDataOutput* camera = [AVCaptureVideoDataOutput new];
        camera.videoSettings = @{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA)};
        camera.alwaysDiscardsLateVideoFrames = YES;
        [camera setSampleBufferDelegate:delegate queue:callbacks];
        output = camera;
    }
    if (![session canAddInput:input] || ![session canAddOutput:output]) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The input cannot be attached to an Apple capture session"});
    }
    [session addInput:input];
    [session addOutput:output];
    id observer = [[NSNotificationCenter defaultCenter] addObserverForName:AVCaptureSessionRuntimeErrorNotification
        object:session queue:nil usingBlock:^(NSNotification* event) {
            queue->Fail(AppleError(event.userInfo[AVCaptureSessionErrorKey], ErrorCode::UNAVAILABLE, "Apple capture device stopped"));
        }];
    [session startRunning];
    if (!session.running) {
        [[NSNotificationCenter defaultCenter] removeObserver:observer];
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The Apple device did not start capturing"});
    }
    return OpenResult::Success(std::make_unique<AsyncStream>(queue, [session, observer, delegate, callbacks] {
        @autoreleasepool {
            [[NSNotificationCenter defaultCenter] removeObserver:observer];
            [session stopRunning];
            dispatch_sync(callbacks, ^{ (void)delegate; });
        }
    }));
}
#endif

#if TARGET_OS_WATCH || TARGET_OS_VISION
OpenResult OpenAudioEngine(const Options& options) {
    if (!options.id_.empty()) {
        return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "The audio engine uses the host's active input route"});
    }
    AVAudioSession* audio = AVAudioSession.sharedInstance;
    bool authorized = false;
    if (@available(watchOS 10.0, visionOS 1.0, *)) {
        authorized = AVAudioApplication.sharedInstance.recordPermission == AVAudioApplicationRecordPermissionGranted;
    }
#if TARGET_OS_WATCH
    else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        authorized = audio.recordPermission == AVAudioSessionRecordPermissionGranted;
#pragma clang diagnostic pop
    }
#endif
    if (!authorized) {
        return OpenResult::Failure({ErrorCode::PERMISSION_DENIED, "Request microphone access in the host first"});
    }
    if (!audio.inputAvailable) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The host has no active microphone route"});
    }
    AVAudioEngine* engine = [AVAudioEngine new];
    AVAudioInputNode* input = engine.inputNode;
    AVAudioFormat* format = [input outputFormatForBus:0];
    if (format.sampleRate <= 0 || format.channelCount == 0 || format.channelCount > 32 ||
        format.commonFormat != AVAudioPCMFormatFloat32) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Activate a recording audio session in the host first"});
    }
    auto queue = std::make_shared<SampleQueue>(32);
    [input installTapOnBus:0 bufferSize:1024 format:format block:^(AVAudioPCMBuffer* pcm, AVAudioTime*) {
        const auto channels = pcm.format.channelCount;
        const auto count = pcm.frameLength;
        if (!pcm.floatChannelData || !count || count > 48000 || !channels || channels > 32) {
            return;
        }
        AudioBlock block{static_cast<int>(pcm.format.sampleRate), static_cast<int>(channels), Clock::now(),
            std::vector<float>(static_cast<std::size_t>(count) * channels)};
        for (AVAudioChannelCount channel = 0; channel < channels; ++channel) {
            const auto* samples = pcm.floatChannelData[channel];
            for (AVAudioFrameCount i = 0; i < count; ++i) {
                block.samples_[i * channels + channel] = std::clamp(samples[i * pcm.stride], -1.0f, 1.0f);
            }
        }
        queue->Push(std::move(block));
    }];
    NSError* error = nil;
    if (![engine startAndReturnError:&error]) {
        [input removeTapOnBus:0];
        return OpenResult::Failure(AppleError(error, ErrorCode::UNAVAILABLE, "Could not start the microphone engine"));
    }
    return OpenResult::Success(std::make_unique<AsyncStream>(queue, [engine, input] {
        [engine stop];
        [input removeTapOnBus:0];
    }));
}
#endif

#if TARGET_OS_OSX
Result<std::uint32_t> MacDisplayId(const Options& options) {
    std::uint32_t nativeId = 0;
    const auto* last = options.id_.data() + options.id_.size();
    if (!options.id_.empty()) {
        const auto parsed = std::from_chars(options.id_.data(), last, nativeId);
        if (parsed.ec != std::errc{} || parsed.ptr != last || !nativeId) {
            return Result<std::uint32_t>::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a decimal CGWindowID or CGDirectDisplayID"});
        }
    } else if (options.source_ == Source::WINDOW) {
        return Result<std::uint32_t>::Failure({ErrorCode::INVALID_ARGUMENT, "Window capture requires a CGWindowID"});
    } else {
        nativeId = CGMainDisplayID();
    }
    return Result<std::uint32_t>::Success(nativeId);
}

class QuartzStream final : public Stream {
public:
    // These symbols are used on systems preceding ScreenCaptureKit.
    using DisplayImage = CGImageRef(*)(CGDirectDisplayID);
    using WindowImage = CGImageRef(*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption);

    QuartzStream(std::uint32_t id, int rate, DisplayImage display, WindowImage window)
        : id_(id), display_(display), window_(window),
          interval_(std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(1)) / rate) {}

    Result<Sample> Read(Clock::time_point deadline) override {
        if (!WaitForFrame(next_, deadline)) {
            return Result<Sample>::Failure({ErrorCode::TIMEOUT, "No macOS frame is due before the deadline"});
        }
        const std::unique_ptr<std::remove_pointer_t<CGImageRef>, decltype(&CGImageRelease)> image(
            window_ ? window_(CGRectNull, kCGWindowListOptionIncludingWindow, id_, kCGWindowImageBoundsIgnoreFraming)
                    : display_(id_), CGImageRelease);
        if (!image || CGImageGetWidth(image.get()) > kMaxVideoDimension || CGImageGetHeight(image.get()) > kMaxVideoDimension ||
            !ValidDimensions(static_cast<int>(CGImageGetWidth(image.get())), static_cast<int>(CGImageGetHeight(image.get())))) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "Could not read the requested macOS display or window"});
        }
        const auto width = static_cast<int>(CGImageGetWidth(image.get()));
        const auto height = static_cast<int>(CGImageGetHeight(image.get()));
        VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        const std::unique_ptr<std::remove_pointer_t<CGColorSpaceRef>, decltype(&CGColorSpaceRelease)> color(
            CGColorSpaceCreateDeviceRGB(), CGColorSpaceRelease);
        const std::unique_ptr<std::remove_pointer_t<CGContextRef>, decltype(&CGContextRelease)> drawing(
            CGBitmapContextCreate(frame.bgra_.data(), width, height, 8, width * 4, color.get(),
                kCGBitmapByteOrder32Little | static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipFirst)), CGContextRelease);
        if (!drawing) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not allocate the macOS screenshot context"});
        }
        CGContextDrawImage(drawing.get(), CGRectMake(0, 0, width, height), image.get());
        for (std::size_t i = 3; i < frame.bgra_.size(); i += 4) {
            frame.bgra_[i] = 255;
        }
        next_ = frame.timestamp_ + interval_;
        return Result<Sample>::Success(std::move(frame));
    }

private:
    std::uint32_t id_;
    DisplayImage display_;
    WindowImage window_;
    Clock::duration interval_;
    Clock::time_point next_ = Clock::time_point::min();
};

OpenResult OpenQuartz(const Options& options, std::uint32_t id) {
    QuartzStream::DisplayImage display = nullptr;
    QuartzStream::WindowImage window = nullptr;
    if (options.source_ == Source::WINDOW) {
        window = reinterpret_cast<QuartzStream::WindowImage>(dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"));
    } else {
        display = reinterpret_cast<QuartzStream::DisplayImage>(dlsym(RTLD_DEFAULT, "CGDisplayCreateImage"));
    }
    if (!window && !display) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "Quartz screen capture is unavailable"});
    }
    return OpenResult::Success(std::make_unique<QuartzStream>(id, options.frames_per_second_, display, window));
}

API_AVAILABLE(macos(12.3))
OpenResult OpenMacScreen(const Options& options, std::uint32_t nativeId, const OpenControl& control) {
    if (!CGPreflightScreenCaptureAccess()) {
        return OpenResult::Failure({ErrorCode::PERMISSION_DENIED, "Grant macOS Screen Recording access to the host"});
    }
    __block SCShareableContent* content = nil;
    __block NSError* discoveryError = nil;
    dispatch_semaphore_t discovered = dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent* value, NSError* error) {
        content = value;
        discoveryError = error;
        dispatch_semaphore_signal(discovered);
    }];
    const OpenControl discovery{std::min(control.deadline_, Clock::now() + std::chrono::seconds{10}), control.cancel_};
    if (auto error = WaitForStartup(discovered, discovery)) {
        return OpenResult::Failure(std::move(*error));
    }
    if (discoveryError) {
        return OpenResult::Failure(AppleError(discoveryError, ErrorCode::UNAVAILABLE, "Could not list capture targets"));
    }

    SCContentFilter* filter = nil;
    CGSize size = {};
    if (options.source_ == Source::WINDOW) {
        for (SCWindow* window in content.windows) {
            if (window.windowID == nativeId) {
                filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:window];
                size = window.frame.size;
                if (@available(macOS 14.0, *)) {
                    size.width *= filter.pointPixelScale;
                    size.height *= filter.pointPixelScale;
                } else {
                    for (SCDisplay* display in content.displays) {
                        if (CGRectContainsPoint(display.frame,
                                CGPointMake(CGRectGetMidX(window.frame), CGRectGetMidY(window.frame))) &&
                                display.frame.size.width > 0) {
                            const auto ratio = static_cast<double>(CGDisplayPixelsWide(display.displayID)) / display.frame.size.width;
                            size.width *= ratio;
                            size.height *= ratio;
                            break;
                        }
                    }
                }
                break;
            }
        }
    } else {
        for (SCDisplay* display in content.displays) {
            if (display.displayID == nativeId) {
                filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
                size = CGSizeMake(CGDisplayPixelsWide(nativeId), CGDisplayPixelsHigh(nativeId));
                break;
            }
        }
    }
    if (!filter || size.width < 1 || size.height < 1 || size.width > kMaxVideoDimension ||
        size.height > kMaxVideoDimension || !ValidDimensions(static_cast<int>(size.width), static_cast<int>(size.height))) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The macOS display or window is unavailable"});
    }
    SCStreamConfiguration* configuration = [SCStreamConfiguration new];
    configuration.width = static_cast<size_t>(size.width);
    configuration.height = static_cast<size_t>(size.height);
    configuration.pixelFormat = kCVPixelFormatType_32BGRA;
    configuration.minimumFrameInterval = CMTimeMake(1, options.frames_per_second_);
    configuration.queueDepth = 3;
    auto queue = std::make_shared<SampleQueue>();
    NXRCaptureScreenOutput* delegate = [NXRCaptureScreenOutput new];
    delegate->queue_ = queue;
    SCStream* stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:delegate];
    NSError* error = nil;
    if (![stream addStreamOutput:delegate type:SCStreamOutputTypeScreen
        sampleHandlerQueue:dispatch_queue_create("nxr.capture.screen", DISPATCH_QUEUE_SERIAL) error:&error]) {
        return OpenResult::Failure(AppleError(error, ErrorCode::IO_ERROR, "Could not configure ScreenCaptureKit"));
    }
    __block NSError* startError = nil;
    dispatch_semaphore_t started = dispatch_semaphore_create(0);
    auto phase = std::make_shared<std::atomic_int>(0);
    [stream startCaptureWithCompletionHandler:^(NSError* result) {
        startError = result;
        int pending = 0;
        if (!phase->compare_exchange_strong(pending, result ? 2 : 1) && !result) {
            [stream stopCaptureWithCompletionHandler:^(NSError*) { (void)delegate; }];
        }
        dispatch_semaphore_signal(started);
    }];
    const OpenControl startup{std::min(control.deadline_, Clock::now() + std::chrono::seconds{10}), control.cancel_};
    if (auto interruption = WaitForStartup(started, startup)) {
        if (phase->exchange(3) == 1) {
            [stream stopCaptureWithCompletionHandler:^(NSError*) { (void)delegate; }];
        }
        return OpenResult::Failure(std::move(*interruption));
    }
    if (startError) {
        return OpenResult::Failure(AppleError(startError, ErrorCode::UNAVAILABLE, "Could not start ScreenCaptureKit"));
    }
    return OpenResult::Success(std::make_unique<AsyncStream>(queue, [stream, delegate] {
        @autoreleasepool {
            dispatch_semaphore_t stopped = dispatch_semaphore_create(0);
            [stream stopCaptureWithCompletionHandler:^(NSError*) {
                (void)delegate;
                dispatch_semaphore_signal(stopped);
            }];
            dispatch_semaphore_wait(stopped, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
        }
    }));
}
#endif

#if TARGET_OS_IOS || TARGET_OS_TV || TARGET_OS_VISION
API_AVAILABLE(ios(11.0), tvos(11.0))
OpenResult OpenReplay(const Options& options, const OpenControl& control) {
    if (!options.id_.empty()) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "ReplayKit captures the foreground host app with an empty window ID"});
    }
    // ReplayKit exposes one shared recorder. Hold its lease through a pending consent or stop.
    static std::atomic_bool busy{false};
    if (busy.exchange(true)) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "A ReplayKit capture is already starting or running"});
    }
    auto lease = std::shared_ptr<void>(&busy, [](void* state) {
        static_cast<std::atomic_bool*>(state)->store(false);
    });
    auto queue = std::make_shared<SampleQueue>();
    dispatch_semaphore_t started = dispatch_semaphore_create(0);
    __block std::optional<Error> failure;
    // A timeout can race a user granting permission. Stop a session that started after timeout.
    auto phase = std::make_shared<std::atomic_int>(0);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (phase->load() == 3) {
            return;
        }
        RPScreenRecorder* recorder = RPScreenRecorder.sharedRecorder;
        if (!recorder.available || recorder.recording) {
            failure.emplace(!recorder.available ? ErrorCode::UNSUPPORTED : ErrorCode::UNAVAILABLE,
                "ReplayKit is unavailable or already recording");
            dispatch_semaphore_signal(started);
            return;
        }
#if !TARGET_OS_TV
        recorder.microphoneEnabled = NO;
#endif
        [recorder startCaptureWithHandler:^(CMSampleBufferRef buffer, RPSampleBufferType type, NSError* error) {
            if (error) {
                queue->Fail(AppleError(error, ErrorCode::UNAVAILABLE, "ReplayKit capture ended"));
            } else if (type == RPSampleBufferTypeVideo) {
                PushVideo(queue, buffer);
            }
        } completionHandler:^(NSError* error) {
            if (error) {
                const auto code = error.code == RPRecordingErrorUserDeclined ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE;
                failure.emplace(AppleError(error, code, "Could not start ReplayKit"));
            }
            int starting = 0;
            if (!phase->compare_exchange_strong(starting, error ? 2 : 1) && !error) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    [recorder stopCaptureWithHandler:^(NSError*) { (void)lease; }];
                });
            }
            dispatch_semaphore_signal(started);
        }];
    });
    if (auto interruption = WaitForStartup(started, control)) {
        if (phase->exchange(3) == 1) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [RPScreenRecorder.sharedRecorder stopCaptureWithHandler:^(NSError*) { (void)lease; }];
            });
        }
        return OpenResult::Failure(std::move(*interruption));
    }
    if (failure) {
        return OpenResult::Failure(*failure);
    }
    return OpenResult::Success(std::make_unique<AsyncStream>(queue, [lease] {
        dispatch_semaphore_t stopped = dispatch_semaphore_create(0);
        dispatch_async(dispatch_get_main_queue(), ^{
            [RPScreenRecorder.sharedRecorder stopCaptureWithHandler:^(NSError*) {
                (void)lease;
                dispatch_semaphore_signal(stopped);
            }];
        });
        dispatch_semaphore_wait(stopped, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
    }));
}
#endif

}  // namespace

Result<std::unique_ptr<Stream>> OpenPlatform(const Options& options, [[maybe_unused]] const OpenControl& control) {
    @autoreleasepool {
        if (NSThread.isMainThread) {
            return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Open Apple capture on a worker thread"});
        }
        if (options.source_ == Source::CAMERA || options.source_ == Source::MICROPHONE) {
#if TARGET_OS_WATCH || TARGET_OS_VISION
            if (options.source_ == Source::MICROPHONE) {
                return OpenAudioEngine(options);
            }
#endif
#if !TARGET_OS_WATCH
            if (@available(tvOS 17.0, visionOS 2.1, *)) {
                return OpenDevice(options);
            }
#endif
        } else {
#if TARGET_OS_OSX
            auto id = MacDisplayId(options);
            if (!id) {
                return OpenResult::Failure(std::move(id).GetError());
            }
            if (@available(macOS 12.3, *)) {
                return OpenMacScreen(options, id.GetValue(), control);
            }
            if (@available(macOS 10.15, *)) {
                if (!CGPreflightScreenCaptureAccess()) {
                    return OpenResult::Failure({ErrorCode::PERMISSION_DENIED, "Grant macOS Screen Recording access to the host"});
                }
            }
            return OpenQuartz(options, id.GetValue());
#elif TARGET_OS_IOS || TARGET_OS_TV || TARGET_OS_VISION
            if (@available(iOS 11.0, tvOS 11.0, *)) {
                return OpenReplay(options, control);
            }
#endif
        }
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "The Apple target or OS version does not support this source"});
    }
}

}  // namespace XOS::Capture::Detail
