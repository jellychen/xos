/**
 * @file onnx-tests.cc
 * @brief Exercises the ONNX model API and inference with generated local test graphs.
 */

#include "components/onnx/onnx.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace XOS::Onnx;

/**
 * @brief Manages an isolated directory for model and external weight files.
 */
class TestDirectory {
public:

    /**
     * @brief Creates a unique test directory under the operating system's temporary directory.
     * @throws std::runtime_error If no directory can be claimed.
     */
    TestDirectory() {
        std::random_device random;
        for (int attempt = 0; attempt < 8; ++attempt) {
            root_ = std::filesystem::temp_directory_path() /
                    ("xos-onnx-tests-" + std::to_string(random()));
            if (std::filesystem::create_directory(root_)) {
                return;
            }
        }
        throw std::runtime_error("Could not claim an ONNX test directory");
    }

    /**
     * @brief Removes the test directory and its contents.
     */
    ~TestDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(root_, ignored);
    }

    /**
     * @brief Returns a path inside the temporary directory.
     * @param filename Relative filename.
     * @return Native filesystem path to the file.
     */
    std::filesystem::path File(std::string_view filename) const {
        return root_ / filename;
    }

private:

    /**
     * @brief Owned scratch directory.
     */
    std::filesystem::path root_;
};

/**
 * @brief Reports a test failure in both debug and optimized builds.
 * @param success Condition that the test expects.
 * @param message Description to report on failure.
 * @throws std::runtime_error If the condition is false.
 */
void Expect(bool success, std::string_view message) {
    if (!success) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Verifies that an unsupported or invalid operation is rejected.
 * @tparam Error Exception expected from the tested operation.
 * @tparam Action Callable type for the operation.
 * @param action Operation expected to throw.
 * @param message Description to report if the operation succeeds.
 * @throws std::runtime_error If no exception is raised.
 */
template <typename Error, typename Action>
void ExpectError(const Action& action, std::string_view message) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(std::string(message));
}

/**
 * @brief Checks that a convenience API reports a specific failure with actionable text.
 * @tparam T Success type returned by the operation.
 * @param result Result to inspect.
 * @param code Expected stable category.
 * @param detail Expected fragment of the diagnostic.
 * @throws std::runtime_error If the operation succeeds or reports the wrong error.
 */
template <typename T>
void ExpectFailure(const Result<T>& result, ErrorCode code, std::string_view detail) {
    Expect(!result, "Expected a recoverable ONNX error");
    const auto& error = result.GetError();
    Expect(error.code_ == code, error.GetDescription());
    Expect(error.GetDescription().find(detail) != std::string::npos, error.GetDescription());
}

/**
 * @brief Creates a dynamic-shape graph with an intermediate tensor and two outputs.
 * @return The parsed test graph.
 */
Model MakeDynamicModel() {
    return ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13], producer_name: "xos-tests">
arithmetic (float[N, 2] lhs, float[N, 2] rhs) => (float[N, 2] output, float[N, 2] difference)
{
    difference = Sub(lhs, rhs)
    activated = Relu(difference)
    output = Identity(activated)
}
)onnx");
}

/**
 * @brief Exercises model I/O, graph validation, shape inference and opset conversion.
 * @param directory Scratch storage for path-based tests.
 * @throws std::exception If a model operation or assertion fails.
 */
void TestModel(const TestDirectory& directory) {
    const auto model = MakeDynamicModel();
    CheckModel(model, true);
    const auto inferred = InferModelShapes(model, ShapeInferenceOptions{true, 1, true});
    Expect(
        model.graph().value_info_size() == 0 && inferred.graph().value_info_size() == 1,
        "Shape inference should only annotate the returned model");
    Expect(
        inferred.graph().value_info(0).type().tensor_type().shape().dim(0).dim_param() == "N",
        "Shape inference should preserve the symbolic batch dimension");
    const auto converted = ConvertModelOpset(inferred, 14);
    CheckModel(converted, true);
    Expect(converted.opset_import(0).version() == 14, "Standard opset conversion failed");

    // A model-local function exercises custom domains and upstream function expansion.
    const auto callable = ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13, "test" : 1]>
