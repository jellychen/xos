# ONNX C++20 组件

`XOS::Onnx` 支持从文件、内存字节或 ONNX 图创建推理会话。入口是 `components/onnx/onnx.h`。已有 xmake 目标添加 `add_deps("onnx")` 即可调用。

为避免与上游 ONNX 库重名，组件的静态库文件为 `libonnx_.a` 或 `onnx_.lib`。

## 构建和运行

从仓库根目录执行。

```sh
xmake f --onnx_only=y
xmake build onnx
xmake test onnx_tests/onnx
```

测试使用在代码中生成的小模型，不需要准备模型文件。在完整项目构建中用 `xmake f --onnx=y` 启用组件。仅需模型读写和校验时，加上 `--onnx_inference=n`。

## 面向对象的推理流程

`Session` 负责加载模型和选择设备，`InferenceRequest` 保存本次输入，`InferenceOutputs` 保存运行结果。打开一次会话后，可以给同一个请求更换输入并再次运行。每次运行产生自己的输出对象。

以下程序从文件加载模型，假定模型的 `float32` 输入名为 `input`，形状是 `[1, 2]` 或 `[N, 2]`，并且有一个叫 `output` 的 `float32` 输出。名称和形状可以从会话的模型签名查询。

```cpp
#include "components/onnx/onnx.h"

#include <iostream>

int main() {
    auto session = XOS::Onnx::Session::Open("model.onnx");
    if (!session) {
        std::cerr << session.GetError().GetDescription() << '\n';
        return 1;
    }

    XOS::Onnx::InferenceRequest request;
    const auto input = request.SetInput("input", {1, 2}, {1.0f, 2.0f});
    if (!input) {
        std::cerr << input.GetError().GetDescription() << '\n';
        return 1;
    }

    const auto outputs = request.Run(session.GetValue(), {"output"});
    if (!outputs) {
        std::cerr << outputs.GetError().GetDescription() << '\n';
        return 1;
    }

    const auto tensor = outputs.GetValue().GetTensor("output");
    if (!tensor) {
        std::cerr << tensor.GetError().GetDescription() << '\n';
        return 1;
    }
    for (float value : tensor.GetValue().values_) {
        std::cout << value << '\n';
    }
}
```

`Run(session)` 取全部输出，也可以传 `{"output"}` 只取需要的输出。`GetTensor("output")` 返回实际形状 `shape_` 和只读数据视图 `values_`。只取了一个输出时可直接用 `GetTensor()`，默认读取 `float32`，其他类型可显式指定为 `GetTensor<std::int64_t>()`。读取期间保留 `outputs` 对象。

单输入、单输出的 `float32` 模型也可直接调用 `session.GetValue().Predict({1.0f, 2.0f})`。它可以从数据量推断一个动态维度。模型含外部权重时，使用文件加载，并按模型中的相对引用放置权重文件。

## 从内存加载并预测

`Session::OpenBytes` 接受已读入内存的二进制 ONNX 或 ORT 模型，并返回同样可供 `InferenceRequest::Run` 使用的会话。对 `std::string` 直接传入即可。对 `std::vector<std::byte>`、`std::vector<std::uint8_t>` 或其他连续缓冲区，可用 `std::as_bytes(std::span(buffer))` 传入。使用裸指针时传入指针和长度组成的视图，例如 `std::string_view(data, size)`，以保留完整的二进制数据。字节缓冲区只需存活到 `OpenBytes` 返回。

下面是一个无需磁盘文件的完整例子。在内存中构造一个取绝对值的模型，将其序列化为字节后运行，预期打印 `3 2`。

```cpp
#include "components/onnx/onnx.h"

#include <iostream>

int main() {
    const auto model = XOS::Onnx::TryParseModelText(R"onnx(
<ir_version: 9, opset_import: ["" : 13]>
absolute (float[2] input) => (float[2] output)
{
    output = Abs(input)
}
)onnx");
    if (!model) {
        std::cerr << model.GetError().GetDescription() << '\n';
        return 1;
    }

    const auto bytes = XOS::Onnx::TrySerializeModel(model.GetValue());
    if (!bytes) {
        std::cerr << bytes.GetError().GetDescription() << '\n';
        return 1;
    }

    auto session = XOS::Onnx::Session::OpenBytes(bytes.GetValue());
    if (!session) {
        std::cerr << session.GetError().GetDescription() << '\n';
        return 1;
    }

    XOS::Onnx::InferenceRequest request;
    const auto input = request.SetInput("input", {2}, {-3.0f, 2.0f});
    if (!input) {
        std::cerr << input.GetError().GetDescription() << '\n';
        return 1;
    }

    const auto outputs = request.Run(session.GetValue());
    if (!outputs) {
        std::cerr << outputs.GetError().GetDescription() << '\n';
        return 1;
    }

    const auto tensor = outputs.GetValue().GetTensor();
    if (!tensor) {
        std::cerr << tensor.GetError().GetDescription() << '\n';
        return 1;
    }
    const auto values = tensor.GetValue().values_;
    std::cout << values[0] << ' ' << values[1] << '\n';
}
```

