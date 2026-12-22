/**
 * @file ios/main.mm
 * @brief Exercise a host-owned UIKit Metal layer from a foreground window scene.
 */

#include "../../samba/playback.h"

#include "../surface-smoke.h"
#include "../../../../components/nerion/platform/apple/surface.h"

#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>
#import <UIKit/UIKit.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {

/**
 * @brief Stages advanced only after the corresponding native present has succeeded.
 */
enum class Phase {
    FIRST,
    UPDATED,
    RESIZED,
    REATTACHED,
    SAMBA,
    FINISHED
};

}  // namespace

/**
 * @brief Own the UIKit window and renderer on the scene's UI thread.
 */
@interface NXRSurfaceSmokeDelegate : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate> {
    /**
     * @brief Scene state and display-link scheduling.
     */
    Phase          phase_;
    bool           attached_;
    NSTimeInterval deadline_;
    CADisplayLink* display_link_;

    /**
     * @brief The host replaces its UIView and its presentation layer within the same UIWindow.
     */
    UIWindow*     window_;
    UIView*       host_;
    CAMetalLayer* layer_;
    UILabel*      status_;

    /**
     * @brief Keep one compositor and all retained scene content through both layer generations.
     */
    std::unique_ptr<XOS::Nerion::Benchmark::SurfaceSmoke> smoke_;

    /**
     * @brief Optional bundled glTF fixture and the next display-paced pose.
     */
    std::unique_ptr<XOS::Nerion::Benchmark::SambaPlayback> samba_;
    unsigned samba_frame_;
}
@end

@implementation NXRSurfaceSmokeDelegate

/**
 * @brief Bind the test host to a UIKit window scene.
 * @param application Application requesting the configuration.
 * @param session Scene session whose role determines the returned configuration.
 * @param options Launch options provided by UIKit.
 * @return One scene configuration carrying this delegate class.
 */
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)session
                                   options:(UISceneConnectionOptions*)options {
    static_cast<void>(application);
    static_cast<void>(options);
    auto* configuration = [[UISceneConfiguration alloc] initWithName:nil sessionRole:session.role];
    configuration.delegateClass = NXRSurfaceSmokeDelegate.class;
    return configuration;
}

/**
 * @brief Build an ordinary UIKit window and display the fixture's progress.
 * @param scene Window scene receiving the content.
 * @param session Connected UIKit session.
 * @param options Startup information supplied by UIKit.
 */
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)options {
    static_cast<void>(session);
    static_cast<void>(options);
    auto* controller = [[UIViewController alloc] init];
    [controller loadViewIfNeeded];
    controller.view.opaque          = NO;
    controller.view.backgroundColor = UIColor.clearColor;
    status_                         = [[UILabel alloc] initWithFrame:CGRectMake(16, 48, 320, 32)];
    status_.textColor               = UIColor.whiteColor;
    status_.text                    = @"Running Nerion Surface smoke";
    [controller.view addSubview:status_];
    window_                    = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    window_.opaque             = NO;
    window_.backgroundColor    = UIColor.clearColor;
    window_.rootViewController = controller;
    [window_ makeKeyAndVisible];
}

/**
 * @brief Add or replace the host's Metal layer and retain its UIKit owner.
 * @param frame Rectangle in window content points.
 */
- (void)InstallHost:(CGRect)frame {
    [host_ removeFromSuperview];
    host_        = [[UIView alloc] initWithFrame:frame];
    host_.opaque = NO;
    host_.backgroundColor = UIColor.clearColor;
    layer_       = [CAMetalLayer layer];
    layer_.opaque = NO;
    layer_.frame = host_.bounds;
    [host_.layer addSublayer:layer_];
    [window_.rootViewController.view addSubview:host_];
}

/**
 * @brief Supply the on-screen client's current size and scale to the renderer.
 */
- (void)ResizeRenderer {
    const auto  size  = host_.bounds.size;
    const float scale = static_cast<float>(host_.traitCollection.displayScale);
    smoke_->Resize(
        {static_cast<int>(std::lround(size.width * scale)),
         static_cast<int>(std::lround(size.height * scale))},
        scale);
}

/**
 * @brief Ensure the drawable's advertised extent agrees with UIKit after a present.
 */
- (void)VerifyLayer {
    const auto bounds = host_.bounds.size;
    const auto scale  = host_.traitCollection.displayScale;
    const auto actual = layer_.drawableSize;
    if (actual.width != std::lround(bounds.width * scale) ||
        actual.height != std::lround(bounds.height * scale) || layer_.contentsScale != scale) {
        throw std::runtime_error("UIKit host and Metal drawable extents differ");
    }
}

/**
 * @brief Stop the display callback and publish a result to the window and device console.
 * @param failure Validation error, or null after successful completion.
 */
- (void)Finish:(const char*)failure {
    [display_link_ invalidate];
    display_link_ = nil;
    phase_        = Phase::FINISHED;
    if (failure) {
        status_.text = @"Nerion Surface smoke failed";
        std::fprintf(stderr, "NXR_SURFACE_SMOKE_FAILED %s\n", failure);
        std::fflush(stderr);
    } else {
        status_.text = @"Nerion Surface smoke passed";
        std::puts("NXR_SURFACE_SMOKE_PASSED metal uikit");
        std::fflush(stdout);
    }
}