function_test (float[2] input) => (float[2] output)
{
    output = test.Activate(input)
}
<domain: "test", opset_import: ["" : 13]>
Activate (input) => (output)
{
    output = Relu(input)
}
)onnx");
    const auto inlined  = InlineModelFunctions(callable);
    CheckModel(inlined, true);
    Expect(
        callable.functions_size() == 1 && inlined.functions_size() == 0 &&
            inlined.graph().node(0).op_type() == "Relu",
        "Inlining should expand a model-local function on the returned copy");

    const auto formatted = FormatModelText(model);
    CheckModel(ParseModelText(formatted), true);
    const auto bytes = SerializeModel(converted);
    Expect(
        ParseModel(bytes).SerializeAsString() == bytes,
        "Binary string round trip changed the graph");
    Expect(
        ParseModel(std::as_bytes(std::span(bytes))).SerializeAsString() == bytes,
        "Binary byte-span round trip changed the graph");
    const auto path = directory.File("arithmetic.onnx");
    SaveModel(converted, path);
    CheckModelFile(path, true);
    Expect(LoadModel(path).SerializeAsString() == bytes, "File round trip changed the graph");
#ifdef _WIN32
    const auto unicode = path.parent_path() / L"\u6a21\u578b \U0001f9ea.onnx";
    const auto filename = unicode.filename().u8string();
    const std::string diagnostic(filename.begin(), filename.end());
    ExpectFailure(TryLoadModel(unicode), ErrorCode::FILE_NOT_FOUND, diagnostic);
    ExpectFailure(TryCheckModelFile(unicode), ErrorCode::FILE_NOT_FOUND, diagnostic);
    SaveModel(converted, unicode);
    CheckModelFile(unicode, true);
    Expect(LoadModel(unicode).SerializeAsString() == bytes, "Unicode path round trip failed");
#endif

    ExpectError<std::runtime_error>(
        [] { static_cast<void>(ParseModel("broken binary")); }, "Invalid protobuf was accepted");
    ExpectError<std::invalid_argument>(
        [&] { static_cast<void>(ParseModelText(formatted + " trailing")); },
        "ONNX text parser accepted trailing content");
    ExpectError<std::runtime_error>(
        [&] { static_cast<void>(LoadModel(directory.File("missing.onnx"))); },
        "Missing model file was accepted");

    // The result API allows callers to handle failure categories without parsing messages.
    ExpectFailure(
        TryLoadModel(directory.File("missing.onnx")), ErrorCode::FILE_NOT_FOUND, "missing.onnx");
    ExpectFailure(
        TryCheckModelFile(directory.File("missing.onnx")),
        ErrorCode::FILE_NOT_FOUND,
        "missing.onnx");
    ExpectFailure(
        TrySaveModel(model, directory.File("missing/model.onnx")),
        ErrorCode::IO_ERROR,
        "model.onnx");
    ExpectFailure(TryParseModel("broken binary"), ErrorCode::INVALID_MODEL, "Parse ONNX model");
    ExpectFailure(
        TryParseModelText("invalid onnx text"), ErrorCode::INVALID_MODEL, "Parse ONNX text");
    ExpectFailure(TryCheckModel(Model{}), ErrorCode::INVALID_MODEL, "Check ONNX model");
    const auto loaded = TryLoadModel(path);
    const auto parsed = TryParseModel(std::as_bytes(std::span(bytes)));
    Expect(
        loaded && parsed && loaded.GetValue().SerializeAsString() == bytes &&
            static_cast<bool>(TryCheckModel(parsed.GetValue(), true)),
        "Model result API failed on valid file and memory sources");

    // External float32 values [1, 2] are explicitly encoded in ONNX little-endian order.
    auto  external = ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
external (float[2] input) => (float[2] output)
{
    output = Add(input, weights)
}
)onnx");
    auto* tensor   = external.mutable_graph()->add_initializer();
    tensor->set_name("weights");
    tensor->set_data_type(ONNX_NAMESPACE::TensorProto::FLOAT);
    tensor->add_dims(2);
    tensor->set_data_location(ONNX_NAMESPACE::TensorProto::EXTERNAL);
    auto* location = tensor->add_external_data();
    location->set_key("location");
    location->set_value("weights.bin");

    const char    weights[] = "\x00\x00\x80\x3f\x00\x00\x00\x40";
    std::ofstream file(directory.File("weights.bin"), std::ios::binary);
    file.write(weights, sizeof(weights) - 1);
    file.close();
    Expect(static_cast<bool>(file), "External weights could not be written");

    const auto externalPath = directory.File("external.onnx");
    SaveModel(external, externalPath);
    CheckModelFile(externalPath, true);
    Expect(
        LoadModel(externalPath).graph().initializer(0).external_data(0).value() == "weights.bin",
        "External weight reference should survive model I/O");
}

