/**
 * @file model.h
 * @brief Provides ONNX model I/O, validation and graph transformations.
 */

#ifndef XOS_ONNX_MODEL_H
#define XOS_ONNX_MODEL_H

#include "error.h"

#include <onnx/defs/shape_inference.h>
#include <onnx/onnx_pb.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Onnx {

/**
 * @brief Native, owning ONNX protobuf. All graph fields and protobuf operations are accessible.
 */
using Model = ONNX_NAMESPACE::ModelProto;

/**
 * @brief Upstream controls for type checking, strict inference and shape data propagation.
 */
using ShapeInferenceOptions = ONNX_NAMESPACE::ShapeInferenceOptions;

/**
 * @brief Loads a binary ONNX protobuf from disk.
 * @param path Path to the model file. References to external weights remain in the protobuf.
 * @return The parsed model, ready for inspection, editing or validation.
 * @throws std::invalid_argument If the path is empty or has a NUL.
 * @throws std::runtime_error If the file cannot be opened or parsed.
 */
[[nodiscard]] Model LoadModel(const std::filesystem::path& path);

/**
 * @brief Parses a binary model held in memory.
 * @param bytes Binary protobuf contents, borrowed for the call.
 * @return The parsed model.
 * @throws std::runtime_error If the protobuf is empty, too large or malformed.
 */
[[nodiscard]] Model ParseModel(std::span<const std::byte> bytes);

/**
 * @brief Parses a binary model held in a string, including embedded NULs.
 * @param bytes Binary protobuf contents, borrowed for the call.
 * @return The parsed model.
 * @throws std::runtime_error If the protobuf is empty, too large or malformed.
 */
[[nodiscard]] Model ParseModel(std::string_view bytes);

/**
 * @brief Parses an ONNX model written in the upstream ONNX text syntax.
 * @param text ONNX model text, borrowed for the call.
 * @return The parsed model, including any fields supplied in the text syntax.
 * @throws std::invalid_argument If the text is empty, malformed or contains a NUL.
 */
[[nodiscard]] Model ParseModelText(std::string_view text);

/**
 * @brief Formats a model with the upstream ONNX text printer.
 * @param model Model to display.
 * @return ONNX text intended for inspection. Use SerializeModel for a lossless interchange.
 */
[[nodiscard]] std::string FormatModelText(const Model& model);

/**
 * @brief Serializes the full ONNX protobuf.
 * @param model Model to serialize. External weights remain separate.
 * @return Owned binary protobuf bytes.
 * @throws std::runtime_error If protobuf serialization fails.
 */
[[nodiscard]] std::string SerializeModel(const Model& model);

/**
 * @brief Writes an ONNX protobuf to a file, replacing its contents.
 * @param model Model to write. Keep any referenced weight files relative to the new path.
 * @param path Destination file in an existing directory.
 * @throws std::invalid_argument If the path is empty or has a NUL.
 * @throws std::runtime_error If serialization or writing fails. An I/O failure can leave a
 *         partial file.
 */
void SaveModel(const Model& model, const std::filesystem::path& path);

/**
 * @brief Validates a model against the installed ONNX operator schemas.
 * @param model Model to check. Call CheckModelFile for models with external data.
 * @param fullCheck Run strict shape and type inference as part of the check.
 * @param checkCustomDomains Check custom domains against the installed schema registry.
 * @throws std::runtime_error If validation or inference fails.
 */
void CheckModel(const Model& model, bool fullCheck = false, bool checkCustomDomains = false);

/**
 * @brief Validates a file and resolves external weight references from its directory.
 * @param path Model file path.
 * @param fullCheck Run strict shape and type inference as part of the check.
 * @param checkCustomDomains Check custom domains against the installed schema registry.
 * @throws std::invalid_argument If the path is empty or has a NUL.
 * @throws std::runtime_error If loading, validation or inference fails.
 */
void CheckModelFile(
    const std::filesystem::path& path,
    bool                         fullCheck          = false,
    bool                         checkCustomDomains = false);