/**
 * @brief Advance one display-linked stage after UIKit has processed window geometry.
 * @param sender Display link owned by this scene.
 */
- (void)Tick:(CADisplayLink*)sender {
    static_cast<void>(sender);
    try {
        if (NSProcessInfo.processInfo.systemUptime > deadline_) {
            throw std::runtime_error("Timed out waiting for UIKit Surface presentation");
        }
        if (!smoke_) {
            const auto room = window_.rootViewController.view.bounds.size;
            if (room.width < 150 || room.height < 240) {
                return;
            }
            [self InstallHost:CGRectMake(
                                  16,
                                  92,
                                  std::min(330.0, room.width - 32),
                                  std::min(205.0, room.height - 110))];
            const bool skia = [NSProcessInfo.processInfo.arguments containsObject:@"--skia"];
            smoke_ = std::make_unique<XOS::Nerion::Benchmark::SurfaceSmoke>(
                XOS::Nerion::IsolatedOptions{
                    .backend_ = XOS::Nerion::Backend::METAL, .transparent_background_ = true}, skia);
        }
        // Resuming the scene and replacing its layer use the same native attach path.
        if (!attached_) {
            smoke_->Attach(XOS::Nerion::AppleLayerSurface((__bridge void*)layer_).WithCompositorAlpha());
            [self ResizeRenderer];
            attached_ = true;
        }
        switch (phase_) {
        case Phase::FIRST:
            if (smoke_->Present(true)) {
                [self VerifyLayer];
                smoke_->VerifyRetained(false);
                smoke_->ChangeSceneColor();
                smoke_->VerifyRetained(false);
                smoke_->UpdateScene();
                phase_ = Phase::UPDATED;
            }
            break;
        case Phase::UPDATED:
            if (smoke_->Present(false)) {
                smoke_->VerifyRetained(true);
                smoke_->VerifyEmptyExtent();
                auto frame        = host_.frame;
                frame.size.width  = std::floor(frame.size.width * 0.76);
                frame.size.height = std::floor(frame.size.height * 0.92);
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                host_.frame  = frame;
                layer_.frame = host_.bounds;
                [CATransaction commit];
                [self ResizeRenderer];
                phase_ = Phase::RESIZED;
            }
            break;
        case Phase::RESIZED:
            if (smoke_->Present(true)) {
                [self VerifyLayer];
                smoke_->VerifyRetained(true);
                smoke_->Detach();
                attached_ = false;
                smoke_->VerifyRetained(true);
                [self InstallHost:host_.frame];
                phase_ = Phase::REATTACHED;
            }
            break;
        case Phase::REATTACHED:
            if (smoke_->Present(false)) {
                [self VerifyLayer];
                smoke_->VerifyRetained(true);
                if ([NSProcessInfo.processInfo.arguments containsObject:@"--samba"]) {
                    NSString* model = [NSBundle.mainBundle pathForResource:@"Michelle" ofType:@"glb"];
                    if (!model) {
                        throw std::runtime_error("Missing bundled Michelle.glb");
                    }
                    samba_ = std::make_unique<XOS::Nerion::Benchmark::SambaPlayback>(model.fileSystemRepresentation);
                    deadline_ = NSProcessInfo.processInfo.systemUptime + 60;
                    phase_ = Phase::SAMBA;
                } else {
                    [self Finish:nullptr];
                }
            }
            break;
        case Phase::SAMBA:
            if (samba_->Present(smoke_->Renderer(), samba_frame_) && ++samba_frame_ == 120) {
                samba_->VerifyPoses(smoke_->Renderer());
                std::puts("NXR_SAMBA_HOST_PASSED submitted=120");
                [self Finish:nullptr];
            }
            break;
        case Phase::FINISHED: break;
        }
    } catch (const std::exception& error) {
        [self Finish:error.what()];
    }
}

/**
 * @brief Start or resume the fixture only while the app can acquire native drawables.
 * @param scene UIKit scene receiving foreground activation.
 */
- (void)sceneDidBecomeActive:(UIScene*)scene {
    static_cast<void>(scene);
    if (phase_ != Phase::FINISHED && !display_link_) {
        deadline_     = NSProcessInfo.processInfo.systemUptime + 15;
        display_link_ = [CADisplayLink displayLinkWithTarget:self selector:@selector(Tick:)];
        [display_link_ addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
}

/**
 * @brief Release presentation state before UIKit stops supplying drawables.
 * @param scene UIKit scene leaving the active state.
 */
- (void)sceneWillResignActive:(UIScene*)scene {
    static_cast<void>(scene);
    [display_link_ invalidate];
    display_link_ = nil;
    if (attached_) {
        try {
            smoke_->Detach();
            attached_ = false;
        } catch (const std::exception& error) {
            [self Finish:error.what()];
        }
    }
}

@end

/**
 * @brief Enter UIKit with the native Surface smoke delegate.
 * @param argc Number of program arguments.
 * @param argv Host argument block.
 * @return UIKit application status if control returns.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(NXRSurfaceSmokeDelegate.class));
    }
}