#if defined(XOS_ONNX_HAS_RUNTIME)

/**
 * @brief Exercises tensor ownership, scalar and empty shapes, string storage and validation.
 * @throws std::exception If a tensor operation or assertion fails.
 */
void TestTensors() {
    const std::array scalarValues{1.0f};
    const auto       scalar = MakeTensor<float>({}, scalarValues);
    Expect(
        scalar.GetTensorTypeAndShapeInfo().GetDimensionsCount() == 0 &&
            GetTensorData<float>(scalar).front() == 1.0f,
        "Scalar tensor shape or value was lost");

    std::array       storage{0.0f, 1.0f};
    const std::array shape{std::int64_t{2}};
    const auto       borrowed = MakeTensorView<float>(shape, storage);
    const auto       snapshot = MakeTensor<float>(shape, storage);
    storage[0]                = 9.0f;
    Expect(
        GetTensorData<float>(borrowed).front() == 9.0f &&
            GetTensorData<float>(snapshot).front() == 0.0f,
        "Tensor borrowing or copying used incorrect ownership");

    const auto empty = MakeTensor<float>({0, 2}, {});
    Expect(GetTensorData<float>(empty).empty(), "Empty tensor has elements");
    ExpectError<std::invalid_argument>(
        [&] { static_cast<void>(GetTensorData<double>(scalar)); },
        "Incorrect tensor element type was accepted");
    ExpectError<std::invalid_argument>(
        [&] { static_cast<void>(MakeTensor<float>({-1}, scalarValues)); },
        "Symbolic input storage shape was accepted");
    ExpectError<std::invalid_argument>(
        [] {
            static_cast<void>(MakeTensor<float>({std::numeric_limits<std::int64_t>::max(), 2}, {}));
        },
        "Tensor shape overflow was accepted");

    const std::array strings{std::string_view("a\0b", 3), std::string_view{}};
    const auto       stringTensor = MakeStringTensor(shape, strings);
    Expect(
        GetStringTensorData(stringTensor) == std::vector<std::string>{std::string("a\0b", 3), ""},
        "String tensor lost embedded NULs or empty values");
}

/**
 * @brief Exercises CPU inference for model bytes, file input and native metadata.
 * @param directory Scratch directory holding the external-weight model.
 * @throws std::exception If a runtime operation or assertion fails.
 */
