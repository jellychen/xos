/**
 * @file uikit-drag.mm
 * @brief Transfers standard MIME items through UIKit drag-and-drop interactions.
 */

#include "../uikit-drag.h"

#import <objc/runtime.h>

namespace {

/**
 * @brief UIKit representations in preference order for a receiving application.
 */
NSArray<NSString*>* DropTypes() {
    return @[ @"public.png", @"public.html", @"public.utf8-plain-text", @"public.plain-text" ];
}

/**
 * @brief Resolve a standard format supported by UIKit's item provider.
 * @param mime Portable representation name.
 * @return Native type identifier or nil when unrecognized.
 */
NSString* NativeType(std::string_view mime) {
    using namespace XOS::Clipboard;
    if (mime == kText) {
        return @"public.utf8-plain-text";
    }
    if (mime == kHtml) {
        return @"public.html";
    }
    if (mime == kPng) {
        return @"public.png";
    }
    return nil;
}

/**
 * @brief Resolve the MIME name used to deliver one accepted UIKit representation.
 * @param type Native identifier selected during drop negotiation.
 * @return Portable format name for the result.
 */
std::string_view MimeType(NSString* type) {
    using namespace XOS::Clipboard;
    if ([type isEqualToString:@"public.png"]) {
        return kPng;
    }
    if ([type isEqualToString:@"public.html"]) {
        return kHtml;
    }
    return kText;
}

/**
 * @brief Objective-C runtime key retaining the delegate until its interaction is removed.
 */
const char kDelegateKey = 0;

}  // namespace

/**
 * @brief Owns the portable input or user callback behind one UIKit interaction.
 */
@interface NXRClipboardInteractionDelegate
    : NSObject <UIDragInteractionDelegate, UIDropInteractionDelegate> {
@public
    /**
     * @brief Prepared native provider and an optional handler for incoming offers.
     */
    NSItemProvider*             provider_;
    XOS::Clipboard::DropHandler handler_;
}
@end

@implementation NXRClipboardInteractionDelegate

/**
 * @brief Present the preserved representations for a source drag.
 * @param interaction UIKit source interaction.
 * @param session Incoming source session context.
 * @return The portable item represented as a UIKit drag item.
 */
- (NSArray<UIDragItem*>*)dragInteraction:(UIDragInteraction*)interaction
                itemsForBeginningSession:(id<UIDragSession>)session {
    static_cast<void>(interaction);
    static_cast<void>(session);
    return provider_ ? @[ [[UIDragItem alloc] initWithItemProvider:provider_] ] : @[];
}

/**
 * @brief Grant UIKit permission to copy the same item to another application.
 * @param interaction UIKit source interaction.
 * @param session Source session context.
 * @return NO so the source data remains available after a successful drop.
 */
- (BOOL)dragInteraction:(UIDragInteraction*)interaction
    sessionAllowsMoveOperation:(id<UIDragSession>)session {
    static_cast<void>(interaction);
    static_cast<void>(session);
    return NO;
}

/**
 * @brief Determine whether the offer has a representation the receiver can read.
 * @param interaction UIKit destination interaction.
 * @param session Borrowed incoming session.
 * @return YES for a supported item type.
 */
- (BOOL)dropInteraction:(UIDropInteraction*)interaction
       canHandleSession:(id<UIDropSession>)session {
    static_cast<void>(interaction);
    return [session hasItemsConformingToTypeIdentifiers:DropTypes()];
}

/**
 * @brief Prefer a copy effect while the drag is over the target view.
 * @param interaction UIKit destination interaction.
 * @param session Borrowed incoming session.
 * @return Native drop proposal.
 */
- (UIDropProposal*)dropInteraction:(UIDropInteraction*)interaction
                  sessionDidUpdate:(id<UIDropSession>)session {
    static_cast<void>(interaction);
    static_cast<void>(session);
    return [[UIDropProposal alloc] initWithDropOperation:UIDropOperationCopy];
}

