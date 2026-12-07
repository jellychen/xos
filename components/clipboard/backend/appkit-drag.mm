/**
 * @file appkit-drag.mm
 * @brief Transfers clipboard items through AppKit drag-and-drop sessions.
 */

#include "../appkit-drag.h"
#include "apple-pasteboard.h"

#import <objc/runtime.h>

/**
 * @brief Supplies the allowed operations for a native drag session.
 */
@interface NXRClipboardDragSource : NSObject <NSDraggingSource>

/**
 * @brief Operations the application permits on the transferred item.
 */
@property(nonatomic) NSDragOperation operations_;

@end

@implementation NXRClipboardDragSource

/**
 * @brief Report the actions available to the receiving app.
 * @param session Native drag session.
 * @param context Whether AppKit is negotiating inside or outside the app.
 * @return Allowed drag mask.
 */
- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    static_cast<void>(session);
    static_cast<void>(context);
    return self.operations_;
}

@end

namespace XOS::Clipboard {

/**
 * @brief Subscribe the destination view to native transferable data types.
 * @param view Borrowed view, on the AppKit event thread.
 */
void RegisterDropTypes(NSView* view) {
    if (NSThread.isMainThread) {
        [view registerForDraggedTypes:@[
            NSPasteboardTypeString,
            NSPasteboardTypeHTML,
            NSPasteboardTypePNG,
            NSPasteboardTypeTIFF,
            NSPasteboardTypeURL,
            NSPasteboardTypeFileURL
        ]];
    }
}

/**
 * @brief Convert the current native drop into an owned clipboard data item.
 * @param drag Borrowed active AppKit drop.
 * @param mime Optional requested representation.
 * @return Portable item or a thread or access error.
 */
ReadResult ReadDrop(id<NSDraggingInfo> drag, std::string_view mime) {
    if (!NSThread.isMainThread || !drag) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    return Detail::ReadPasteboard(drag.draggingPasteboard, mime);
}

/**
 * @brief Publish native drag items with a preview and an AppKit-owned drag context.
 * @param view Borrowed source AppKit view.
 * @param event Borrowed mouse event carrying the drag gesture.
 * @param data Borrowed portable representations.
 * @param operations Actions the source allows the destination to take.
 * @return Active drag session or nil if it cannot be started.
 */
NSDraggingSession*
BeginDrag(NSView* view, NSEvent* event, const Data& data, NSDragOperation operations) {
    if (!NSThread.isMainThread || !view.window || event.window != view.window ||
        operations == NSDragOperationNone ||
        (event.type != NSEventTypeLeftMouseDown && event.type != NSEventTypeLeftMouseDragged)) {
        return nil;
    }
    NSArray<NSPasteboardItem*>* nativeItems = Detail::MakePasteboardItems(data);
    if (nativeItems.count == 0) {
        return nil;
    }
    NSImage*      icon  = [NSImage imageNamed:NSImageNameMultipleDocuments];
    const NSPoint point = [view convertPoint:event.locationInWindow fromView:nil];
    const NSRect  frame = NSMakeRect(point.x - 16, point.y - 16, 32, 32);
    NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
    for (NSPasteboardItem* native in nativeItems) {
        NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:native];
        [item setDraggingFrame:frame contents:icon];
        [items addObject:item];
    }
    NXRClipboardDragSource* source = [[NXRClipboardDragSource alloc] init];
    source.operations_             = operations;
    NSDraggingSession* session     = [view beginDraggingSessionWithItems:items
                                                               event:event
                                                              source:source];
    if (session) {
        // The delegate must stay alive after this function returns to the event loop.
        static const char kSourceKey = 0;
        objc_setAssociatedObject(session, &kSourceKey, source, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return session;
}

}  // namespace XOS::Clipboard
