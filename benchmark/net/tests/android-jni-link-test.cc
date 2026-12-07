#include "../../../components/net/net.h"
#include "../../../components/net/protocol/dns/android/dns-runtime.h"

/** @brief Exercise the static archives through the same shared-library link used by Android apps. */
extern "C" JNIEXPORT jboolean JNICALL Java_net_test_Smoke_initialize(
    JNIEnv* environment, jclass, jobject connectivityManager) {
    try {
        Net::InitializeAndroidDns(*environment, connectivityManager);
        Net::HttpDownloader downloader;
        return JNI_TRUE;
    } catch (...) {
        return JNI_FALSE;
    }
}
