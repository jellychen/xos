# Val 模块间数据传递

Val 是独立的 C++20 静态库。模块通过 `add_deps("val")` 接入，包含 `<components/val/value.h>`，传递 `XOS::Val::Value`。它支持空值、布尔、有符号和无符号 64 位整数、有限浮点数、字节字符串、二进制缓冲区、数组和嵌套 KV 对象。

```cpp
#include <components/val/value.h>

using XOS::Val::Value;

const auto message = Value::Object({
    {"topic", "audio"},
    {"payload", Value::Object({
        {"sample_rate", "48000"},
        {"channels", Value::Array({1, 2})},
    })},
});

if (const auto* payload = message.Find("payload")) {
    if (const auto* field = payload->Find("sample_rate")) {
        const auto sampleRate = field->As<unsigned>();  // 48000
    }
}

auto published = message;
published.SetReadOnly();
auto detached = message.Clone();  // 深拷贝到独立存储

for (const auto& [key, value] : published.GetMembers()) {
    const auto* field = published[key];  // 与 &value 指向同一个成员
}

auto array = Value::Array({1, 2});
const auto* first = array[0];  // array["0"] 也可以
for (const auto& value : array.GetArray()) {
    const auto number = value.As<int>();
}
```

## 平台支持

Val 使用标准 C++20。Xmake 按目标系统选择编译和链接选项，跨编译时可以用 `-p cross --target_os=...` 指定目标，并提供对应的工具链和 SDK。

- 桌面和移动系统包括 Windows、macOS、Linux、Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS 和 HarmonyOS/OpenHarmony。Wear OS 使用 Android 工具链，iPadOS 使用 iOS SDK。
- Unix 和 BSD 目标包括 FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku 和 Cygwin。
- Emscripten、WASI 和 Generic 使用同一套可移植实现。WASI 关闭 C++ 异常，Emscripten 链接时使用 `-sABORTING_MALLOC=0` 让编解码能够报告内存不足。

通过 `<components/val/system-support.h>` 中的 `XOS::Val::IsCurrentSystemSupported()` 可查询当前库的传输能力。V1 要求 32 或 64 位 `size_t`、与整数位序一致的 IEEE 754 binary64，以及保留非有限值检测的浮点模式。满足条件时返回 `XOS::SystemSupport::SUPPORTED`。不满足条件或构建时定义了 `XOS_VAL_DISABLE_CODEC` 时返回 `XOS::SystemSupport::UNSUPPORTED`。检查在编译期完成。

不支持传输时，`Serialize()`、`SerializeInto()`、`Deserialize()` 和 `DeserializeOwned()` 返回空结果，并通过可选错误参数报告 `CodecError::UNSUPPORTED`。接收向量和输出缓冲区保留原始内容。`SerializedSize()`、`SerializeBufferParts()` 和 `DeserializeBufferView()` 返回空结果。进程内的 `Value` 仍可使用。

## 二进制缓冲区

用 `Value::Buffer(bytes)` 从借用的 `std::span<const std::uint8_t>` 或 `std::span<const std::byte>` 复制原始内存。已有 `std::vector<std::uint8_t>` 可以用 `Value::TakeBuffer(std::move(bytes))` 转移。超过 8 字节时直接接管已有分配，8 字节以内则存入句柄。

```cpp
std::vector<std::uint8_t> packet{0x00, 0xff, 0x42};
auto message = Value::Object({
    {"payload", Value::TakeBuffer(std::move(packet))},
});

if (const auto* payload = message["payload"]) {
    const auto bytes = payload->GetBuffer(); // 借用的只读字节视图
}
```

`GetBuffer()` 在类型匹配时返回 `std::optional<std::span<const std::uint8_t>>`。空缓冲区返回有效的空视图。普通复制共享堆上的字节，`Clone()` 创建独立的字节副本。

## 二进制编解码

`<components/val/codec.h>` 提供带版本的 Val 二进制帧。帧保留原始数值类型、只读标记、对象成员顺序和 Buffer 字节。V1 使用固定的字节序和长度编码，一次解码接收一整帧，最大嵌套为 128 层。

