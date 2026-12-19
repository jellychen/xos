/**
 * @file memory-stats.h
 * @brief Reports memory recorded by the engine for one interpreter.
 */

#ifndef COMPONENTS_INTERPRETER_MEMORY_STATS_H
#define COMPONENTS_INTERPRETER_MEMORY_STATS_H

#include <cstddef>

namespace XOS::Interpreter {

/**
 * @brief Shared runtime heap statistics and native binding counts for the current context.
 */
struct MemoryStats {
    /**
     * @brief Bytes occupied by allocated objects on the engine heap.
     */
    std::size_t used_heap_bytes_ = 0;

    /**
     * @brief Total heap footprint in bytes. QuickJS reports the larger of its logical
     *          estimate including external buffers and its allocator counter.
     */
    std::size_t total_heap_bytes_ = 0;

    /**
     * @brief Physical bytes reported for the V8 heap.
     */
    std::size_t physical_heap_bytes_ = 0;

    /**
     * @brief Maximum heap size in bytes, or zero when unlimited.
     */
    std::size_t heap_limit_bytes_ = 0;

    /**
     * @brief External bytes accounted by V8, including ArrayBuffer backing storage.
     */
    std::size_t external_bytes_ = 0;

    /**
     * @brief Bytes allocated through the engine allocator.
     */
    std::size_t malloced_bytes_ = 0;

    /**
     * @brief Peak native malloc bytes recorded by the engine.
     */
    std::size_t peak_malloced_bytes_ = 0;

    /**
     * @brief Bytes occupied by active persistent handles as reported by V8.
     */
    std::size_t used_global_handles_bytes_ = 0;

    /**
     * @brief Bytes reserved for V8 persistent handles.
     */
    std::size_t total_global_handles_bytes_ = 0;

    /**
     * @brief Number of live native engine contexts.
     */
    std::size_t native_contexts_ = 0;

    /**
     * @brief Number of detached contexts that V8 has yet to collect.
     */
    std::size_t detached_contexts_ = 0;

    /**
     * @brief Number of persistent object records currently retained in this context.
     */
    std::size_t retained_object_handles_ = 0;

    /**
     * @brief Number of native instances associated with live wrappers in this context.
     */
    std::size_t native_instances_ = 0;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_MEMORY_STATS_H
