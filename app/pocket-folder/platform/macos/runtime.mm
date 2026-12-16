/**
 * @file runtime.mm
 * @brief Publishes the native animated drive menu on the AppKit thread.
 */

#include "../instance.h"
#include "../indicator.h"
#include <AppKit/AppKit.h>
#include <cstring>

/**
 * @brief A transparent overlay keeps the colored lamp separate from AppKit's tinted drive.
 */
@interface                    PocketFolderLight : NSView
@property(nonatomic) unsigned phase;
@end

@implementation PocketFolderLight

/**
 * @brief Keep the whole status item clickable, including the lamp.
 * @param point Location in the parent view.
 * @return No hit. The status button owns every pointer action.
 */
- (NSView*)hitTest:(NSPoint)point {
    return nil;
}

/**
 * @brief Match the color of the activity pixel in the cross-platform icon.
 * @param dirtyRect Invalidated part of the status item.
 */
- (void)drawRect:(NSRect)dirtyRect {
    using namespace XOS::PocketFolder::Platform;
    const auto&   pixels  = Indicator(self.phase);
    constexpr int kCenter = (30 * kSide + 31) * 4;
    [[NSColor colorWithSRGBRed:pixels[kCenter] / 255.0
                         green:pixels[kCenter + 1] / 255.0
                          blue:pixels[kCenter + 2] / 255.0
                         alpha:1] setFill];
    const auto bounds = self.bounds;
    [[NSBezierPath
        bezierPathWithOvalInRect:NSMakeRect(NSMidX(bounds) + 3, NSMidY(bounds) - 7.5, 5, 5)] fill];
}

@end

/**
 * @brief Receives a menu action without retaining the application controller.
 */
@interface                     PocketFolderMenu : NSObject <NSApplicationDelegate>
@property(nonatomic) NSInteger selected;
@property(nonatomic) BOOL      quitRequested;
@property(nonatomic) BOOL      reopenRequested;
- (void)choose:(NSMenuItem*)sender;
@end

@implementation PocketFolderMenu

/**
 * @brief Route Dock and application quit requests through the storage controller.
 * @param sender Application being asked to quit.
 * @return Cancel direct termination so the window loop can finish detach and flush.
 */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    self.quitRequested = YES;
    return NSTerminateCancel;
}

/**
 * @brief Bring the existing window forward when the Dock icon is opened.
 * @param sender Reopened application.
 * @param visible Whether any application window is visible.
 * @return True to allow standard AppKit activation.
 */
- (BOOL)applicationShouldHandleReopen:(NSApplication*)sender hasVisibleWindows:(BOOL)visible {
    (void)sender;
    (void)visible;
    self.reopenRequested = YES;
    return YES;
}

/**
 * @brief Queue the selected native command for the desktop pump.
 * @param sender Menu entry with a one-based index.
 */
- (void)choose:(NSMenuItem*)sender {
    self.selected = sender.tag;
}

@end

namespace XOS::PocketFolder::Platform {

/**
 * @brief AppKit objects remain on the main thread, including destruction.
 */
struct Runtime::Native {
    /**
     * @brief Per-user admission lock.
     */
    Instance instance_;

    /**
     * @brief Strong reference until explicit removal.
     */
    NSStatusItem* item_ = nil;

    /**
     * @brief AppKit menu targets are weak.
     */
    PocketFolderMenu* target_ = [PocketFolderMenu new];

    /**
     * @brief Only this small overlay changes during the activity cycle.
     */
    PocketFolderLight* light_ = nil;

    /**
     * @brief Stable snapshot for the displayed menu.
     */
    std::vector<Command> commands_;
};

/**
 * @brief Allocate inactive native state.
 */
Runtime::Runtime() : native_(std::make_unique<Native>()) {
}

/**
 * @brief Remove the icon and release admission after all windows close.
 */
Runtime::~Runtime() {
    if (NSApp.delegate == native_->target_) {
        NSApp.delegate = nil;
    }
    if (native_->item_) {
        [NSStatusBar.systemStatusBar removeStatusItem:native_->item_];
    }
}

/**
 * @brief Acquire the current user session or signal its primary process.
 * @param profile Absolute directory containing the instance lock.
 * @return Result of the atomic election and wake request.
 */
Admission Runtime::Acquire(const std::filesystem::path& profile) {
    return native_->instance_.Acquire(profile);
}

/**
 * @brief Install or update the native menu.
 * @param items Ordered commands, including the explicit exit action.
 * @return True when the menu is registered.
 */
bool Runtime::Publish(const std::vector<Command>& items) {
    auto& state = *native_;
    if (!NSApp.delegate) {
        NSApp.delegate = state.target_;
    }
    if (!state.item_) {
        state.item_ = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        if (!state.item_.button) {
            return false;
        }
        {
            NSBitmapImageRep* pixels = [[NSBitmapImageRep alloc]
                initWithBitmapDataPlanes:nullptr
                              pixelsWide:kSide
                              pixelsHigh:kSide
                           bitsPerSample:8
                         samplesPerPixel:4
                                hasAlpha:YES
                                isPlanar:NO
                          colorSpaceName:NSDeviceRGBColorSpace
                            bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                             bytesPerRow:kSide * 4
                            bitsPerPixel:32];
            if (!pixels.bitmapData) {
                return false;
            }
            const auto& artwork = DriveMask();
            std::memcpy(pixels.bitmapData, artwork.data(), artwork.size());
            NSImage* image = [[NSImage alloc] initWithSize:NSMakeSize(20, 20)];
            [image addRepresentation:pixels];
            [image setTemplate:YES];
            state.item_.button.image = image;
        }
        NSStatusBarButton* button     = state.item_.button;
        state.light_                  = [[PocketFolderLight alloc] initWithFrame:button.bounds];
        state.light_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [button addSubview:state.light_];
        state.item_.button.toolTip = @"PocketFolder";
    }
    if (state.commands_ == items) {
        return true;
    }
    state.commands_        = items;
    state.target_.selected = 0;
    NSMenu*   menu         = [[NSMenu alloc] initWithTitle:@"PocketFolder"];
    NSInteger tag          = 0;
    for (const auto& entry : items) {
        if (entry.action_ == Action::EXIT) {
            [menu addItem:NSMenuItem.separatorItem];
        }
        NSMenuItem* row =
            [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:entry.title_.c_str()]
                                       action:@selector(choose:)
                                keyEquivalent:@""];
        row.target = state.target_;
        row.tag    = ++tag;
        [menu addItem:row];
    }
    state.item_.menu = menu;
    return true;
}

/**
 * @brief Advance the indicator and deliver a pending command.
 * @param frame Current breathing animation frame.
 * @return A pending command or NONE.
 */
Command Runtime::Tick(unsigned frame) {
    auto& state = *native_;
    if (state.light_ && state.light_.phase != frame % kFrames) {
        state.light_.phase = frame % kFrames;
        [state.light_ setNeedsDisplay:YES];
    }
    if (state.target_.quitRequested) {
        state.target_.quitRequested = NO;
        state.target_.selected      = 0;
        return {Action::EXIT};
    }
    if (state.instance_.Wake() || state.target_.reopenRequested) {
        state.target_.reopenRequested = NO;
        return {Action::SHOW};
    }
    const auto tag         = static_cast<std::size_t>(state.target_.selected);
    state.target_.selected = 0;
    return tag && tag <= state.commands_.size() ? state.commands_[tag - 1] : Command{};
}
}
