/**
 * @file unsupported.cc
 * @brief Reports unavailable JavaScript extensions without accessing the runtime or log sink.
 */

#include "interpreter-binding.h"
#include "performance/performance.h"

namespace XOS::InterpreterBinding {

/**
 * @brief Decline installation when no interpreter backend was compiled.
 * @param interpreter Unused context.
 * @param consoleSink Unused output callback released on return.
 * @return UNSUPPORTED.
 */
SystemSupport InstallAll(Interpreter::Interpreter& interpreter, Console::Sink consoleSink) {
    static_cast<void>(interpreter);
    static_cast<void>(consoleSink);
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Decline console installation without retaining a callback.
 * @param interpreter Unused context.
 * @param sink Unused output callback released on return.
 * @return UNSUPPORTED.
 */
SystemSupport Console::Install(Interpreter::Interpreter& interpreter, Sink sink) {
    static_cast<void>(interpreter);
    static_cast<void>(sink);
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Decline clock installation without sampling either clock.
 * @param interpreter Unused context.
 * @return UNSUPPORTED.
 */
SystemSupport Performance::Install(Interpreter::Interpreter& interpreter) {
    static_cast<void>(interpreter);
    return SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::InterpreterBinding