void TestCpuInference(const TestDirectory& directory) {
    auto session = Session::FromModel(MakeDynamicModel());
    Expect(session.GetSelectedProvider() == "CPUExecutionProvider", "Default session must use CPU");
    Expect(
        session.GetInputNames() == std::vector<std::string>{"lhs", "rhs"} &&
            session.GetOutputNames() == std::vector<std::string>{"output", "difference"},
        "Runtime model I/O names are out of order");
    Expect(
        session.GetMetadata().GetProducerNameAllocated(Ort::AllocatorWithDefaultOptions{}).get() ==
            std::string_view("xos-tests"),
        "Runtime model metadata was lost");
    const auto inputType = session.GetInputTypeInfo(0);
    Expect(
        inputType.GetTensorTypeAndShapeInfo().GetShape() == std::vector<std::int64_t>{-1, 2} &&
            session.GetNativeSession().GetInputCount() == 2,
        "Runtime input type did not preserve the dynamic dimension");

    const std::array lhs{1.0f, -4.0f, 5.0f, 0.0f};
    const std::array rhs{-2.0f, 2.0f, 3.0f, 3.0f};
    const std::array inputs{MakeTensor<float>({2, 2}, lhs), MakeTensor<float>({2, 2}, rhs)};
    const auto       outputs = session.Run(inputs);
    Expect(
        std::ranges::equal(GetTensorData<float>(outputs.at(0)), std::array{3.0f, 0.0f, 2.0f, 0.0f}),
        "CPU inference returned incorrect output");

    // Named feeds can supply inputs and request outputs in a different order.
    using namespace std::string_view_literals;
    const std::array reversedNames{"rhs"sv, "lhs"sv};
    const std::array requestedOutputs{"difference"sv, "output"sv};
    const auto       named = session.RunNamed(reversedNames, inputs, requestedOutputs);
    Expect(
        std::ranges::equal(
            GetTensorData<float>(named.at(0)), std::array{-3.0f, 6.0f, -2.0f, 3.0f}) &&
            std::ranges::equal(
                GetTensorData<float>(named.at(1)), std::array{0.0f, 6.0f, 0.0f, 3.0f}),
        "Named inference returned an unexpected result or output order");

    const std::array unknownOutput{"does_not_exist"sv};
    ExpectFailure(
        session.TryRunNamed(reversedNames, inputs, unknownOutput),
        ErrorCode::INVALID_OUTPUT,
        "does_not_exist");
    ExpectFailure(session.TryRun(inputs.front()), ErrorCode::INVALID_INPUT, "expects 2 input");
    const std::array wrongInputs{
        MakeTensor<std::int64_t>({1, 2}, std::array<std::int64_t, 2>{1, 2}),
        MakeTensor<float>({1, 2}, std::array{3.0f, 4.0f}),
    };
    const auto runtimeError = session.TryRun(wrongInputs);
    ExpectFailure(runtimeError, ErrorCode::INVALID_INPUT, "Unexpected input data type");
    Expect(
        runtimeError.GetError().runtime_code_ == ORT_INVALID_ARGUMENT,
        "The result should keep the native ORT error code");

    auto             fileSession = Session::FromFile(directory.File("external.onnx"));
    const std::array values{10.0f, 20.0f};
    const auto       output = fileSession.Run(MakeTensor<float>({2}, values));
    Expect(
        std::ranges::equal(GetTensorData<float>(output.at(0)), std::array{11.0f, 22.0f}),
        "Runtime could not resolve external weights relative to the model");
}

/**
 * @brief Verifies file and memory loading, simple float32 prediction and input diagnostics.
 * @param directory Scratch directory for the file-based model.
 * @throws std::exception If a session, prediction or expected error check fails.
 */