```cpp
#include <components/val/codec.h>

using namespace XOS::Val;

CodecError error{};
const auto message = Value::Object({{"event", "audio"}, {"sequence", 42}});
if (const auto frame = Serialize(message, &error)) {
    if (const auto received = Deserialize(frame->Bytes(), &error)) {
        const auto* event = received->Find("event");
    }
}
// 失败时 error 包含具体原因，成功时为 CodecError::NONE。
```

- `Serialize()` 一次分配完整帧。`SerializedSize()` 给出所需字节数，`SerializeInto()` 可写入调用方已有的非重叠缓冲区，失败时保留其原始内容。
- `Deserialize()` 返回独立持有的树。`DeserializeOwned(std::move(vector), &error)` 成功时消费接收向量，失败时保留其内容和分配。顶层 Buffer 超过 8 字节时直接接管原始分配。
- `SerializeBufferParts()` 生成帧头和借用的 payload 两段，可直接用于分段发送。`DeserializeBufferView()` 验证完整的顶层 Buffer 帧并返回借用视图。两条路径都无需分配或复制 payload，借用期间要保持来源有效且不变。
- 编解码通过空结果报告失败，调用方可传入 `CodecError*` 区分 `INVALID_FRAME`、`LIMIT_EXCEEDED`、`OUTPUT_TOO_SMALL` 和 `OUT_OF_MEMORY`。截断帧、未知版本、重复键和尾部多余字节均会被拒绝。解码失败会释放已构建的部分树，WASI 无异常构建也支持错误返回。

### V1 帧格式

帧以十六进制 `56 41 4C 01` 开头，随后是一个根值。每个值以类型字节开头，最高位表示该值的只读状态。低 7 位的编号 0、1、2 分别表示空值、布尔假和布尔真，无附加数据。编号 3、4、5 分别表示有符号整数、无符号整数和浮点数，值按 8 字节小端编码，有符号整数用二进制补码，浮点数用 IEEE 754 binary64。

编号 6 和 7 分别表示字符串和 Buffer，后跟字节长度及原始字节。编号 8 和 9 分别表示数组和对象，后跟元素或成员数。数组按顺序编码子值，对象按顺序编码每个键的字节长度、键字节和对应的子值。长度及数量采用最短形式的无符号 LEB128。

## 所有权和转换

- 构造时会复制键和借用的字符串。用 `Value(std::move(text))` 传入长 `std::string` 时，Val 可以接收它已有的字符缓冲区。若缓冲区容量超过正文大小的两倍，Val 会紧凑存储正文。对象用 `Set(key, value)` 新增或更新字段，数组用 `Set(index, value)` 更新已有下标，或用 `Append(value)` 追加。
- 已有 `std::vector<Value>` 的模块可用 `Value::TakeArray(std::move(items))` 转移数组。至少 16 个元素且容量不超过元素数两倍时，Val 直接接管缓冲区。小数组和预留空间过多的数组会转入紧凑存储。成功调用后，输入序列为空。
- 已有 `std::vector<Member>` 的模块可用 `Value::TakeObject(std::move(members))` 传递对象。Val 先复制键并确定重复键的最终值，再转移保留的子值句柄。成功后输入向量为空，容量可用于下一条消息。
- `SetReadOnly()` 禁止通过当前句柄执行 `Set()` 或 `Append()`，写入会返回 `false`。`SetReadOnly(false)` 恢复当前句柄的编辑权限，变量仍可通过赋值绑定新值。复制和深拷贝保留只读状态。通过同步队列或线程创建发布后，不同线程可以同时使用各自的句柄。修改同一对象句柄需要独占访问。
- `operator[]`、`Find()`、`At()`、`GetString()`、`GetBuffer()`、`GetArray()` 和 `GetMembers()` 返回借用结果。使用期间应保持对应值不变。对象键按字节精确匹配，区分大小写，支持空键和嵌入的零字节。数组支持整数下标和无符号十进制字符串下标。重复对象键更新第一次出现位置上的值。
- `GetType()` 返回存储类型，`GetTypeName()` 返回静态小写名称。用 `Is(Type::INT64)` 精确比较，或用 `IsNumber()` 统一判断三种数值，另有 `IsNull()`、`IsBool()`、`IsString()`、`IsArray()`、`IsObject()` 和 `IsBuffer()`。这些查询均不会分配或转换数据。索引或键不存在时，`At()` 和 `Find()` 返回空指针。显式的 `null` 值仍有可查询的句柄。数组和对象的借用接口在类型不匹配时返回空视图。
- `As<T>()` 返回 `std::optional<T>`。整数转换拒绝溢出和小数截断，文本转整数接受带可选符号的十进制整数。文本转浮点接受十进制和科学计数法，浮点目标按目标精度舍入。数值转布尔按是否为零判断，布尔文本接受大小写任意的 `true`、`false` 或合法数值。文本解析忽略首尾 ASCII 空白。无效转换返回 `std::nullopt`。
- `Clone()` 为每个嵌套位置创建独立值，包括键、长字符串和二进制缓冲区。克隆和最终释放用迭代遍历，正常消息深度的克隆无需另分配遍历栈。树很深时，克隆临时在堆上扩展遍历栈。

