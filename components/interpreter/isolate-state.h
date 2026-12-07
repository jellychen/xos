/**
 * @file isolate-state.h
 * @brief Owns the V8 heap shared by one or more interpreter contexts.
 */

#ifndef COMPONENTS_INTERPRETER_ISOLATE_STATE_H
#define COMPONENTS_INTERPRETER_ISOLATE_STATE_H

#include <v8.h>

#include <cstddef>
#include <memory>

namespace XOS::Interpreter::Inspector {
class Session;
}

namespace XOS::Interpreter::Detail {

class Runtime;

/**
 * @brief Shares an isolate and its pending native releases across sibling contexts.
 */
class IsolateState final {
public:

    /**
     * @brief Start an independent isolate on the calling thread.
     * @throws std::runtime_error If V8 initialization or isolate creation fails.
     */
    IsolateState();

    /**
     * @brief Dispose the isolate and its allocator after the last context closes.
     */
    ~IsolateState();

private:

    friend class Runtime;
    friend class Inspector::Session;
    friend struct ContextScope;

    /**
     * @brief Allocator retained until after V8 has disposed of its ArrayBuffers.
     */
    std::unique_ptr<v8::ArrayBuffer::Allocator> allocator_;

    /**
     * @brief Heap and engine state owned by the active interpreter contexts.
     */
    v8::Isolate* isolate_ = nullptr;

    /**
     * @brief Contexts with native resources ready to release outside GC.
     */
    Runtime* pending_releases_ = nullptr;

    /**
     * @brief Active context scopes across all siblings on the isolate's thread.
     */
    std::size_t scope_depth_ = 0;

    /**
     * @brief Guards against recursively draining while native destructors reenter.
     */
    bool draining_ = false;

    /**
     * @brief Single optional inspector attached to this V8 isolate.
     */
    Inspector::Session* inspector_ = nullptr;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_ISOLATE_STATE_H