void TestPrediction(const TestDirectory& directory) {
    // One dynamic dimension can be inferred from the number of values.
    const auto model = ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
prediction (float[N, 2] features) => (float[N, 2] prediction)
{
    prediction = Relu(features)
}
)onnx");
    const auto path  = directory.File("prediction.onnx");
    Expect(static_cast<bool>(TrySaveModel(model, path)), "Could not save the prediction model");
    auto       file   = Session::Open(path);
    auto       binary = Session::OpenBytes(SerializeModel(model));
    const auto bytes  = SerializeModel(model);
    auto       buffer = Session::OpenBytes(std::as_bytes(std::span(bytes)));
    auto       direct = Session::OpenModel(model);
    Expect(file && binary && buffer && direct, "Could not open model from file or memory");

    const std::array         features{-2.0f, 4.0f, 3.0f, -1.0f};
    const std::vector<float> expected{0.0f, 4.0f, 3.0f, 0.0f};
    const auto               automatic     = binary.GetValue().Predict(features);
    const auto               explicitShape = file.GetValue().Predict(features, {2, 2});
    const auto               inlineValues  = buffer.GetValue().Predict({-2.0f, 4.0f, 3.0f, -1.0f});
    Expect(
        automatic && explicitShape && inlineValues &&
            automatic.GetValue().shape_ == std::vector<std::int64_t>{2, 2} &&
            automatic.GetValue().values_ == expected &&
            explicitShape.GetValue().values_ == expected &&
            inlineValues.GetValue().values_ == expected,
        "Prediction returned incorrect shape or values");

    ExpectFailure(
        file.GetValue().Predict({1.0f, 2.0f, 3.0f}), ErrorCode::INVALID_INPUT, "features");
    ExpectFailure(file.GetValue().Predict(features, {1, 4}), ErrorCode::INVALID_INPUT, "[1, 4]");
    ExpectFailure(
        Session::Open(directory.File("missing.onnx")), ErrorCode::FILE_NOT_FOUND, "missing.onnx");
    ExpectFailure(
        Session::OpenBytes("broken binary"), ErrorCode::INVALID_MODEL, "Open model bytes");

    // Two unknown dimensions cannot be resolved using just the element count.
    auto dynamic = Session::OpenModel(ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
dynamic (float[H, W] input) => (float[H, W] output)
{
    output = Identity(input)
}
)onnx"));
    Expect(static_cast<bool>(dynamic), "Could not open the fully dynamic model");
    ExpectFailure(
        dynamic.GetValue().Predict(features),
        ErrorCode::INVALID_INPUT,
        "Provide all dimensions explicitly");
    const auto shaped = dynamic.GetValue().Predict(features, {4, 1});
    Expect(
        shaped && shaped.GetValue().shape_ == std::vector<std::int64_t>{4, 1},
        "Explicit prediction shape should support multiple dynamic dimensions");

    // Predict checks the declared output type before running inference.
    auto mixed = Session::OpenModel(ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
typed (float[2] input) => (int64[2] output)
{
    output = Cast <to = 7> (input)
}
)onnx"));
    Expect(static_cast<bool>(mixed), "Could not open the mixed-type model");
    ExpectFailure(mixed.GetValue().Predict({1.0f, 2.0f}), ErrorCode::INVALID_OUTPUT, "INT64");

    // The named request can read the mixed model's actual output type.
    InferenceRequest request;
    const auto       bound = request.SetInput("input", {2}, {1.0f, 2.0f});
    Expect(static_cast<bool>(bound), "Could not set the mixed model input");
    const auto result = request.Run(mixed.GetValue());
    Expect(static_cast<bool>(result), "Could not run the mixed model");
    const auto values = result.GetValue().GetTensor<std::int64_t>("output");
    Expect(
        values && std::ranges::equal(values.GetValue().values_, std::array<std::int64_t, 2>{1, 2}),
        "Could not read the mixed model's int64 output");
}

/**
 * @brief Exercises named input and output objects, including replacing inputs and reading tensors.
 * @throws std::exception If the object flow fails or loses the expected result or error.
 */
void TestInferenceRequest() {
    auto opened = Session::OpenModel(MakeDynamicModel());
    Expect(static_cast<bool>(opened), "Could not open the request test model");
    auto& session = opened.GetValue();

    // Exercise both inline data and array-backed data with named CPU inputs.
    InferenceRequest request;
    const std::array rhs{1.0f, 4.0f};
    const auto       left  = request.SetInput("lhs", {1, 2}, {5.0f, 2.0f});
    const auto       right = request.SetInput("rhs", {1, 2}, rhs);
    Expect(left && right, "Could not set named inference inputs");
    ExpectFailure(request.SetInput("lhs", {2, 2}, {5.0f, 2.0f}), ErrorCode::INVALID_INPUT, "lhs");

    // A failed update leaves the prior value in place. Output order follows the request.
    const auto result = request.Run(session, {"difference", "output"});
    Expect(static_cast<bool>(result), "Could not run the request");
    const auto& outputs = result.GetValue();
    Expect(
        outputs.GetOutputNames() == std::vector<std::string>{"difference", "output"},
        "Inference output order does not match the request");
    const auto difference = outputs.GetTensor("difference");
    Expect(
        difference && difference.GetValue().shape_ == std::vector<std::int64_t>{1, 2} &&
            std::ranges::equal(difference.GetValue().values_, std::array{4.0f, -2.0f}),
        "Could not read the named output tensor");
    ExpectFailure(outputs.GetTensor(), ErrorCode::INVALID_OUTPUT, "Specify an output name");
    ExpectFailure(outputs.GetTensor("missing"), ErrorCode::INVALID_OUTPUT, "missing");
    ExpectFailure(
        outputs.GetTensor<std::int64_t>("output"), ErrorCode::INVALID_OUTPUT, "element type");
    Expect(outputs.FindOutput("output") != nullptr, "Native output should remain accessible");
    ExpectFailure(request.Run(session, {"missing"}), ErrorCode::INVALID_OUTPUT, "missing");

    // The request can be reused and results own their own native output values.
    const auto updated = request.SetInput("lhs", MakeTensor<float>({1, 2}, std::array{0.0f, 7.0f}));
    Expect(static_cast<bool>(updated), "Could not replace the input with a native tensor");
    const auto rerun = request.Run(session, {"output"});
    Expect(static_cast<bool>(rerun), "Could not rerun the updated request");
    const auto output = rerun.GetValue().GetTensor();
    Expect(
        output && std::ranges::equal(output.GetValue().values_, std::array{0.0f, 3.0f}) &&
            std::ranges::equal(difference.GetValue().values_, std::array{4.0f, -2.0f}),
        "Rerunning the request should preserve earlier output tensors");

    // An unfiltered run exposes all outputs in the model's order.
    const auto all = request.Run(session);
    Expect(
        all && all.GetValue().GetOutputNames() == session.GetOutputNames(),
        "An empty output selection should return all model outputs");
}

