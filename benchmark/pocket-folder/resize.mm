/**
 * @file resize.mm
 * @brief Validate PocketFolder's real AppKit layer and frame submissions during resize bursts.
 */

#include "native-window.h"

#include <app/pocket-folder/interaction/main/desktop.h>
#include <app/pocket-folder/interaction/main/sliding-pane.h>
#include <components/ui/platform/backend/macos/borderless-window.h>
#include <components/ui/platform/frame-submission.h>
#include <components/ui/platform/key-event.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>

namespace XOS::PocketFolder::Detail {
namespace {

/**
 * @brief Record submission latencies independently of how often the display requests a frame.
 */
struct FrameSamples {
    std::vector<double> duration_;
    double              surface_ = 0, draw_ = 0, submit_ = 0;

    /**
     * @brief Separate surface acquisition, drawing and handoff for the slowest submission.
     * @param frame Completed native submission.
     */
    void Record(const UI::FrameSubmission& frame) {
        using Milliseconds = std::chrono::duration<double, std::milli>;
        const auto total   = Milliseconds(frame.submitted_ - frame.draw_started_).count();
        duration_.push_back(total);
        if (total > surface_ + draw_ + submit_) {
            surface_ = Milliseconds(frame.surface_ready_ - frame.draw_started_).count();
            draw_    = Milliseconds(frame.draw_finished_ - frame.surface_ready_).count();
            submit_  = Milliseconds(frame.submitted_ - frame.draw_finished_).count();
        }
    }

    /**
     * @brief Report the distribution and over-budget frame counts once per interaction.
     * @param label Startup, live resize or stationary pane motion.
     */
    void Print(const char* label) {
        if (duration_.empty()) {
            return;
        }
        std::sort(duration_.begin(), duration_.end());
        const auto quantile = [&](std::size_t percent) {
            return duration_[(duration_.size() * percent + 99) / 100 - 1];
        };
        const auto above = [&](double ms) {
            return static_cast<unsigned>(
                duration_.end() - std::upper_bound(duration_.begin(), duration_.end(), ms));
        };
        std::printf(
            "%s submissions=%zu p50=%.2f p95=%.2f p99=%.2f max=%.2f ms over16.67=%u over50=%u "
            "slowest surface=%.2f draw=%.2f submit=%.2f\n",
            label,
            duration_.size(),
            quantile(50),
            quantile(95),
            quantile(99),
            duration_.back(),
            above(1000. / 60),
            above(50),
            surface_,
            draw_,
            submit_);
    }
};

/**
 * @brief Inspect both the small-window image and the large-window shared backing.
 * @param view Main content view owned by the test window.
 * @return True when the layer has a complete raster at the current backing size.
 */
bool CoversContent(NSView* view) {
    const auto expected = [view convertRectToBacking:view.bounds].size;
    /*
     * Metal presents through a sublayer. A CPU window instead owns a CGImage
     * or an IOSurface in the root layer's contents.
     */
    for (CALayer* child in view.layer.sublayers) {
        if ([child isKindOfClass:CAMetalLayer.class]) {
            CAMetalLayer* layer = (CAMetalLayer*)child;
            return layer.device && CGSizeEqualToSize(layer.drawableSize, expected) &&
                   CGRectEqualToRect(layer.frame, view.bounds);
        }
    }
    CFTypeRef contents = (__bridge CFTypeRef)view.layer.contents;
    if (!contents) {
        return false;
    }
    if (CFGetTypeID(contents) == CGImageGetTypeID()) {
        auto image = (CGImageRef)contents;
        return CGImageGetWidth(image) == expected.width &&
               CGImageGetHeight(image) == expected.height;
    }
    if (CFGetTypeID(contents) == IOSurfaceGetTypeID()) {
        auto surface = (IOSurfaceRef)contents;
        return IOSurfaceGetWidth(surface) == expected.width &&
               IOSurfaceGetHeight(surface) == expected.height;
    }
    return false;
}

/**
 * @brief Follow laid-out bounds to the top-left corner of a fixed toolbar item.
 * @param item Element nested in the toolbar, without a scrolling ancestor.
 * @return Horizontal origin in window points.
 */
float LeadingEdge(const UI::Element& item) {
    float x = 0;
    for (auto* parent = &item; parent; parent = parent->GetParent()) {
        x += parent->GetBounds().left();
    }
    return x;
}

/**
 * @brief Enter the native tracking path without global input or accessibility privileges.
 * @param window Private native owner.
 */
void BeginTracking(NSWindow* window) {
    auto* event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                     location:NSMakePoint(10, 10)
                                modifierFlags:0
                                    timestamp:0
                                 windowNumber:window.windowNumber
                                      context:nil
                                  eventNumber:0
                                   clickCount:1
                                     pressure:1];
    [(id<NXRResizeDelegate>)window.delegate nxrBeginLiveResizeWithEvent:event];
}

}  // namespace