/**
 * @brief Infers shapes and types using the registered ONNX operator schemas.
 * @param model Original model to copy.
 * @param options Upstream shape inference controls.
 * @return A model with inferred value information and existing graph data.
 * @throws std::runtime_error If shape inference fails.
 */
[[nodiscard]] Model InferModelShapes(
    const Model&                 model,
    const ShapeInferenceOptions& options = ShapeInferenceOptions{});

/**
 * @brief Converts the standard ONNX opset using upstream conversion adapters.
 * @param model Source model.
 * @param targetOpset Desired standard ONNX opset version.
 * @return The converted model.
 * @throws std::runtime_error If an operator or opset transition cannot be converted.
 */
[[nodiscard]] Model ConvertModelOpset(const Model& model, int targetOpset);

/**
 * @brief Expands model-local function calls using upstream ONNX inlining.
 * @param model Source model.
 * @param convertVersions Allow upstream opset conversion when expanding function calls.
 * @return The transformed model.
 * @throws std::runtime_error If a required conversion or expansion fails.
 */
[[nodiscard]] Model InlineModelFunctions(const Model& model, bool convertVersions = false);

/**
 * @brief Loads a binary model with a diagnostic for missing, unreadable or malformed files.
 * @param path Native path to the model.
 * @return The loaded model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryLoadModel(const std::filesystem::path& path);

/**
 * @brief Parses a binary model held in memory.
 * @param bytes Binary protobuf data, including any embedded NULs.
 * @return The parsed model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryParseModel(std::string_view bytes);

/**
 * @brief Parses a binary model from a byte buffer.
 * @param bytes Borrowed binary protobuf data.
 * @return The parsed model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryParseModel(std::span<const std::byte> bytes);

/**
 * @brief Parses an ONNX text model and returns the upstream parser diagnostic on failure.
 * @param text Model text in ONNX syntax.
 * @return The parsed model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryParseModelText(std::string_view text);

/**
 * @brief Serializes a model into owned bytes for storage or in-memory inference.
 * @param model Model to serialize.
 * @return Protobuf bytes or a serialization error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<std::string> TrySerializeModel(const Model& model);

/**
 * @brief Saves a binary model and reports file or serialization errors.
 * @param model Model to save.
 * @param path Destination file in an existing directory.
 * @return Success or an error. Failed writes can leave partial files.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<void> TrySaveModel(const Model& model, const std::filesystem::path& path);

/**
 * @brief Checks an in-memory model against the ONNX operator schemas.
 * @param model Model to validate.
 * @param fullCheck Include strict shape and type inference.
 * @param checkCustomDomains Check custom domains against the schema registry.
 * @return Success or an error with the checker diagnostic.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<void>
TryCheckModel(const Model& model, bool fullCheck = false, bool checkCustomDomains = false);

/**
 * @brief Checks a model file, resolving its external references from the model directory.
 * @param path Native path to the model.
 * @param fullCheck Include strict shape and type inference.
 * @param checkCustomDomains Check custom domains against the schema registry.
 * @return Success or an error with the checker diagnostic.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<void> TryCheckModelFile(
    const std::filesystem::path& path,
    bool                         fullCheck          = false,
    bool                         checkCustomDomains = false);

/**
 * @brief Infers value shapes using the registered ONNX operator schemas.
 * @param model Source model to copy.
 * @param options Upstream shape inference controls.
 * @return A copy with inferred shapes or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryInferModelShapes(
    const Model&                 model,
    const ShapeInferenceOptions& options = ShapeInferenceOptions{});

/**
 * @brief Converts the standard ONNX opset using upstream adapters.
 * @param model Source model.
 * @param targetOpset Required standard opset.
 * @return The converted model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryConvertModelOpset(const Model& model, int targetOpset);

/**
 * @brief Expands model-local functions.
 * @param model Source model to copy.
 * @param convertVersions Permit upstream opset conversion when expanding functions.
 * @return The expanded copy or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Result<Model> TryInlineModelFunctions(
    const Model& model,
    bool         convertVersions = false);

}

#endif