/**
 * @brief Verifies the fallback policies and optionally requires the installed accelerator.
 * @param requireAccelerator Turn hardware discovery and strict execution into a test requirement.
 * @throws std::exception If provider initialization, inference or an assertion fails.
 */
void TestProviders(bool requireAccelerator) {
    const auto model = ParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
hardware (float[1, 2] lhs, float[1, 2] rhs) => (float[1, 2] output)
{
    output = Add(lhs, rhs)
}
)onnx");

    SessionOptions options;
    options.acceleration_ = AccelerationMode::PREFER_HARDWARE;
    options.providers_    = {
        {"XosMissingExecutionProvider", {}}
    };
    auto fallback = Session::FromModel(model, options);
    Expect(
        fallback.GetSelectedProvider() == "CPUExecutionProvider" &&
            fallback.GetProviderErrors().size() == 1,
        "Unregistered provider should fall back to CPU and retain its diagnostic");

    options.acceleration_ = AccelerationMode::REQUIRE_HARDWARE;
    ExpectFailure(
        Session::OpenModel(model, options),
        ErrorCode::PROVIDER_UNAVAILABLE,
        "XosMissingExecutionProvider");
    ExpectError<std::runtime_error>(
        [&] { static_cast<void>(Session::FromModel(model, options)); },
        "Strict hardware mode silently used CPU");
    if (!requireAccelerator) {
        return;
    }

    // Use an accelerator-friendly graph with no required CPU-only shape operations.
    options.providers_.clear();
    auto hardware = Session::OpenModel(model, options);
    Expect(static_cast<bool>(hardware), "Could not open the model in strict hardware mode");
    InferenceRequest request;
    const auto       lhs = request.SetInput("lhs", {1, 2}, {1.0f, 2.0f});
    const auto       rhs = request.SetInput("rhs", {1, 2}, {10.0f, 20.0f});
    Expect(lhs && rhs, "Could not set the hardware request inputs");
    const auto outputs = request.Run(hardware.GetValue());
    Expect(static_cast<bool>(outputs), "Could not run the hardware request");
    const auto output = outputs.GetValue().GetTensor();
    Expect(
        hardware.GetValue().GetSelectedProvider() != "CPUExecutionProvider" && output &&
            std::ranges::equal(output.GetValue().values_, std::array{11.0f, 22.0f}),
        "Strict hardware inference did not produce the expected result");
    std::cout << "Strict hardware session used " << hardware.GetValue().GetSelectedProvider()
              << '\n';
}

#endif

}

/**
 * @brief Runs the model tests and, when inference is built, the runtime tests.
 * @param argc Process argument count.
 * @param argv Arguments. Pass --require-accelerator to add a strict hardware run.
 * @return Zero if all requested checks pass.
 */
int main(int argc, char** argv) {
    try {
        const TestDirectory directory;
        TestModel(directory);
#if defined(XOS_ONNX_HAS_RUNTIME)
        const bool requireAccelerator =
            argc > 1 && std::string_view(argv[1]) == "--require-accelerator";
        TestTensors();
        TestCpuInference(directory);
        TestPrediction(directory);
        TestInferenceRequest();
        TestProviders(requireAccelerator);
#else
        Expect(argc == 1, argv[0]);
#endif
        std::cout << "ONNX checks passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
