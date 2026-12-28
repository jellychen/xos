/**
 * @file kernel.cc
 * @brief Implement kernel operations for a recorded program.
 */

#include "kernel.h"

#include "recording.h"

namespace XOS::Parallix {

/**
 * @brief Freeze one graph with a scoped recorder shared by all builder types.
 * @param body Synchronous callback borrowing the original callable.
 * @param options Per-kernel recording and optimization policy.
 * @return Independent graph including all binding names and instructions.
 * @throws std::logic_error For invalid graphs. Builder exceptions propagate.
 */
Kernel Kernel::Record(const std::function<void()>& body, KernelOptions options) {
    /*
     * The stack guard restores nested builders on all exits.
     */
    Detail::Recording recording(options.math_, options.block_size_);
    body();
    return recording.Finish(options.optimize_);
}

/**
 * @brief Declare a writable array in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the writable array.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Buffer(std::string_view name) {
    return Detail::Recording::Current().Bind(Op::BUFFER, name);
}

/**
 * @brief Declare a read-only array in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the read-only array.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Input(std::string_view name) {
    return Detail::Recording::Current().Bind(Op::INPUT, name);
}

/**
 * @brief Declare a floating launch parameter in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the floating launch parameter.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Param(std::string_view name) {
    return Detail::Recording::Current().Bind(Op::PARAM, name);
}

/**
 * @brief Record a guarded region.
 * @param condition Runtime predicate.
 * @param body Synchronous builder for the true branch.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void If(Value condition, const std::function<void()>& body) {
    Detail::Recording::Current().Region(Op::IF, {&condition, 1}, [&](Value) { body(); });
}

/**
 * @brief Record a loop over all logical indices.
 * @param body Synchronous loop builder receiving a scoped u32 induction value.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void ForEach(const std::function<void(Value)>& body) {
    Detail::Recording::Current().Region(Op::LOOP, {}, body);
}

/**
 * @brief Check and record an extension without assuming any backend implements it.
 * @param operation Concrete signature, copied on registration.
 * @param arguments Borrowed typed operands.
 * @return One handle per output, valid in the current scope.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
std::vector<Value> Call(const Operator& operation, std::span<const Value> arguments) {
    return Detail::Recording::Current().Invoke(operation, arguments);
}

/**
 * @brief Record a loop whose condition is recomputed before each iteration.
 * @param condition Synchronous builder returning a boolean.
 * @param body Synchronous builder for one iteration. The caller must ensure progress.
 * @throws std::logic_error For an invalid predicate or scope.
 */
void While(const std::function<Value()>& condition, const std::function<void()>& body) {
    auto& context = Detail::Recording::Current();
    context.Region(Op::WHILE, {}, [&](Value) {
        context.TestRegion(condition());
        body();
    });
}

/**
 * @brief Declare an opaque binding for a library operation.
 * @param name Unique binding name copied into the graph.
 * @param type Library type key, for example bvh or tile<f32,16,16>.
 * @return A handle accepted by matching extension signatures.
 * @throws std::logic_error For an invalid type, scope or binding name.
 */
Value Resource(std::string_view name, std::string_view type) {
    if (type.empty() || type == "void" || type == "bool" || type == "u32" || type == "f32") {
        throw std::logic_error("Expected an opaque resource type");
    }
    return Detail::Recording::Current().Bind(Op::RESOURCE, name, type);
}

}  // namespace XOS::Parallix
