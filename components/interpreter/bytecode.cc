/**
 * @file bytecode.cc
 * @brief Portable entry points for QuickJS global scripts in memory and on disk.
 */

#include "interpreter.h"

#if XOS_INTERPRETER_HAS_QUICKJS
#include "runtime.h"
#endif

namespace XOS::Interpreter {

#if XOS_INTERPRETER_HAS_QUICKJS

/**
 * @brief Compile a global script without executing it.
 * @param script UTF-8 JavaScript source.
 * @param output Owned bytes replaced on success.
 * @param sourceName Name retained for runtime diagnostics.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error For compilation or serialization errors.
 */
SystemSupport Interpreter::CompileBytecode(
    std::string_view script,
    Bytecode&        output,
    std::string_view sourceName) {
    output = runtime_->CompileBytecode(script, sourceName);
    return SystemSupport::SUPPORTED;
}

/**
 * @brief Compile a source file and preserve its path for diagnostics.
 * @param path Native path of a UTF-8 script.
 * @param output Receives the compiled global script on success.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error If reading or compilation fails.
 */
SystemSupport Interpreter::CompileBytecodeFile(
    const std::filesystem::path& path,
    Bytecode&                    output) {
    /**
     * @brief Owned source with a UTF-8 diagnostic name derived from the native path.
     */
    const auto [source, name] = ReadScriptFile(path);
    return CompileBytecode(source, output, name);
}

/**
 * @brief Load a trusted, version-matched script into this context without running it.
 * @param bytes Bytecode borrowed for the duration of this call.
 * @param program Receives a callable script on success. Use program->Call<T>() to run it.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error For invalid bytecode.
 */
SystemSupport Interpreter::LoadBytecode(
    std::span<const std::byte> bytes,
    std::optional<Object>&     program) {
    program = runtime_->LoadBytecode(bytes);
    return SystemSupport::SUPPORTED;
}

/**
 * @brief Load trusted bytecode from a regular file for repeated calls in this context.
 * @param path Native path of the version-matched script binary.
 * @param program Receives the retained callable on success.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error If reading or decoding fails.
 */
SystemSupport Interpreter::LoadBytecodeFile(
    const std::filesystem::path& path,
    std::optional<Object>&       program) {
    /**
     * @brief Keep the binary string alive for the borrowed byte span.
     */
    const auto file = ReadScriptFile(path);
    return LoadBytecode(std::as_bytes(std::span(file.first)), program);
}

/**
 * @brief Load and execute trusted bytecode in one operation.
 * @param bytes Serialized global script from the same QuickJS version.
 * @param result Optional output. Omitting it skips conversion of the completion value.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error If decoding or execution fails.
 */
SystemSupport Interpreter::RunBytecode(std::span<const std::byte> bytes, Value* result) {
    runtime_->RunBytecode(bytes, result);
    return SystemSupport::SUPPORTED;
}

/**
 * @brief Load and execute trusted bytecode from a regular file.
 * @param path Native path of the version-matched script binary.
 * @param result Optional output. Omit to execute only for side effects.
 * @return SUPPORTED on success or UNSUPPORTED on V8.
 * @throws std::runtime_error If reading, decoding or execution fails.
 */
SystemSupport Interpreter::RunBytecodeFile(const std::filesystem::path& path, Value* result) {
    /**
     * @brief Keep the binary string alive until execution finishes.
     */
    const auto file = ReadScriptFile(path);
    return RunBytecode(std::as_bytes(std::span(file.first)), result);
}

#else

/**
 * @brief V8 has no portable QuickJS serializer.
 * @param script Ignored on V8.
 * @param output Output left unchanged.
 * @param sourceName Ignored on V8.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::CompileBytecode(
    [[maybe_unused]] std::string_view script,
    [[maybe_unused]] Bytecode&        output,
    [[maybe_unused]] std::string_view sourceName) {
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Decline compilation before touching the filesystem.
 * @param path Ignored on V8.
 * @param output Output left unchanged.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::CompileBytecodeFile(
    [[maybe_unused]] const std::filesystem::path& path,
    [[maybe_unused]] Bytecode&                    output) {
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Report unavailable bytecode loading.
 * @param bytes Ignored on V8.
 * @param program Output left unchanged.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::LoadBytecode(
    [[maybe_unused]] std::span<const std::byte> bytes,
    [[maybe_unused]] std::optional<Object>&     program) {
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Report unavailable file loading.
 * @param path Ignored on V8.
 * @param program Output left unchanged.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::LoadBytecodeFile(
    [[maybe_unused]] const std::filesystem::path& path,
    [[maybe_unused]] std::optional<Object>&       program) {
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Report unavailable bytecode execution.
 * @param bytes Ignored on V8.
 * @param result Output left unchanged.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::RunBytecode(
    [[maybe_unused]] std::span<const std::byte> bytes,
    [[maybe_unused]] Value*                     result) {
    return SystemSupport::UNSUPPORTED;
}

/**
 * @brief Report unavailable file execution.
 * @param path Ignored on V8.
 * @param result Output left unchanged.
 * @return UNSUPPORTED without allocating an engine resource or accessing the filesystem.
 */
SystemSupport Interpreter::RunBytecodeFile(
    [[maybe_unused]] const std::filesystem::path& path,
    [[maybe_unused]] Value*                       result) {
    return SystemSupport::UNSUPPORTED;
}

#endif

}  // namespace XOS::Interpreter
