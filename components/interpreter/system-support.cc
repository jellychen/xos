/**
 * @file system-support.cc
 * @brief Reports the JavaScript interpreter capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Interpreter {

/**
 * @brief Identify the backend actually linked into this library.
 * @return Configured backend, or Backend::UNSUPPORTED in an inactive build.
 */
Backend GetBackend() noexcept {
#if XOS_INTERPRETER_HAS_QUICKJS
    return Backend::QUICKJS;
#elif XOS_INTERPRETER_HAS_V8
    return Backend::V8;
#else
    return Backend::UNSUPPORTED;
#endif
}

/**
 * @brief Check bytecode support without allocating a context or invoking an engine.
 * @return True for the bundled and external QuickJS implementations.
 */
bool SupportsBytecode() noexcept {
    return GetBackend() == Backend::QUICKJS;
}

/**
 * @brief Report whether an engine buffer can be retained without copying its contents.
 * @return True for V8 and the bundled QuickJS with shared storage ownership.
 */
bool SupportsBufferAccess() noexcept {
#if XOS_INTERPRETER_HAS_V8 || defined(XOS_QUICKJS_BUNDLED)
    return true;
#else
    return false;
#endif
}

/**
 * @brief Check support for external storage without initializing an engine.
 * @return True for V8 without its memory sandbox and the bundled QuickJS with safe transfer.
 */
bool SupportsSharedBuffer() noexcept {
#if (XOS_INTERPRETER_HAS_V8 && !defined(V8_ENABLE_SANDBOX)) || defined(XOS_QUICKJS_BUNDLED)
    return true;
#else
    return false;
#endif
}

/**
 * @brief Report the current system and build's JavaScript interpreter support.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return GetBackend() == Backend::UNSUPPORTED ? SystemSupport::UNSUPPORTED
                                                : SystemSupport::SUPPORTED;
}

}  // namespace XOS::Interpreter
