/**
 * @file android.cc
 * @brief Checks the installed Android archive in a JNI shared library.
 */

#include <os/os.h>

#include <jni.h>

/**
 * @brief Connect the process VM and verify the native provider can resolve the platform.
 * @param vm VM loading this test library.
 * @return JNI version or an initialization error.
 */
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    XOS::OS::SetAndroidJavaVM(vm);
    return XOS::OS::GetSystemName() ? JNI_VERSION_1_6 : JNI_ERR;
}

/**
 * @brief Release the test library's VM registration.
 */
extern "C" JNIEXPORT void JNICALL JNI_OnUnload(JavaVM*, void*) {
    XOS::OS::SetAndroidJavaVM(nullptr);
}