## 内存布局

在常见的 64 位平台上，每个句柄占 16 字节。标量、最多 8 字节的文本或二进制缓冲区以及空容器无需堆分配。紧凑存储的长文本、二进制数据、数组和对象各占一个连续分配块。接管 `std::string` 或字节向量时只新增一个小的所有权块，继续使用原有数据。对象的成员、键字节和可选哈希索引都在同一块内。最多 4 个输入字段的对象直接扫描成员，更大的对象使用开放寻址。移动 `Value`、普通复制、键查询、数组访问和读取借用视图都无需新增堆分配。

批量构造按输入尺寸分配。逐项 `Append()` 或插入新键时，容器会在扩容后的同一个内存块中预留余量，后续独占写入优先使用这些余量。独占扩容会转移已有的堆数据句柄，共享写入会保留原快照。更新共享容器的已有字段时，复制当前层的其余值。对象扩容整段复制键字节，原索引占用率允许时也会整段复用索引。对象的写时复制和深拷贝直接复制已建好的索引。

## 验证

```sh
xmake lua -P . benchmark/common/platform-check.lua
python3 benchmark/run-clean.py --val_only=y -m release -- xmake test -v val_tests/value val_unsupported_tests/unsupported
python3 benchmark/run-clean.py --val_only=y -m release -- xmake test -v val_bench/performance
```

功能测试覆盖内存分配次数、二进制数据的复制与转移、数组和长文本的缓冲区转移、宽键字节计数、扩容时的快照隔离、类型转换边界、并发读取与写时复制、分配失败回滚及 5 万层嵌套。编解码测试包括固定字节样本、截断和变异帧、深度边界、零拷贝地址验证，以及逐个注入分配失败并检查回收。基准使用相同字段和查询对比 Val、`std::map` 和仓库自带的 nlohmann/json，并分别测量 Val 与 MessagePack 的完整树编解码及大 Buffer 的复制、接管和借用路径。

跨编译使用同一套 `val_tests`。Android ARM64 可构建后在设备上运行，Emscripten 和 WASI 可通过 Node.js 直接执行功能和降级测试。

```sh
python3 benchmark/run-clean.py --val_only=y -p android -a arm64-v8a --ndk="$ANDROID_NDK_HOME" -- xmake build val_tests
python3 benchmark/run-clean.py --val_only=y -m release -p wasm --toolchain=emcc --sdk="$EMSDK/upstream/emscripten" -- xmake test val_tests/value val_unsupported_tests/unsupported
python3 benchmark/run-clean.py --val_only=y -m release -p wasm --toolchain=wasi --sdk="$WASI_SDK" -- xmake test val_tests/value val_unsupported_tests/unsupported
```

`run-clean.py` 会在退出前删除测试程序。设备和模拟器上执行测试时，在同一次命令内通过 `$NXR_TEST_RUN_DIR/build` 读取目标程序。默认 WASI 工具链关闭 C++ 异常。编解码通过 `CodecError` 返回失败，直接调用普通 `Value` 构造和修改接口时，非有限浮点数、容器尺寸超限或分配失败仍沿用该接口的错误语义。
