/**
 * @file jni-scope.h
 * @brief Manages attachment and local references on native Android threads.
 */

#ifndef NXR_PLATFORM_BACKEND_ANDROID_JNI_SCOPE_H
#define NXR_PLATFORM_BACKEND_ANDROID_JNI_SCOPE_H

#include <jni.h>

namespace XOS::Platform::Internal {

/**
 * @brief Attaches a native worker to the VM and bounds its local JNI references.
 */
class JniScope final {
public:

    /**
     * @brief Obtains the calling thread’s JNI environment and starts a local reference frame.
     * @param vm Java VM owned by the Android host.
     */
    explicit JniScope(JavaVM* vm) : vm_(vm) {
        if (!vm_) {
            return;
        }
        void*      current = nullptr;
        const auto state   = vm_->GetEnv(&current, JNI_VERSION_1_6);
        if (state == JNI_OK) {
            env_ = static_cast<JNIEnv*>(current);
        } else if (state == JNI_EDETACHED && vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
            attached_ = true;
        }
        if (env_ && env_->PushLocalFrame(8) == JNI_OK) {
            frame_ = true;
        } else if (env_) {
            env_->ExceptionClear();
        }
    }

    /**
     * @brief Pops the reference frame and detaches a thread attached by this scope.
     */
    ~JniScope() {
        if (frame_) {
            env_->PopLocalFrame(nullptr);
        }
        if (attached_) {
            vm_->DetachCurrentThread();
        }
    }

    /**
     * @brief Provides JNI access when the local reference frame is active.
     * @return Borrowed environment or null if the frame could not be created.
     */
    JNIEnv* Local() const {
        return frame_ ? env_ : nullptr;
    }

    /**
     * @brief Provides the attached thread environment even without a local frame.
     * @return Borrowed environment or null if attachment failed.
     */
    JNIEnv* Env() const {
        return env_;
    }

private:

    JavaVM* vm_;
    JNIEnv* env_      = nullptr;
    bool    attached_ = false;
    bool    frame_    = false;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_ANDROID_JNI_SCOPE_H