手里已经有 `ModelProto` 时，可以直接用 `Session::OpenModel(modelProto)`。内存加载示例使用权重全部嵌在模型中的数据。需要为内存模型另行注入权重时，可以用原生 `Ort::SessionOptions` 配置外部初始化器，再把会话移入包装器。

## 错误处理

模型加载、设置输入、执行请求和读取输出都返回 `Result<T>`。先用 `if (!result)` 判断失败，再用 `GetDescription()` 显示原因，或按 `GetError().code_` 处理对应情况。常见错误有 `FILE_NOT_FOUND`、`IO_ERROR`、`INVALID_MODEL`、`INVALID_INPUT`、`INVALID_OUTPUT` 和 `PROVIDER_UNAVAILABLE`。上游 Runtime 提供状态码时，错误会保留 `runtime_code_`。仅在成功时调用 `GetValue()`。

例如输入 `features` 的形状是 `[?, 2]`，传三个数会收到一条包含输入名、期望形状和实际元素数的错误。需要捕获异常的代码也可以继续用 `FromFile`、`FromBytes` 和 `Run` 等原有接口。

## 选择 CPU 或硬件

```cpp
auto cpu = XOS::Onnx::Session::Open("model.onnx");
auto accelerated = XOS::Onnx::Session::Open(
    "model.onnx", XOS::Onnx::AccelerationMode::PREFER_HARDWARE);
```

- `CPU` 是默认策略，只启用标准 CPU Provider。
- `PREFER_HARDWARE` 尝试 SDK 可用的 CoreML、CUDA、DirectML 或 WebGPU，允许 CPU 接管算子。候选均无法打开模型时，用 CPU 重试。
- `REQUIRE_HARDWARE` 关闭 ONNX Runtime 的 CPU 算子回退。无法创建会话时，返回含候选诊断的 `PROVIDER_UNAVAILABLE`。实际设备由 Provider 调度。

要指定 Provider、设备或尝试顺序，传入 `SessionOptions`。下例对文件和内存加载都适用。

```cpp
XOS::Onnx::SessionOptions options;
options.acceleration_ = XOS::Onnx::AccelerationMode::PREFER_HARDWARE;
options.providers_ = {{"CUDAExecutionProvider", {{"device_id", "0"}}}};

auto session = XOS::Onnx::Session::Open("model.onnx", options);
// 内存模型使用 Session::OpenBytes(bytes, options)。
```

`GetAvailableProviders()` 列出 SDK 提供的 Provider，`GetSelectedProvider()` 查看当前会话选择，`GetProviderErrors()` 查看候选失败原因。具体算子分配可通过运行时 profiling 查看。

xmake 管理 ONNX 1.18.0 和 ONNX Runtime 1.22.0。Windows x64 或 Linux x86-64 可用 `--onnx_runtime_gpu=y` 选择 NVIDIA SDK，并安装匹配的 CUDA 和 cuDNN。其他 SDK 可用 `--onnx_runtime_root=/path/to/sdk` 指定 ONNX Runtime 1.22 或更新版。

Windows 也可以使用本地静态模型库和解压后的 Microsoft.ML.OnnxRuntime NuGet 包。例如在仓库根目录运行以下命令。

```powershell
xmake f --onnx_only=y --onnx_model_root=D:/sdk/onnx --onnx_runtime_root=D:/sdk/ort
xmake build onnx_tests
xmake test onnx_tests/onnx
```

模型 SDK 的 `include` 目录需要包含 ONNX 和 Protobuf 头文件，`lib` 目录需要包含 `onnx.lib`、`onnx_proto.lib` 和 `libprotobuf.lib`。本地验证使用 ONNX 1.18.0（启用 ONNX_ML、异常和算子注册）与 Protobuf 3.21.12，均使用 MSVC x64 Release 和 `/MD`。使用其他 Protobuf 版本时，若需要额外链接 Abseil 等库，请在宿主目标中补充依赖。