/**
 * @brief Resolve the preferred representation and invoke the host completion on the main queue.
 * @param interaction UIKit destination interaction.
 * @param session Borrowed accepted drop session.
 */
- (void)dropInteraction:(UIDropInteraction*)interaction performDrop:(id<UIDropSession>)session {
    using namespace XOS::Clipboard;
    const CGPoint position = [session locationInView:interaction.view];
    for (NSString* type in DropTypes()) {
        for (UIDragItem* item in session.items) {
            NSItemProvider* provider = item.itemProvider;
            if (![provider hasItemConformingToTypeIdentifier:type]) {
                continue;
            }
            const auto mime    = MimeType(type);
            const auto handler = handler_;
            [provider
                loadDataRepresentationForTypeIdentifier:type
                                      completionHandler:^(NSData* bytes, NSError* error) {
                                        dispatch_async(dispatch_get_main_queue(), ^{
                                          try {
                                              if (error || !bytes) {
                                                  handler(
                                                      ReadResult::Failure(std::make_error_code(
                                                          std::errc::io_error)),
                                                      position);
                                                  return;
                                              }
                                              Data data;
                                              if (const auto status = data.Set(
                                                      mime,
                                                      {static_cast<const std::byte*>(bytes.bytes),
                                                       bytes.length})) {
                                                  handler(ReadResult::Failure(status), position);
                                              } else {
                                                  handler(
                                                      ReadResult::Success(std::move(data)),
                                                      position);
                                              }
                                          } catch (...) {
                                              // Keep C++ application exceptions out of the UIKit
                                              // event loop.
                                          }
                                        });
                                      }];
            return;
        }
    }
}

@end

namespace XOS::Clipboard {

/**
 * @brief Prepare native lazy representations and enable a source interaction on the view.
 * @param view Borrowed host view.
 * @param data Portable data copied into the item provider.
 * @return Source interaction or nil when the host cannot offer a standard type.
 */
UIDragInteraction* RegisterDragSource(UIView* view, const Data& data) {
    if (!view || !NSThread.isMainThread) {
        return nil;
    }
    NSItemProvider* provider = [[NSItemProvider alloc] init];
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        NSString* type = NativeType(mime);
        if (!type) {
            continue;
        }
        NSData* payload = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        [provider
            registerDataRepresentationForTypeIdentifier:type
                                             visibility:NSItemProviderRepresentationVisibilityAll
                                            loadHandler:^NSProgress*(
                                                void (^completion)(NSData*, NSError*)) {
                                              completion(payload, nil);
                                              return nil;
                                            }];
    }
    if (provider.registeredTypeIdentifiers.count == 0) {
        return nil;
    }
    NXRClipboardInteractionDelegate* delegate = [[NXRClipboardInteractionDelegate alloc] init];
    delegate->provider_                       = provider;
    UIDragInteraction* interaction = [[UIDragInteraction alloc] initWithDelegate:delegate];
    interaction.enabled            = YES;
    objc_setAssociatedObject(
        interaction, &kDelegateKey, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [view addInteraction:interaction];
    return interaction;
}

/**
 * @brief Attach a native drop interaction that forwards supported types to C++.
 * @param view Borrowed host view.
 * @param handler Application callback moved into the delegate.
 * @return Drop target interaction, retained until the view removes it.
 */
UIDropInteraction* RegisterDropTarget(UIView* view, DropHandler handler) {
    if (!view || !NSThread.isMainThread || !handler) {
        return nil;
    }
    NXRClipboardInteractionDelegate* delegate = [[NXRClipboardInteractionDelegate alloc] init];
    delegate->handler_                        = std::move(handler);
    UIDropInteraction* interaction = [[UIDropInteraction alloc] initWithDelegate:delegate];
    objc_setAssociatedObject(
        interaction, &kDelegateKey, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [view addInteraction:interaction];
    return interaction;
}

}  // namespace XOS::Clipboard
