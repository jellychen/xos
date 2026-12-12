/**
 * @file retired.h
 * @brief Keeps native finalization outside the QuickJS collector.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_RETIRED_H
#define COMPONENTS_INTERPRETER_QUICKJS_RETIRED_H

namespace XOS::Interpreter::Detail {

/**
 * @brief A native payload ready for destruction at the end of a host operation.
 */
struct QuickJsRetired {
    /**
     * @brief Next payload in the heap-owned retirement list, or null at its end.
     */
    QuickJsRetired* next_ = nullptr;

    /**
     * @brief Type-specific deleter invoked once after QuickJS returns to the host.
     */
    void (*destroy_)(QuickJsRetired*) noexcept;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_RETIRED_H
