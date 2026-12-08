/**
 * @file smoke-jni.cc
 * @brief Verifies an Android VpnService descriptor through the installed C++ interface.
 */

#include "../udp-probe.h"

#include <chrono>
#include <exception>
#include <string>

#include <jni.h>

/**
 * @brief Adopt a descriptor detached from the Android VPN service and verify native packet I/O.
 * @param env JNI environment for returning a diagnostic string.
 * @param serviceClass Calling Java class, unused by this function.
 * @param descriptor Owned, detached TUN descriptor delivered by the service.
 * @return Null on success, or a Java string containing the failure category and code.
 */
extern "C" JNIEXPORT jstring JNICALL Java_org_xos_netproxy_smoke_SmokeVpnService_VerifyDescriptor(
    JNIEnv* env,
    jclass  serviceClass,
    jint    descriptor) {
    static_cast<void>(serviceClass);
    try {
        auto device =
            XOS::NetProxy::AsyncVirtualNetwork::AdoptDescriptor(descriptor, "Android VPN");
        const auto result =
            device ? XOS::NetProxy::Benchmark::ReflectUdpProbe(
                         device.GetValue(), XOS::Common::Deadline::After(std::chrono::seconds(5)))
                   : XOS::NetProxy::Result<void>::Failure(device.GetError());
        if (result) {
            return nullptr;
        }
        const auto error   = result.GetError();
        const auto message = std::string(error.category().name()) + ":" +
                             std::to_string(error.value()) + " " + error.message();
        return env->NewStringUTF(message.c_str());
    } catch (const std::exception&) {
        return env->NewStringUTF("native exception during the VPN packet probe");
    }
}
