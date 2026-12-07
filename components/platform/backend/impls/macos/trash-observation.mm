/**
 * @file trash-observation.mm
 * @brief Bridges macOS trash notifications to the status worker.
 */

#include "observation.h"

#import <Foundation/Foundation.h>

#include <fcntl.h>
#include <unistd.h>

namespace XOS::Platform::Internal {

/**
 * @brief Keeps the vnode dispatch source active for one subscription.
 */
struct MacTrashObservation {
    dispatch_source_t source_;

    /**
     * @brief Takes ownership of the active vnode dispatch source.
     * @param source Input resource used by this operation.
     */
    explicit MacTrashObservation(dispatch_source_t source) : source_(source) {
    }

    /**
     * @brief Cancels the source so its cancel handler closes the descriptor.
     */
    ~MacTrashObservation() {
        dispatch_source_cancel(source_);
    }
};

/**
 * @brief Observes changes to the user’s trash directory.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacTrash(SignalStatus signal) {
    NSFileManager* files = NSFileManager.defaultManager;
    NSURL*         url   = [files URLForDirectory:NSTrashDirectory
                               inDomain:NSUserDomainMask
                      appropriateForURL:nil
                                 create:NO
                                  error:nullptr];
    if (!url.fileSystemRepresentation) {
        return {};
    }
    const int directory = open(url.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC);
    if (directory == -1) {
        return {};
    }
    dispatch_source_t source = dispatch_source_create(
        DISPATCH_SOURCE_TYPE_VNODE,
        directory,
        DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME |
            DISPATCH_VNODE_ATTRIB | DISPATCH_VNODE_REVOKE,
        dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    if (!source) {
        close(directory);
        return {};
    }
    dispatch_source_set_cancel_handler(source, ^{
      close(directory);
    });
    const auto kInvalidateMask =
        DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_REVOKE;
    // Capture the source weakly; the source retains its handler.
    __weak dispatch_source_t weak = source;
    dispatch_source_set_event_handler(source, ^{
      dispatch_source_t current = weak;
      if (current && (dispatch_source_get_data(current) & kInvalidateMask)) {
          signal(StatusSignal::SOURCE_LOST);
      } else {
          signal(StatusSignal::REFRESH);
      }
    });
    dispatch_resume(source);
    return {ObservationSource::NATIVE, std::make_shared<MacTrashObservation>(source)};
}

}  // namespace XOS::Platform::Internal
