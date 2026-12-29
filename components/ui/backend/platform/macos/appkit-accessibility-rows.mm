/**
 * @file appkit-accessibility-rows.mm
 * @brief Implements lazy reads of an immutable accessibility list snapshot.
 */

#include "appkit-accessibility-rows.h"

/**
 * @brief Supplies NSArray primitives without materializing the logical model.
 */
@interface NXRAccessibilityRows : NSArray {
@public

    /**
     * @brief Count of slots in the captured logical model.
     */
    NSUInteger count_;

    /**
     * @brief Resolver that creates or reuses native identities on demand.
     */
    id (^resolve_)(NSUInteger);
}
@end

@implementation NXRAccessibilityRows

/**
 * @brief Report the snapshot count without reading row data.
 * @return Count of addressable logical rows.
 */
- (NSUInteger)count {
    return count_;
}

/**
 * @brief Resolve the one indexed row requested by Foundation.
 * @param index Absolute position in the snapshot.
 * @return Native row handle. Out-of-bounds access raises an NSRangeException.
 */
- (id)objectAtIndex:(NSUInteger)index {
    if (index >= count_) {
        [NSException raise:NSRangeException
                    format:@"Accessibility row index %lu outside %lu rows",
                           (unsigned long)index,
                           (unsigned long)count_];
    }
    return resolve_(index);
}

/**
 * @brief Keep an immutable snapshot lazy when an AppKit accessor copies it.
 * @param zone Optional allocation zone supplied by Foundation.
 * @return The same immutable array.
 */
- (id)copyWithZone:(NSZone*)zone {
    static_cast<void>(zone);
    return self;
}

@end

namespace XOS::UI::Detail {

/**
 * @brief Store the snapshot extent and resolver together.
 * @param count Number of rows at enumeration time.
 * @param resolve Callback returning a native identity for one logical index.
 * @return Lazy immutable NSArray.
 */
NSArray* MakeAccessibilityRows(NSUInteger count, id (^resolve)(NSUInteger)) {
    auto* rows     = [[NXRAccessibilityRows alloc] init];
    rows->count_   = count;
    rows->resolve_ = [resolve copy];
    return rows;
}

}
