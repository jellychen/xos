/**
 * @file host-probe.cc
 * @brief Invokes the event-loop regression from the Java Activity's UI thread.
 */

#include "../host-event-looper-probe.h"

#include <android/log.h>
#include <android/looper.h>
#include <jni.h>

namespace {

using namespace XOS::Common;

/** @brief Probe owned by the Activity thread. */
thread_local std::unique_ptr<EventLooper> looper;

}  // namespace

/**
 * @brief Attach to the existing Java UI looper and start the Common wakeup workload.
 */
extern "C" JNIEXPORT void JNICALL Java_io_xos_eventlooper_HostActivity_startProbe(JNIEnv*, jclass) {
    CHECK(ALooper_forThread() && !looper);
    auto attached = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(attached);
    looper = std::move(attached.GetValue());
    Tests::StartHostEventLooperProbe(*looper, [] {
        __android_log_write(ANDROID_LOG_INFO, "CommonHost", "ANDROID_UI_HOST_PASSED");
    });
}

/**
 * @brief Remove the native callback before the Activity goes away.
 */
extern "C" JNIEXPORT void JNICALL Java_io_xos_eventlooper_HostActivity_stopProbe(JNIEnv*, jclass) {
    looper.reset();
}
