/**
 * @file dns-runtime.cc
 * @brief Configures c-ares DNS discovery through Android ConnectivityManager.
 */

#include "dns-runtime.h"
#include "../../../core/curl-support.h"
#include "../../../core/error.h"

#include <ares.h>

#include <mutex>

namespace Net {

/**
 * @brief Register Android network services with the c-ares instance used by libcurl.
 * @param environment JNI environment for the current thread.
 * @param connectivityManager Borrowed Android ConnectivityManager object.
 * @throws Error If resolver setup fails.
 * @throws std::invalid_argument If the service is null.
 */
void InitializeAndroidDns(JNIEnv& environment, jobject connectivityManager) {
    if (!connectivityManager) {
        throw std::invalid_argument("Android DNS requires a ConnectivityManager");
    }
    static std::once_flag initialized;
    std::call_once(initialized, [&] {
        Detail::InitializeCurl();
        if (!curl_version_info(CURLVERSION_NOW)->ares) {
            throw Error(ErrorKind::TRANSPORT, "Android DNS setup requires libcurl with c-ares");
        }
        JavaVM* vm = nullptr;
        if (environment.GetJavaVM(&vm) != JNI_OK || !vm) {
            throw Error(ErrorKind::TRANSPORT, "Could not obtain the Android Java VM");
        }
        ares_library_init_jvm(vm);
        if (const auto status = ares_library_init_android(connectivityManager);
            status != ARES_SUCCESS) {
            throw Error(ErrorKind::TRANSPORT, ares_strerror(status));
        }
    });
}

}  // namespace Net
