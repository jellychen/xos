/**
 * @file model.cc
 * @brief Adapts the upstream ONNX protobuf, checker and graph transformations.
 */

#include "model.h"
#include "file-path.h"
#include "operation-error.h"

#include <onnx/checker.h>
#include <onnx/defs/parser.h>
#include <onnx/defs/printer.h>
#include <onnx/inliner/inliner.h>
#include <onnx/shape_inference/implementation.h>
#include <onnx/version_converter/convert.h>

#include <fstream>
#include <limits>
#include <stdexcept>

namespace XOS::Onnx {

namespace {

/**
 * @brief Protobuf binary model APIs use a signed 32-bit size limit.
 */
constexpr auto kMaxModelBytes = std::numeric_limits<int>::max();

/**
 * @brief Distinguishes missing model paths and filesystem failures.
 * @param path Validated path to an existing model.
 * @throws Detail::OperationError If the file is missing, a directory or inaccessible.
 */
void CheckModelPath(const std::filesystem::path& path) {
    std::error_code error;
    const auto      status = std::filesystem::status(path, error);
    if (error == std::errc::no_such_file_or_directory ||
        (!error && !std::filesystem::exists(status))) {
        throw Detail::OperationError(
            ErrorCode::FILE_NOT_FOUND, "Model file not found: " + Detail::Utf8Path(path));
    }
    if (error || std::filesystem::is_directory(status)) {
        const auto reason = error ? error.message() : "expected a file, found a directory";
        throw Detail::OperationError(ErrorCode::IO_ERROR, Detail::Utf8Path(path) + ": " + reason);
    }
}

}

/**
 * @brief Reads a binary protobuf using the operating system's native path representation.
 * @param path Model file path.
 * @return The parsed protobuf.
 * @throws std::exception If path validation, file I/O or parsing fails.
 */
Model LoadModel(const std::filesystem::path& path) {
    Detail::ValidateFilePath(path);

    // Keep parsing on the stream to avoid a second full-size copy of the model bytes.
    std::ifstream source(path, std::ios::binary);
    if (!source) {
        CheckModelPath(path);
        throw Detail::OperationError(
            ErrorCode::IO_ERROR, "Cannot open model file: " + Detail::Utf8Path(path));
    }

    // Detect an empty file and read failures separately from malformed protobuf data.
    Model      model;
    const bool parsed =
        source.peek() != std::ifstream::traits_type::eof() && model.ParseFromIstream(&source);
    if (source.bad()) {
        throw Detail::OperationError(
            ErrorCode::IO_ERROR, "Cannot read model file: " + Detail::Utf8Path(path));
    }
    if (!parsed) {
        throw Detail::OperationError(
            ErrorCode::INVALID_MODEL, "Invalid ONNX model file: " + Detail::Utf8Path(path));
    }
    return model;
}

/**
 * @brief Passes a borrowed byte range to the common binary parser.
 * @param bytes Binary protobuf contents.
 * @return The parsed protobuf.
 * @throws std::runtime_error If the input is empty, too large or malformed.
 */
Model ParseModel(std::span<const std::byte> bytes) {
    if (bytes.empty()) {
        throw std::runtime_error("ONNX model data is empty");
    }
    return ParseModel({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

/**
 * @brief Parses binary protobuf data within the size supported by the upstream parser.
 * @param bytes Binary protobuf contents.
 * @return The parsed protobuf.
 * @throws std::runtime_error If the input is empty, too large or malformed.
 */
Model ParseModel(std::string_view bytes) {
    Model model;
    if (bytes.empty() || bytes.size() > kMaxModelBytes ||
        !model.ParseFromArray(bytes.data(), static_cast<int>(bytes.size()))) {
        throw std::runtime_error("Cannot parse a binary ONNX model");
    }
    return model;
}

/**
 * @brief Parses a complete ONNX text document.
 * @param text Borrowed ONNX text.
 * @return The parsed protobuf.
 * @throws std::invalid_argument If the source contains a NUL or parsing fails.
 */
Model ParseModelText(std::string_view text) {
    if (text.empty() || text.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("ONNX model text is empty or contains a NUL");
    }

    // The upstream parser borrows a NUL-terminated buffer.
    const std::string          source(text);
    ONNX_NAMESPACE::OnnxParser parser(source.c_str());
    Model                      model;
    const auto                 status = parser.Parse(model);
    if (!status.IsOK()) {
        throw std::invalid_argument(status.ErrorMessage());
    }
    if (!parser.EndOfInput()) {
        throw std::invalid_argument("Unexpected trailing content in ONNX model text");
    }
    return model;
}

/**
 * @brief Uses the upstream ONNX text printer.
 * @param model Protobuf to format.
 * @return Owned ONNX text.
 */
std::string FormatModelText(const Model& model) {
    return ONNX_NAMESPACE::ProtoToString(model);
}

/**
 * @brief Serializes to a binary string with protobuf error propagation.
 * @param model Protobuf to serialize.
 * @return Owned binary contents.
 * @throws std::runtime_error If serialization fails.
 */
std::string SerializeModel(const Model& model) {
    std::string bytes;
    if (!model.SerializeToString(&bytes)) {
        throw Detail::OperationError(ErrorCode::INVALID_MODEL, "Cannot serialize the ONNX model");
    }
    return bytes;
}

/**
 * @brief Streams binary protobuf data to a file.
 * @param model Protobuf to serialize.
 * @param path Native destination path.
 * @throws std::exception If the path, serialization or file I/O fails.
 */
void SaveModel(const Model& model, const std::filesystem::path& path) {
    Detail::ValidateFilePath(path);
    if (model.ByteSizeLong() > kMaxModelBytes) {
        throw Detail::OperationError(
            ErrorCode::INVALID_MODEL, "ONNX model exceeds the protobuf size limit");
    }

    // Check both serialization and close to report buffered file errors.
    std::ofstream destination(path, std::ios::binary | std::ios::trunc);
    if (!destination || !model.SerializeToOstream(&destination)) {
        throw Detail::OperationError(
            ErrorCode::IO_ERROR, "Cannot write the ONNX model: " + Detail::Utf8Path(path));
    }
    destination.close();
    if (!destination) {
        throw Detail::OperationError(
            ErrorCode::IO_ERROR, "Cannot finish writing the ONNX model: " + Detail::Utf8Path(path));
    }
}

/**
 * @brief Runs the upstream checker for an in-memory protobuf.
 * @param model Protobuf to validate.
 * @param fullCheck Whether to include strict shape and type inference.
 * @param checkCustomDomains Whether to check custom operator schemas.
 * @throws std::runtime_error If validation fails.
 */
void CheckModel(const Model& model, bool fullCheck, bool checkCustomDomains) {
    ONNX_NAMESPACE::checker::check_model(model, fullCheck, false, checkCustomDomains);
}

/**
 * @brief Runs file-aware validation with the upstream UTF-8 path API.
 * @param path Location of the model and base path of its external weights.
 * @param fullCheck Whether to include strict shape and type inference.
 * @param checkCustomDomains Whether to check custom operator schemas.
 * @throws std::exception If path validation, loading or model validation fails.
 */
void CheckModelFile(const std::filesystem::path& path, bool fullCheck, bool checkCustomDomains) {
    Detail::ValidateFilePath(path);
    CheckModelPath(path);

    // The upstream checker converts UTF-8 to native wide paths on Windows.
    ONNX_NAMESPACE::checker::check_model(
        Detail::Utf8Path(path), fullCheck, false, checkCustomDomains);
}

/**
 * @brief Infers graph value shapes on a copy so that failures preserve the original model.
 * @param model Source protobuf.
 * @param options Upstream inference controls.
 * @return The inferred copy.
 * @throws std::runtime_error If shape inference fails.
 */
Model InferModelShapes(const Model& model, const ShapeInferenceOptions& options) {
    Model inferred = model;
    ONNX_NAMESPACE::shape_inference::InferShapes(
        inferred, ONNX_NAMESPACE::OpSchemaRegistry::Instance(), options);
    return inferred;
}

/**
 * @brief Converts a model using the official standard-domain adapters.
 * @param model Source protobuf.
 * @param targetOpset Target standard opset.
 * @return The converted model.
 * @throws std::runtime_error If the requested conversion is unsupported.
 */
Model ConvertModelOpset(const Model& model, int targetOpset) {
    return ONNX_NAMESPACE::version_conversion::ConvertVersion(model, targetOpset);
}

/**
 * @brief Expands model-local functions on a copy of the protobuf.
 * @param model Source protobuf.
 * @param convertVersions Whether to permit version conversion while expanding functions.
 * @return The transformed copy.
 * @throws std::runtime_error If expansion fails.
 */
Model InlineModelFunctions(const Model& model, bool convertVersions) {
    Model expanded = model;
    ONNX_NAMESPACE::inliner::InlineLocalFunctions(expanded, convertVersions);
    return expanded;
}

/**
 * @brief Converts model reading failures into a typed result.
 * @param path Native model path.
 * @return An owned model or the original diagnostic with its failure category.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryLoadModel(const std::filesystem::path& path) {
    return Detail::TryOperation(
        "Load ONNX model", ErrorCode::IO_ERROR, [&] { return LoadModel(path); });
}

/**
 * @brief Parses a binary model and captures protobuf errors.
 * @param bytes Borrowed protobuf data.
 * @return An owned model or a parse error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryParseModel(std::string_view bytes) {
    return Detail::TryOperation(
        "Parse ONNX model", ErrorCode::INVALID_MODEL, [&] { return ParseModel(bytes); });
}

/**
 * @brief Parses a byte buffer and captures protobuf errors.
 * @param bytes Borrowed protobuf data.
 * @return An owned model or a parse error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryParseModel(std::span<const std::byte> bytes) {
    return Detail::TryOperation(
        "Parse ONNX model", ErrorCode::INVALID_MODEL, [&] { return ParseModel(bytes); });
}

/**
 * @brief Parses a text model and captures the parser diagnostic.
 * @param text Borrowed ONNX text data.
 * @return An owned model or a parse error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryParseModelText(std::string_view text) {
    return Detail::TryOperation(
        "Parse ONNX text",
        ErrorCode::INVALID_MODEL,
        [&] { return ParseModelText(text); },
        ErrorCode::INVALID_MODEL);
}

/**
 * @brief Captures protobuf serialization errors for in-memory callers.
 * @param model Model to serialize.
 * @return Owned binary contents or a serialization error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<std::string> TrySerializeModel(const Model& model) {
    return Detail::TryOperation(
        "Serialize ONNX model", ErrorCode::INVALID_MODEL, [&] { return SerializeModel(model); });
}

/**
 * @brief Reports recoverable serialization and file errors after a save attempt.
 * @param model Model to save.
 * @param path Native destination path.
 * @return Success or a write error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<void> TrySaveModel(const Model& model, const std::filesystem::path& path) {
    return Detail::TryOperation(
        "Save ONNX model", ErrorCode::IO_ERROR, [&] { SaveModel(model, path); });
}

/**
 * @brief Reports the result of checking an in-memory model.
 * @param model Model to validate.
 * @param fullCheck Include strict shape and type inference.
 * @param checkCustomDomains Include checks against registered custom domains.
 * @return Success or a model validation error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<void> TryCheckModel(const Model& model, bool fullCheck, bool checkCustomDomains) {
    return Detail::TryOperation("Check ONNX model", ErrorCode::INVALID_MODEL, [&] {
        CheckModel(model, fullCheck, checkCustomDomains);
    });
}

/**
 * @brief Reports the result of checking a model file and its references.
 * @param path Native model path.
 * @param fullCheck Include strict shape and type inference.
 * @param checkCustomDomains Include checks against registered custom domains.
 * @return Success or a loading or validation error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<void>
TryCheckModelFile(const std::filesystem::path& path, bool fullCheck, bool checkCustomDomains) {
    return Detail::TryOperation("Check ONNX model file", ErrorCode::INVALID_MODEL, [&] {
        CheckModelFile(path, fullCheck, checkCustomDomains);
    });
}

/**
 * @brief Captures diagnostics from upstream shape inference.
 * @param model Source model.
 * @param options Shape inference controls.
 * @return An inferred model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryInferModelShapes(const Model& model, const ShapeInferenceOptions& options) {
    return Detail::TryOperation("Infer ONNX model shapes", ErrorCode::INVALID_MODEL, [&] {
        return InferModelShapes(model, options);
    });
}

/**
 * @brief Captures diagnostics from the standard opset converter.
 * @param model Source model.
 * @param targetOpset Required standard opset.
 * @return A converted model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryConvertModelOpset(const Model& model, int targetOpset) {
    return Detail::TryOperation("Convert ONNX model opset", ErrorCode::INVALID_MODEL, [&] {
        return ConvertModelOpset(model, targetOpset);
    });
}

/**
 * @brief Captures diagnostics from model-local function expansion.
 * @param model Source model.
 * @param convertVersions Permit conversion while expanding functions.
 * @return The expanded model or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Model> TryInlineModelFunctions(const Model& model, bool convertVersions) {
    return Detail::TryOperation("Inline ONNX model functions", ErrorCode::INVALID_MODEL, [&] {
        return InlineModelFunctions(model, convertVersions);
    });
}

}
