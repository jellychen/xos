/**
 * @file android-host.h
 * @brief Registers an Android application's context for its native Bluetooth clients.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_ANDROID_ANDROID_HOST_H
#define XOS_IO_BLUETOOTH_BACKEND_ANDROID_ANDROID_HOST_H

#include "../../result.h"

#include <jni.h>

namespace XOS::Bluetooth {

/**
 * @brief Installs the Android Bluetooth host using this application's Java class loader.
 * @param env JNI environment of the calling application thread.
 * @param context A non-null Android Context with an application context.
 * @return Success once the host is registered, or an error if it is missing or invalid.
 * @details Call this from Java through JNI before initiating a Bluetooth operation.
 * The application context is retained for the lifetime of the process.
 */
[[nodiscard]] Action InitializeAndroidBluetooth(JNIEnv* env, jobject context);

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_BACKEND_ANDROID_ANDROID_HOST_H