/**
 * @brief Exercise both AppKit live tracking and ordinary frame changes on an isolated owner.
 * @param desktop Test session with a fully attached main window.
 * @param gpu Whether every submitted frame must be hardware accelerated.
 * @return True when published rasters cover every visible content rectangle.
 */
bool CheckResize(Desktop& desktop, bool gpu) {
    NSWindow* native = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if ([candidate isKindOfClass:NXRDesktopWindow.class] && !candidate.parentWindow) {
            native = candidate;
            break;
        }
    }
    if (!native) {
        return false;
    }

    /*
     * Record presentation sizes independently of notification timing. During a deferred
     * resize the old client area must keep its previous complete image until publication.
     */
    const auto root    = desktop.host_->GetRoot();
    const auto left    = desktop.sidebar_pane_.lock();
    const auto right   = desktop.inspector_pane_.lock();
    auto&      content = static_cast<Group&>(*root);
    const auto fold    = content.FindViewById("caption-fold");
    const auto path    = content.FindViewById("disk-selector");
    const auto search  = content.FindViewById("toolbar-search");
    if (!left || !right || !fold || !path || !search) {
        return false;
    }
    float        foldX = 0, pathX = 0, searchX = 0;
    float        drift        = 0;
    const bool   motion       = desktop.Motion();
    unsigned     slidingLeft  = 0;
    unsigned     slidingRight = 0;
    bool         settled      = true;
    bool         complete     = false;
    const NSRect original     = native.frame;
    unsigned     step         = 0;
    unsigned     frames       = 0;
    unsigned     wrong        = 0;
    unsigned     accelerated  = 0;
    unsigned     uncovered    = 0;
    unsigned     immediate    = 0;
    unsigned     tracked      = 0;
    double       longest      = 0;
    FrameSamples startup, resize, panes;
    unsigned     sampled = 0, submitted = 0, consecutive = 0, worst = 0;
    auto         last     = std::chrono::steady_clock::time_point{};
    double       gap      = 0;
    auto         window   = desktop.window_;
    const auto   name     = content.FindViewById("sort-name");
    const auto   edit     = content.FindViewById("sort-editStatus");
    const auto   bytes    = content.FindViewById("sort-size");
    const auto   versions = content.FindViewById("sort-count");
    const auto   saved    = content.FindViewById("sort-lastSaved");
    const auto   create   = content.FindViewById("workspace-new");
    const auto   row      = content.FindViewById("workspace-row-0");
    if (!name || !edit || !bytes || !versions || !saved || !create || !row) {
        return false;
    }

    struct Sample {
        unsigned tick_;
        double   time_, target_;
        bool     paced_;
        float    left_, right_, name_, edit_, bytes_, versions_, saved_, create_, row_;
    };

    const auto          start = std::chrono::steady_clock::now();
    std::vector<Sample> samples;
    samples.reserve(512);
    const bool trace = std::getenv("POCKET_FRAME_TRACE") != nullptr;
    const bool move = std::getenv("POCKET_MOVE_TEST") != nullptr;
    window->SetFrameSubmissionCallback([&](const UI::FrameSubmission& frame) {
        const auto size = [native.contentView convertRectToBacking:native.contentView.bounds].size;
        if (frame.metrics_.pixel_width_ != size.width ||
            frame.metrics_.pixel_height_ != size.height || !CoversContent(native.contentView)) {
            ++wrong;
        }
        ++frames;
        if (step > 224) {
            const auto at = [&](auto point) {
                return std::chrono::duration<double, std::milli>(point - start).count();
            };
            samples.push_back(
                {step - 224,
                 at(frame.submitted_),
                 at(window->GetFrameDisplayTime().value_or(frame.draw_started_)),
                 frame.display_paced_,
                 left->IsVisible() ? left->GetBounds().width() : 0.f,
                 right->IsVisible() ? right->GetBounds().width() : 0.f,
                 LeadingEdge(*name),
                 LeadingEdge(*edit),
                 LeadingEdge(*bytes),
                 LeadingEdge(*versions),
                 LeadingEdge(*saved),
                 LeadingEdge(*create),
                 LeadingEdge(*row)});
        }
        if (step >= 16 && step < 208) {
            if (sampled != step) {
                sampled = step;
                ++submitted;
            }
            if (last != std::chrono::steady_clock::time_point{}) {
                gap = std::max(
                    gap,
                    std::chrono::duration<double, std::milli>(frame.submitted_ - last).count());
            }
            last = frame.submitted_;
        }
        (step < 16 ? startup : step <= 224 ? resize : panes).Record(frame);
        accelerated += frame.render_mode_ == UI::RenderMode::GPU;
        const auto elapsed =
            std::chrono::duration<double, std::milli>(frame.submitted_ - frame.draw_started_);
        longest = std::max(longest, elapsed.count());
    });

    /*
     * Alternate anchored edges and cross the shared raster threshold. Release immediately
     * after the last target, before the normal display loop can service it.
     */
    const auto timer = desktop.app_.StartTimer(std::chrono::milliseconds(16), true, [&] {
        if (++step < 16) {
            return;
        }
        if (step > 16 && step <= 208) {
            consecutive = sampled == step - 1 ? 0 : consecutive + 1;
            if (consecutive > 1) {
                std::printf(
                    "Skipped consecutive intervals=%u through step=%u\n", consecutive, step - 1);
            }
            worst = std::max(worst, consecutive);
        }
        if (!CoversContent(native.contentView)) {
            ++uncovered;
        }
        if (step == 16) {
            std::printf("Resize window=%ld\n", static_cast<long>(native.windowNumber));
            BeginTracking(native);
        }
        /*
         * Test a full sweep in both directions, then reverse twice before settling.
         * The same tree must keep its search field and virtualized rows throughout.
         */
        const auto w = left->GetBounds().width();
        const auto d = right->GetBounds().width();
        slidingLeft += w > 0 && w < 204;
        slidingRight += d > 0 && d < 281;
        if (step == 44 || step == 174) {
            settled = settled && !left->IsVisible() && !right->IsVisible();
        }
        if (step == 77 || step == 135 || step == 220) {
            settled = settled && left->IsVisible() && right->IsVisible() && w == 204 && d == 281;
        }
        if (step == 19 || step == 48 || step == 80 || step == 84 || step == 88 || step == 93 ||
            step == 142 || step == 180) {
            settled =
                settled && desktop.Shortcut({.symbol_ = 'b', .pressed_ = true, .super_ = true});
            settled =
                settled && desktop.Shortcut({.symbol_ = 'i', .pressed_ = true, .super_ = true});
        }
        if (step < 208) {
            const unsigned index  = step - 16;
            const auto     extent = std::abs(static_cast<int>(index % 48) - 24);
            NSRect         target = original;
            target.size           = NSMakeSize(950 + 18 * extent, 612 + 8 * extent);
            target.origin.y       = NSMaxY(original) - NSHeight(target);
            if ((index / 48) % 2) {
                target.origin.x = NSMaxX(original) - NSWidth(target);
            }
            [native setFrame:target display:(index < 144)];
            if (index == 95) {
                [NSNotificationCenter.defaultCenter
                    postNotificationName:NSWindowDidEndLiveResizeNotification
                                  object:native];
            }
            if (!CoversContent(native.contentView)) {
                if (index < 96) {
                    ++tracked;
                } else {
                    ++immediate;
                }
            }
        } else if (step == 208) {
            [native setFrame:original display:YES];
            std::printf("After restore %.0fx%.0f\n", NSWidth(native.frame), NSHeight(native.frame));
        } else if (step == 224) {
            foldX   = LeadingEdge(*fold);
            pathX   = LeadingEdge(*path);
            searchX = LeadingEdge(*search);
            std::printf("Stationary window=%ld\n", static_cast<long>(native.windowNumber));
            std::printf(
                "Stationary frame %.0fx%.0f\n", NSWidth(native.frame), NSHeight(native.frame));
        } else if (step > 224) {
            /*
             * The toolbar stays anchored while either or both content edges move.
             * Exercise independent toggles and then reverse a simultaneous transition.
             */
            drift = std::max(
                {drift,
                 std::abs(foldX - LeadingEdge(*fold)),
                 std::abs(pathX - LeadingEdge(*path)),
                 std::abs(searchX - LeadingEdge(*search))});
            const auto tick = step - 224;
            if (move && tick <= 48) {
                // Translate the complete client area, keeping its pixel dimensions fixed.
                const auto offset = std::min(tick, 48u - tick);
                [native setFrameOrigin:NSMakePoint(original.origin.x + 4 * offset,
                                                    original.origin.y + 2 * offset)];
            }
            if (tick == 61 || tick == 110 || tick == 256 || tick == 264) {
                desktop.ToggleSidebar();
            }
            if (tick == 159 || tick == 208 || tick == 256 || tick == 264) {
                desktop.ToggleDetails();
            }
            if (tick == 95) {
                settled = settled && !left->IsVisible() && right->IsVisible();
            } else if (tick == 195) {
                settled = settled && left->IsVisible() && !right->IsVisible();
            } else if (tick == 314) {
                settled =
                    settled && left->IsVisible() && right->IsVisible() && w == 204 && d == 281;
                /*
                 * Quit releases the Metal presentation layer. Inspect the final
                 * frame while the native window and its backing still exist.
                 */
                complete =
                    NSEqualRects(native.frame, original) && CoversContent(native.contentView);
                std::printf(
                    "Restored original %.0fx%.0f final %.0fx%.0f covered=%d\n",
                    NSWidth(original),
                    NSHeight(original),
                    NSWidth(native.frame),
                    NSHeight(native.frame),
                    CoversContent(native.contentView));
                desktop.app_.Quit();
            }
        }
    });
    const auto extra =
        trace ? desktop.app_.StartTimer(
                    std::chrono::milliseconds(5),
                    true,
                    [&] {
                        if (step > 224 && step < 478 &&
                            (left->GetBounds().width() > 0 || right->GetBounds().width() > 0)) {
                            window->RequestFrame();
                        }
                    })
              : 0;
    if (timer) {
        desktop.app_.Run();
        if (extra) {
            desktop.app_.CancelTimer(extra);
        }
        desktop.app_.CancelTimer(timer);
    }
    window->SetFrameSubmissionCallback({});
    const bool sameRoot = root == desktop.host_->GetRoot();
    window->Close();
    std::printf(
        "Resize frames=%u wrong=%u uncovered=%u tracked=%u immediate=%u max=%.2fms restored=%d\n",
        frames,
        wrong,
        uncovered,
        tracked,
        immediate,
        longest,
        complete);
    std::printf(
        "Panes left=%u right=%u motion=%d settled=%d root=%d\n",
        slidingLeft,
        slidingRight,
        motion,
        settled,
        sameRoot);
    unsigned reversals = 0, backward = 0, disjoint = 0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const auto& prev  = samples[i - 1];
        const auto& frame = samples[i];
        if (trace) {
            std::printf(
                "Trace %u %.2f %.2f %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f\n",
                frame.tick_,
                frame.time_,
                frame.target_,
                frame.paced_,
                frame.left_,
                frame.right_,
                frame.name_,
                frame.edit_,
                frame.bytes_,
                frame.versions_,
                frame.saved_,
                frame.create_,
                frame.row_);
        }
        if (frame.tick_ < 61 || frame.tick_ >= 256) {
            continue;
        }
        backward += frame.target_ < prev.target_;
        const auto delta =
            frame.tick_ < 110 || (frame.tick_ >= 159 && frame.tick_ < 208) ? -1.f : 1.f;
        const auto edge      = frame.tick_ < 159 ? 1.f : -1.f;
        const auto movesBack = [&](float a, float b) { return (a - b) * delta * edge < -.01f; };
        reversals += movesBack(frame.name_, prev.name_) || movesBack(frame.edit_, prev.edit_) ||
                     movesBack(frame.bytes_, prev.bytes_) ||
                     movesBack(frame.versions_, prev.versions_) ||
                     movesBack(frame.saved_, prev.saved_) || movesBack(frame.create_, prev.create_);
        disjoint +=
            frame.row_ - frame.left_ != 20 || frame.name_ - frame.row_ != 9 ||
            frame.create_ + frame.right_ != samples.front().create_ + samples.front().right_;
    }
    std::printf(
        "Motion samples=%zu reverse=%u split=%u clockBack=%u\n",
        samples.size(),
        reversals,
        disjoint,
        backward);
    startup.Print("Startup");
    resize.Print("Resize");
    panes.Print("Panes");
    std::printf(
        "Resize intervals with submission=%u/192 longest empty run=%u max interval=%.2fms\n",
        submitted,
        worst,
        gap);
    std::printf("Toolbar drift=%.2fpt\n", drift);
    std::printf(
        "Submitted frames GPU=%u CPU=%u requested=%s\n",
        accelerated,
        frames - accelerated,
        gpu ? "GPU" : "CPU");
    return accelerated == (gpu ? frames : 0) && step == 538 && drift <= 1 && frames > 64 &&
           complete && !wrong && !uncovered && !tracked && !immediate && settled &&
           (!motion || (slidingLeft > 8 && slidingRight > 8)) && sameRoot && !reversals && !disjoint;
}

}  // namespace XOS::PocketFolder::Detail
