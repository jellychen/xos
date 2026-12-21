/**
 * @file appkit-accessibility-rows.h
 * @brief Provides a lazy, immutable native accessibility row array.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_ACCESSIBILITY_ROWS_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_ACCESSIBILITY_ROWS_H

#import <Foundation/Foundation.h>

namespace XOS::UI::Detail {

/**
 * @brief Create a native array that constructs only the requested logical row objects.
 * @param count Logical snapshot size.
 * @param resolve Callback that always returns a handle for an in-bounds index.
 * @return Immutable array without an allocation for each available index.
 */
NSArray* MakeAccessibilityRows(NSUInteger count, id (^resolve)(NSUInteger));

}

#endif
