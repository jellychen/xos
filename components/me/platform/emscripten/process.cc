/**
 * @file process.cc
 * @brief Reads the Emscripten runtime argument list without inspecting the host process.
 */

#include "../../me.h"

#include <emscripten/emscripten.h>

namespace XOS::Me {

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * Copy the launcher's program and argument strings in order. Shell and
     * browser hosts can omit the launcher configuration entirely.
     */
    const int count = EM_ASM_INT({
        return typeof arguments_ == 'undefined' || typeof thisProgram == 'undefined'
                   ? -1
                   : arguments_.length;
    });
    if (count < 0) {
        return std::nullopt;
    }
    Arguments result;
    for (int index = 0; index <= count; ++index) {
        /*
         * The launcher owns the JS strings. Copy directly into the result's storage.
         */
        const int bytes =
            EM_ASM_INT({ return lengthBytesUTF8($0 ? arguments_[$0 - 1] : thisProgram); }, index);
        if (bytes < 0) {
            return std::nullopt;
        }
        auto& text = result.emplace_back(bytes, '\0');
        EM_ASM(
            { stringToUTF8($0 ? arguments_[$0 - 1] : thisProgram, $1, $2); },
            index,
            text.data(),
            text.size() + 1);
    }
    return result;
}

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept {
    /*
     * The browser monotonic clock includes sleeping and cannot measure process CPU time.
     */
    return std::nullopt;
}

}  // namespace XOS::Me
