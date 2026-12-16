/**
 * @file media.mm
 * @brief Serve local Strata ranges to AVFoundation and composite video in the UI surface.
 */

#include "../media.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <include/core/SkBitmap.h>
#include <algorithm>
#include <atomic>
#include <cmath>

using XOS::PocketFolder::Platform::MediaSource;

/**
 * @brief AVFoundation requests run on a private serial queue, never on AppKit.
 */
@interface PocketMediaLoader : NSObject <AVAssetResourceLoaderDelegate> {
@public
    MediaSource       source_;
    std::atomic<bool> closed_;
    NSString*         type_;
}
@end

@implementation PocketMediaLoader

/**
 * @brief Cap every read so that a seek, cancellation or workspace close can interrupt it.
 */
- (BOOL)resourceLoader:(AVAssetResourceLoader*)loader
    shouldWaitForLoadingOfRequestedResource:(AVAssetResourceLoadingRequest*)request {
    auto info = request.contentInformationRequest;
    if (info) {
        info.contentType              = type_;
        info.contentLength            = source_.size_;
        info.byteRangeAccessSupported = YES;
    }
    auto data = request.dataRequest;
    if (data) {
        auto       offset = data.currentOffset;
        const auto start  = data.requestedOffset;
        if (start < 0 || offset < start || offset > source_.size_ || data.requestedLength < 0) {
            [request finishLoadingWithError:[NSError errorWithDomain:NSURLErrorDomain
                                                                code:NSURLErrorBadServerResponse
                                                            userInfo:nil]];
            return YES;
        }
        const auto end =
            data.requestsAllDataToEndOfResource
                ? source_.size_
                : start + std::min<std::int64_t>(source_.size_ - start, data.requestedLength);
        while (offset < end && !request.cancelled) {
            @autoreleasepool {
                const auto count =
                    static_cast<std::size_t>(std::min<std::int64_t>(end - offset, 256 * 1024));
                NSMutableData* chunk = [NSMutableData dataWithLength:count];
                if (closed_.load() || !chunk ||
                    !source_.read_(
                        offset, {static_cast<unsigned char*>(chunk.mutableBytes), count})) {
                    [request
                        finishLoadingWithError:[NSError errorWithDomain:NSURLErrorDomain
                                                                   code:NSURLErrorCannotOpenFile
                                                               userInfo:nil]];
                    return YES;
                }
                [data respondWithData:chunk];
                offset += count;
            }
        }
    }
    if (!request.cancelled) {
        [request finishLoading];
    }
    return YES;
}

@end

namespace XOS::PocketFolder::Platform {

/** @brief Retain the loader until all pending requests have been cancelled. */
struct MediaPlayer::State {
    PocketMediaLoader*       loader_ = nil;
    AVPlayer*                player_ = nil;
    AVPlayerItemVideoOutput* output_ = nil;
    int                      edge_   = 0;

    /** @brief Convert just the current frame, bounding the raster before uploading to Skia. */
    sk_sp<SkImage> Frame(CMTime time) {
        if (![output_ hasNewPixelBufferForItemTime:time]) {
            return {};
        }
        CVPixelBufferRef buffer = [output_ copyPixelBufferForItemTime:time
                                                   itemTimeForDisplay:nullptr];
        if (!buffer) {
            return {};
        }
        CIImage* image = [CIImage imageWithCVPixelBuffer:buffer];
        CVPixelBufferRelease(buffer);
        const auto bounds  = image.extent;
        const auto longest = std::max(bounds.size.width, bounds.size.height);
        if (longest < 1 || longest > 16384) {
            return {};
        }
        const auto scale  = std::min(1.0, edge_ / longest);
        const int  width  = std::max(1, static_cast<int>(std::round(bounds.size.width * scale)));
        const int  height = std::max(1, static_cast<int>(std::round(bounds.size.height * scale)));
        SkBitmap   pixels;
        if (!pixels.tryAllocPixels(
                SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kOpaque_SkAlphaType))) {
            return {};
        }
        static CIContext* context = [CIContext contextWithOptions:@{
            kCIContextCacheIntermediates : @NO
        }];
        image = [image imageByApplyingTransform:CGAffineTransformMakeScale(scale, scale)];
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        [context render:image
               toBitmap:pixels.getPixels()
               rowBytes:pixels.rowBytes()
                 bounds:CGRectMake(0, 0, width, height)
                 format:kCIFormatBGRA8
             colorSpace:space];
        CGColorSpaceRelease(space);
        pixels.setImmutable();
        return pixels.asImage();
    }
};

MediaPlayer::MediaPlayer(MediaSource source, int edge) : state_(std::make_unique<State>()) {
    if (source.size_ <= 0 || !source.read_) {
        return;
    }
    auto&   state = *state_;
    auto    ext   = [NSString stringWithUTF8String:source.extension_.c_str()].lowercaseString;
    UTType* type  = [UTType typeWithFilenameExtension:ext];
    if (!type || (![type conformsToType:UTTypeAudio] && ![type conformsToType:UTTypeMovie])) {
        return;
    }
    state.loader_          = [PocketMediaLoader new];
    state.loader_->source_ = std::move(source);
    state.loader_->type_   = type.identifier;
    state.edge_            = edge;
    auto url = [NSURL URLWithString:[@"pocket-media://local/preview." stringByAppendingString:ext]];
    auto asset = [AVURLAsset URLAssetWithURL:url
                                     options:@{
                                         AVURLAssetPreferPreciseDurationAndTimingKey : @NO
                                     }];
    auto queue = dispatch_queue_create("com.xos.pocketfolder.media", DISPATCH_QUEUE_SERIAL);
    [asset.resourceLoader setDelegate:state.loader_ queue:queue];
    auto item = [AVPlayerItem playerItemWithAsset:asset];
    if ([type conformsToType:UTTypeMovie]) {
        state.output_ = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:@{
            (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)
        }];
        [item addOutput:state.output_];
    }
    state.player_                                         = [AVPlayer playerWithPlayerItem:item];
    state.player_.preventsDisplaySleepDuringVideoPlayback = NO;
}

MediaPlayer::~MediaPlayer() {
    if (state_->loader_) {
        state_->loader_->closed_.store(true);
    }
    [state_->player_ pause];
    [state_->player_.currentItem cancelPendingSeeks];
    [state_->player_ replaceCurrentItemWithPlayerItem:nil];
}

Playback MediaPlayer::Poll() {
    Playback result;
    auto     player = state_->player_;
    auto     item   = player.currentItem;
    result.failed_ =
        !item || item.status == AVPlayerItemStatusFailed || player.status == AVPlayerStatusFailed;
    if (!result.failed_ && item.status == AVPlayerItemStatusReadyToPlay) {
        const auto   time     = item.currentTime;
        const double duration = CMTimeGetSeconds(item.duration);
        const double current  = CMTimeGetSeconds(time);
        if (std::isfinite(duration) && duration > 0 && std::isfinite(current)) {
            result.duration_ = duration;
            result.position_ = std::clamp(current, 0.0, duration);
            result.ended_    = player.rate == 0 && current >= duration - 0.001;
            result.frame_    = state_->Frame(time);
        }
    }
    return result;
}

void MediaPlayer::Play(bool enabled) {
    if (enabled) {
        [state_->player_ play];
    } else {
        [state_->player_ pause];
    }
}

void MediaPlayer::Seek(double seconds) {
    [state_->player_ seekToTime:CMTimeMakeWithSeconds(seconds, 600)
                toleranceBefore:kCMTimeZero
                 toleranceAfter:kCMTimeZero];
}

}  // namespace XOS::PocketFolder::Platform