Windows 测试构建会将所选 SDK 的 `onnxruntime*.dll` 复制到测试程序目录。部署应用时也建议把对应版本的 DLL 放在可执行文件旁，避免系统目录里的旧版运行时优先于 `PATH` 加载。

[ONNX 项目](https://github.com/onnx/onnx) · [ONNX Runtime Provider 文档](https://onnxruntime.ai/docs/execution-providers/)

## 张量如何定义输入输出

ONNX 图定义会话的输入和输出签名。每个张量有名称、元素类型和形状。例如，下面的图接收两个 `float32` 张量 `lhs` 和 `rhs`，返回 `output` 和 `difference`。形状里的 `N` 允许每次推理传入不同的批大小。

```text
<ir_version: 9, opset_import: ["" : 13]>
arithmetic (float[N, 2] lhs, float[N, 2] rhs) => (float[N, 2] output, float[N, 2] difference)
{
    difference = Sub(lhs, rhs)
    output = Relu(difference)
}
```

对已有模型，可用 `GetInputNames()` 和 `GetOutputNames()` 查看名称。确认值是张量后，用 `GetInputTypeInfo(i).GetTensorTypeAndShapeInfo()` 查询输入类型和形状，输出对应 `GetOutputTypeInfo(i)`。如果要保留张量元数据句柄，先把 `GetInputTypeInfo(i)` 或 `GetOutputTypeInfo(i)` 的返回值保存到局部变量，张量元数据会借用它。签名中的动态维度在数值形状里表示为 `-1`，构造实际输入时传具体尺寸。

下面给已打开的 `arithmetic` 会话传入两个形状为 `[1, 2]` 的张量，只取 `output`。结果的实际形状是 `[1, 2]`，数据是 `[4, 0]`。

```cpp
#include "components/onnx/onnx.h"

#include <iostream>

void RunArithmetic(XOS::Onnx::Session& session) {
    XOS::Onnx::InferenceRequest request;
    if (const auto lhs = request.SetInput("lhs", {1, 2}, {5.0f, 2.0f}); !lhs) {
        std::cerr << lhs.GetError().GetDescription() << '\n';
        return;
    }
    if (const auto rhs = request.SetInput("rhs", {1, 2}, {1.0f, 4.0f}); !rhs) {
        std::cerr << rhs.GetError().GetDescription() << '\n';
        return;
    }
    const auto outputs = request.Run(session, {"output"});
    if (!outputs) {
        std::cerr << outputs.GetError().GetDescription() << '\n';
        return;
    }
    const auto tensor = outputs.GetValue().GetTensor();
    if (!tensor) {
        std::cerr << tensor.GetError().GetDescription() << '\n';
        return;
    }
    const auto& output = tensor.GetValue();
    std::cout << output.shape_[0] << 'x' << output.shape_[1] << '\n';
    for (float value : output.values_) {
        std::cout << value << '\n';
    }
}
```

`SetInput(name, shape, values)` 将按模型维度顺序排列的连续数据复制到请求，调用结束后即可释放原始缓冲区。传入具体形状和匹配的元素类型，例如 `float32` 用 `float`，`int64` 可用 `SetInput<std::int64_t>(name, shape, values)`。再次设置相同名称会更新输入。已有原生 `Ort::Value` 时，可以移入请求。直接操作原生张量的代码仍可使用 `MakeTensor<T>()`、`TryRun()` 和 `TryRunNamed()`。

## 其他类型和模型操作

- 字符串张量可用 `MakeStringTensor()` 和 `GetStringTensorData()`。
- 会话直接接受 `Ort::Value`，可传递 Runtime 支持的其他类型和设备缓冲区。可移入自建 `Ort::Session` 以使用自定义算子、原生 Provider 组合及设备内存。通过 `GetNativeSession()` 可使用 I/O Binding、异步推理和 profiling。并发限制取决于 Provider，DirectML 会话需要串行调用。
- 文件模型用 `TryLoadModel()` 读取，二进制内存模型用 `TryParseModel()` 解析。可使用 `TryCheckModel()`、`TryCheckModelFile()`、`TryInferModelShapes()`、`TryConvertModelOpset()`、`TryInlineModelFunctions()` 和 `TrySaveModel()`。模型对象保留完整的官方 `ModelProto` API。

## 验证

```sh
python3 benchmark/run-clean.py -y --onnx_only=y -- xmake test onnx_tests/onnx
```

仅验证模型工具时加 `--onnx_inference=n`。机器和 SDK 提供硬件 Provider 时可验证严格加速模式。

```sh
xmake build onnx_tests
xmake run onnx_tests --require-accelerator
```
