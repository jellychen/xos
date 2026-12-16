/**
 * @file device-key.cc
 * @brief Connects Java-originated Android worker calls to the hardware keystore.
 */

#include "../../device-key.h"

#include <atomic>

#include <jni.h>

namespace {

/**
 * @brief Process-lifetime application VM, bridge class and method published after binding.
 */
std::atomic<JavaVM*> applicationVm{};
jclass               bridge = nullptr;
jmethodID            prove  = nullptr;
}

/**
 * @brief Retains the application class from its own loader during synchronized initialization.
 * @param env Borrowed thread-local Java environment.
 * @param type Application HardwareKey class.
 * @return True once the class and method are available to native code.
 */
extern "C" JNIEXPORT jboolean JNICALL
Java_xos_hardwarecode_HardwareKey_Bind(JNIEnv* env, jclass type) {
    if (applicationVm.load(std::memory_order_acquire)) {
        return JNI_TRUE;
    }

    /*
     * Publish only a complete binding. The Java initializer serializes this registration.
     */
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) {
        return JNI_FALSE;
    }
    prove = env->GetStaticMethodID(type, "Prove", "([BZ)[B");
    if (!prove) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    bridge = static_cast<jclass>(env->NewGlobalRef(type));
    if (!bridge) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    applicationVm.store(vm, std::memory_order_release);
    return JNI_TRUE;
}

namespace XOS::HardwareCode::Detail {

/**
 * @brief Invokes the application keystore on an attached Android worker thread.
 * @param scope Permanent product digest.
 * @param enroll Allow generation only during explicit enrollment.
 * @return Proven public-key digest or no value on missing binding, hardware or JNI failure.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    /*
     * Do not attach an unowned thread or discard a pending application exception.
     */
    auto* vm      = applicationVm.load(std::memory_order_acquire);
    void* current = nullptr;
    if (!vm || vm->GetEnv(&current, JNI_VERSION_1_6) != JNI_OK) {
        return {};
    }

    /*
     * Release both byte arrays with one local frame, including on Java exceptions.
     */
    auto* env = static_cast<JNIEnv*>(current);
    if (env->ExceptionCheck()) {
        return {};
    }
    if (env->PushLocalFrame(2) != JNI_OK) {
        env->ExceptionClear();
        return {};
    }

    /*
     * The bridge never exports a private key or accepts a caller-supplied challenge.
     */
    std::optional<Code> result;
    auto                bytes = env->NewByteArray(32);
    if (bytes) {
        env->SetByteArrayRegion(bytes, 0, 32, reinterpret_cast<const jbyte*>(scope.data()));
        if (!env->ExceptionCheck()) {
            /*
             * A failed proof is represented by a null byte array.
             */
            auto digest = static_cast<jbyteArray>(
                env->CallStaticObjectMethod(bridge, prove, bytes, enroll ? JNI_TRUE : JNI_FALSE));
            if (!env->ExceptionCheck() && digest && env->GetArrayLength(digest) == 32) {
                env->GetByteArrayRegion(
                    digest, 0, 32, reinterpret_cast<jbyte*>(result.emplace().data()));
            }
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        result.reset();
    }
    env->PopLocalFrame(nullptr);
    return result;
}
}
