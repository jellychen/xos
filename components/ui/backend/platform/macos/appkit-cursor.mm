/**
 * @file appkit-cursor.mm
 * @brief Maps native AppKit cursor shapes and installs custom Skia bitmaps.
 */

#include "appkit-window.h"

#include "include/core/SkBitmap.h"

#include <algorithm>

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Choose the nearest system cursor available on this macOS release.
 * @param shape Portable CSS cursor keyword.
 * @return Retained-by-AppKit system cursor.
 */
NSCursor* SystemCursor(CursorKind shape) {
    if (@available(macOS 15, *)) {
        switch (shape) {
        case CursorKind::ZOOM_IN:  return NSCursor.zoomInCursor;
        case CursorKind::ZOOM_OUT: return NSCursor.zoomOutCursor;
        case CursorKind::NW_RESIZE:
        case CursorKind::SE_RESIZE:
        case CursorKind::NWSE_RESIZE:
            return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopLeft
                                              inDirections:NSCursorFrameResizeDirectionsAll];
        case CursorKind::NE_RESIZE:
        case CursorKind::SW_RESIZE:
        case CursorKind::NESW_RESIZE:
            return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopRight
                                              inDirections:NSCursorFrameResizeDirectionsAll];
        default: break;
        }
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    switch (shape) {
    case CursorKind::POINTER:       return NSCursor.pointingHandCursor;
    case CursorKind::TEXT:          return NSCursor.IBeamCursor;
    case CursorKind::VERTICAL_TEXT: return NSCursor.IBeamCursorForVerticalLayout;
    case CursorKind::CONTEXT_MENU:  return NSCursor.contextualMenuCursor;
    case CursorKind::CROSSHAIR:
    case CursorKind::CELL:
    case CursorKind::ZOOM_IN:
    case CursorKind::ZOOM_OUT:      return NSCursor.crosshairCursor;
    case CursorKind::ALIAS:         return NSCursor.dragLinkCursor;
    case CursorKind::COPY:          return NSCursor.dragCopyCursor;
    case CursorKind::GRAB:
    case CursorKind::MOVE:
    case CursorKind::ALL_SCROLL:    return NSCursor.openHandCursor;
    case CursorKind::GRABBING:      return NSCursor.closedHandCursor;
    case CursorKind::NO_DROP:
    case CursorKind::NOT_ALLOWED:   return NSCursor.operationNotAllowedCursor;
    case CursorKind::E_RESIZE:      return NSCursor.resizeRightCursor;
    case CursorKind::W_RESIZE:      return NSCursor.resizeLeftCursor;
    case CursorKind::N_RESIZE:      return NSCursor.resizeUpCursor;
    case CursorKind::S_RESIZE:      return NSCursor.resizeDownCursor;
    case CursorKind::NS_RESIZE:
    case CursorKind::ROW_RESIZE:    return NSCursor.resizeUpDownCursor;
    case CursorKind::NE_RESIZE:
    case CursorKind::NW_RESIZE:
    case CursorKind::SE_RESIZE:
    case CursorKind::SW_RESIZE:
    case CursorKind::NESW_RESIZE:
    case CursorKind::NWSE_RESIZE:
    case CursorKind::EW_RESIZE:
    case CursorKind::COL_RESIZE:    return NSCursor.resizeLeftRightCursor;
    default:                         return NSCursor.arrowCursor;
    }
#pragma clang diagnostic pop
}

/**
 * @brief Build a scoped transparent or color cursor from an immutable raster.
 * @param style Portable cursor with a custom image or the NONE keyword.
 * @return Owned AppKit cursor or nil when image creation failed.
 */
NSCursor* ImageCursor(const Cursor& style) {
    SkBitmap bitmap;
    if (!RasterizeCursor(style, bitmap)) {
        if (style.shape_ != CursorKind::NONE ||
            !bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(1, 1))) {
            return nil;
        }
        bitmap.eraseColor(SK_ColorTRANSPARENT);
    }
    const auto pixels = bitmap.pixmap();
    auto       data =
        CFDataCreate(nullptr, static_cast<const UInt8*>(pixels.addr()), pixels.computeByteSize());
    if (!data) {
        return nil;
    }
    auto provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    if (!provider) {
        return nil;
    }
    auto color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto image = CGImageCreate(
        bitmap.width(),
        bitmap.height(),
        8,
        32,
        bitmap.rowBytes(),
        color,
        static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little) | kCGImageAlphaPremultipliedFirst,
        provider,
        nullptr,
        false,
        kCGRenderingIntentDefault);
    CGColorSpaceRelease(color);
    CGDataProviderRelease(provider);
    if (!image) {
        return nil;
    }
    auto* native = [[NSImage alloc] initWithCGImage:image
                                               size:NSMakeSize(bitmap.width(), bitmap.height())];
    CGImageRelease(image);
    return [[NSCursor alloc] initWithImage:native
                                   hotSpot:NSMakePoint(
                                               std::clamp(style.hot_x_, 0, bitmap.width() - 1),
                                               std::clamp(style.hot_y_, 0, bitmap.height() - 1))];
}

}

/**
 * @brief Resolve the requested AppKit client cursor and update it under the pointer.
 * @param cursor Portable cursor with a native fallback.
 */
void AppKitWindow::SetNativeCursor(const Cursor& cursor) {
    cursor_image_ = ImageCursor(cursor) ?: SystemCursor(cursor.shape_);
    auto* view    = window_.contentView;
    if (window_.keyWindow && NSPointInRect(
                                 [view convertPoint:window_.mouseLocationOutsideOfEventStream
                                           fromView:nil],
                                 view.bounds)) {
        ApplyCurrentCursor();
    }
}

}
