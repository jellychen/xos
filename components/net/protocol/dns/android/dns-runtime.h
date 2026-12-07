/**
 * @file dns-runtime.h
 * @brief Registers Android network services with the asynchronous DNS resolver.
 */

#ifndef NXR_NET_PROTOCOL_DNS_ANDROID_DNS_RUNTIME_H
#define NXR_NET_PROTOCOL_DNS_ANDROID_DNS_RUNTIME_H

#include <jni.h>

namespace Net {

/**
 * @brief Initialize DNS for the current Android process before creating any Net clients.
 * @param environment JNI environment for the current thread.
 * @param connectivityManager Android ConnectivityManager from the application context.
 * @throws Error If the resolver cannot use the supplied JVM or service.
 * @throws std::invalid_argument If no service was supplied.
 */
void InitializeAndroidDns(JNIEnv& environment, jobject connectivityManager);

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DNS_ANDROID_DNS_RUNTIME_H
