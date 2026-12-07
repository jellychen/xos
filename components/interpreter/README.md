# Interpreter

`interpreter` 是桌面端 C++20 静态库。构造 `Interpreter` 即可执行 JavaScript。每个实例有独立的 V8 isolate、堆和全局对象，脚本状态会跨调用保留。实例和对象句柄由创建解释器的线程使用和释放，多个实例可以在不同线程运行。

## 绑定宿主功能

```cpp
#include <components/interpreter/interpreter.h>

int main() {
    XOS::Interpreter::Interpreter js;
    js.Bind("VERSION", "1.0");
    js.Bind("host", {
        {"limit", 40},
        {"add", [](int left, int right) { return left + right; }},
    });
    return js.Evaluate<int>("host.add(host.limit, 2)") == 42 ? 0 : 1;
}
```

`Bind()` 接收常量、普通函数、具名参数类型的 lambda 或一组对象属性。数据和函数可以放在同一个花括号列表里。每个新绑定都是只读、不可删除的自有属性。绑定使用同名属性时会抛出异常。

## 绑定 C++ 类

```cpp
class Counter {
public:
    explicit Counter(int start = 0) : count_(start) {}
    int Add(int delta) { return count_ += delta; }

private:
    int count_;
};

js.BindClass<Counter>("Counter", {{"add", &Counter::Add}});
js.BindClass<Counter, int>("StartedCounter", {{"add", &Counter::Add}});
js.Bind("shared", std::make_shared<Counter>(10), {{"add", &Counter::Add}});

auto counter = js.New("StartedCounter", 38);
const auto result = counter.CallMethod<int>("add", 2);
```

`BindClass<T>()` 使用默认构造函数。`BindClass<T, Args...>()` 按填写的类型绑定一个有参构造函数。方法列表支持普通和 `const` 成员函数。已有的 C++ 对象通过 `std::shared_ptr<T>` 绑定时保留对象身份。JS 用 `new` 创建的 C++ 实例随 JS 包装对象的回收释放，仍存活的实例在解释器销毁时释放。

构造需要注入宿主依赖时，可以使用 `BindClass<T>(name, factory, methods)`。工厂可捕获宿主状态，并返回共享或独占智能指针。

`js.New(name, args...)` 直接实例化 `globalThis` 上的构造器。已持有构造器句柄时，使用 `constructor.New(args...)`。两者都接受 C++ 数据或同一解释器的 JS 对象作为参数。

### 从 C++ 回调返回实例

```cpp
js.BindClass<Counter, int>("Counter", {{"add", &Counter::Add}});
js.Bind("makeCounter", [](int start) { return Counter(start); });

auto result = js.Evaluate<int>("makeCounter(40).add(2)");
```

注册类后，原生函数和方法可以按值返回该类型，也可以返回 `std::unique_ptr<T>` 或 `std::shared_ptr<T>`。JS 得到的包装对象可直接调用注册的方法，也支持 `instanceof`。按值返回时在共享存储中直接构造，智能指针返回时复用原有 C++ 实例。多次返回同一个 `shared_ptr` 时，每次的 JS 包装对象独立，方法访问同一个 C++ 实例。V8 回收包装对象后会释放它持有的原生所有权，空智能指针对应 JS 的 `null`。

同一解释器为一个 C++ 类型注册多个 JS 类名时，回调返回值使用最先成功注册的类。定义了 `ValueConverter<T>` 或字段映射的数据类型仍使用原来的数据转换。

现有的 `Class<T>` 和 `Expose…()` 接口继续可用。

## 执行、读取和调用

```cpp
using XOS::Interpreter::Object;

js.Run("globalThis.double = value => value * 2;");
auto panel = js.NewObject({{"width", 640}});
panel.Set("width", 800);
js.Set("panel", panel);

const auto width = js.Get<Object>("panel").Get<int>("width");
const auto doubled = js.Call<int>("double", width);
```

`Evaluate<T>()` 执行脚本，可访问脚本中的 `let` 和 `const` 变量。`Get<T>()` 读取 `globalThis` 或对象上的属性，`js.Call<T>(name, ...)` 以 `globalThis` 为 `this` 调用指定函数。已有的 `EvaluateAs()`、`EvaluateObject()` 和 `GetGlobalObject()` 仍可使用。

`Run()` 执行源码并跳过结果转换。`RunFile(path)` 直接执行 UTF-8 脚本文件，需要返回值时用 `EvaluateFile<T>(path)`。文件路径会用于错误定位和 DevTools 脚本名称。

`NewObject()` 创建独立的 JS 对象，可以在初始化列表里放数据、已有 JS 对象和原生函数。初始属性可修改。`Set()` 按 JS 赋值规则创建或更新属性，会调用 setter，赋值被拒绝时抛出异常。`Bind()` 用于注册只读宿主功能。

类型填 `Object` 会保留 JS 对象身份，可直接传给 `Bind()`、分组绑定和 `Call()`。同一解释器里的多个名称可以引用同一个对象，包含循环引用、函数或大数组时也无需遍历数据。对象句柄不能跨解释器绑定，解释器销毁后句柄操作会抛出异常。对 JS `Proxy` 的属性绑定会被拒绝。

## 长期持有和调用 JavaScript 函数

```cpp
using XOS::Interpreter::Object;

std::optional<Object> callback;
js.Bind("remember", [&](Object function) { callback = std::move(function); });
js.Evaluate<void>("remember((a, b) => a + b)");
const auto answer = callback->Call<int>(40, 2);

auto counter = js.Evaluate<Object>("new Counter()");
const auto count = counter.CallMethod<int>("add", 5);
```

`Object` 是 JS 对象的强引用。C++ 可以保存它，用 `Call<T>()` 调用函数，用 `CallMethod<T>()` 调用方法并保留 `this`。`Evaluate<void>()` 和 `Call<void>()` 会执行脚本并跳过结果转换。需要独立的 C++ 数据时，用 `GetValue<T>()` 获取对象快照。

最后一个 C++ 句柄释放后，V8 可以回收 JS 中也已不可达的对象。回调捕获的 C++ 状态和通过 `new` 创建的 C++ 实例在 GC 完成后释放。原生回调捕获 `Object` 会继续持有该 JS 对象。

## JSON 与 C++ 对象转换

```cpp
using XOS::Interpreter::ParseJson;

auto value = ParseJson(R"({"title":"Panel","sizes":[320,640]})");
auto panel = js.ToObject(value);
auto json = panel.ToJson(2);
auto sizes = panel.Get<std::vector<int>>("sizes");
```

`ParseJson()` 可在创建解释器前调用，返回 `Value`，支持 JSON 对象、数组和标量。64 位有符号和无符号整数精确保留，小数和带指数的数字读为 `double`。重复键以后一个值为准，非法 JSON 会抛出带字节位置的异常。

`ToObject()` 将 `Value`、C++ 容器或业务结构体转成新的 JS 对象，`GetValue<T>()` 将 JS 对象转回独立的 C++ 数据。`ToJson()` 直接调用 V8 序列化，支持 `toJSON`、属性 getter 和缩进。循环引用、未提供 `toJSON` 转换的 `BigInt` 以及无法生成 JSON 的根对象会抛出异常。

业务结构体只需登记一次字段，双向转换、`Bind()`、`Call<T>()` 和原生回调都会使用同一份映射。

```cpp
struct Panel {
    std::string title;
    std::vector<int> sizes;
};

template <>
struct XOS::Interpreter::ValueConverter<Panel> {
    static constexpr auto Fields() {
        return std::tuple{
            XOS::Interpreter::Field("title", &Panel::title),
            XOS::Interpreter::Field("sizes", &Panel::sizes),
        };
    }
};

// In the host's code:
auto native = ParseJson<Panel>(R"({"title":"Panel","sizes":[320,640]})");
auto object = js.ToObject(native);
auto copy = object.GetValue<Panel>();
```

将 JS 对象直接读成结构体时，只访问顶层映射登记的属性，嵌套数据按普通值转换。缺失的 `std::optional` 字段为空，缺失的必填字段或类型不匹配会报错。需要自定义单向转换时，仍可提供 `ValueConverter<T>::ToValue` 或 `FromValue`。

## GC 和内存统计

```cpp
const auto before = js.GetMemoryStats();
js.CollectGarbage();
const auto after = js.GetMemoryStats();
```

`CollectGarbage()` 请求 V8 回收当前解释器中不可达的对象。C++ 仍持有的句柄、JS 全局对象及其他有效 JS 引用都会保留。V8 回收包装对象后，解释器释放它持有的 C++ 实例和回调捕获。宿主另外持有的 `std::shared_ptr` 会按正常共享所有权规则继续存在。

`GetMemoryStats()` 返回当前 isolate 的堆用量、堆容量和上限、外部内存、V8 原生内存、持久句柄及上下文计数。内存数量以字节为单位。统计覆盖 V8 的内存记账与解释器的绑定计数，进程级 RSS 由操作系统提供。

## 数据转换和扩展

- 参数、返回值、绑定值和读取结果都可使用布尔值、64 位以内的整数、`float`、`double`、UTF-8 字符串、枚举、`std::optional`、`std::vector`、`std::array`、字符串键的 `std::map` 和 `std::unordered_map`。容器可以嵌套。回调中的 `std::string_view` 只在当次调用内有效。`Value` 复用 `XOS::Val::Value`，适合形状由脚本决定的数据。
- C++ 容器作为普通 JS 数组或对象发布。JS 的 TypedArray 和 Set 可以读成数组，字符串键的 Map 可以读成对象。JS `null`、`undefined` 和数组空位可读为空的 `optional`。`void` 返回 JS `null`。超出 JS 安全整数范围的 C++ 整数使用 `BigInt`。转换会检查类型和数值范围，拒绝循环引用、超过 64 层的容器及超过 100 万个节点的 JS 值。
- 为业务类型特化 `XOS::Interpreter::ValueConverter<T>`，可分别提供 `static Value ToValue(const T&)` 和 `static T FromValue(const Value&)`。同一套转换适用于类的构造参数、方法、函数及对象属性。
- 固定签名先检查实参数量，再按目标 C++ 类型转换。JS Number 能精确表示为 `int32_t` 时可直接传给对应参数。需要可变参数时，声明一个 `std::span<const Value>` 参数即可接收当次调用的全部数据参数。需要保留转换数据时才准备缓冲，短参数列表使用栈空间。传递 `Object` 时直接复用现有 JS 对象。分组绑定只进入一次 V8 上下文。
- Val 的 `Value::Buffer()`、C++ 字节 span 和 `std::vector<std::byte>` 可发布为 JS `ArrayBuffer`。用 `Bind(name, bytes)` 直接绑定字节 span 或 `std::vector<std::byte>`，会把字节一次复制到 V8 的独立缓冲区。C++ 可将 `ArrayBuffer`、`DataView` 和 8 位无符号 TypedArray 读为独立数据，也可用 `Object` 保留原 JS 对象。
- 已准备好的 `std::vector<Value>` 可以用 `Bind(name, std::move(items))` 交给转换层复用数组存储。JS 会持有自己的数组，已有 JS 对象需要共享身份时使用 `Object`。
- C++ 回调抛出的异常可以在 JS 中捕获。`Evaluate()` 和 `EvaluateObject()` 报告脚本错误时会包含源文件名和行号。

## 构建

在仓库主构建中用 `xmake f --interpreter=y` 启用目标，使用方添加 `add_deps("interpreter")` 并启用 C++ 异常。单独构建和验证：

```sh
xmake f --interpreter_only=y -m release
xmake build interpreter
python3 benchmark/run-clean.py --interpreter_only=y -m release -- xmake test interpreter_tests/bindings
```

配置好 Release 构建后运行 `xmake build interpreter_bench` 和 `xmake run interpreter_bench`。基准输出双向调用、类方法、实例返回和构造、数组转换和二进制绑定的预热后中位耗时，单位为 `ns/op`。

- macOS 默认选择标准 Homebrew 路径下 `brew install node` 提供的 V8 头文件和共享库。运行脚本直接调用 V8 C++ API。
- Linux 和 Windows 默认使用 xmake 的 V8 13.5.212.10 静态包。Windows 默认包使用 VS 2022 和 `MT` 运行库，配置时传入 `--runtimes=MT`。
- 三个平台均可通过 `--interpreter_v8_root=/path/to/sdk` 使用匹配目标架构的本地 V8 SDK。SDK 包含 `include/v8.h`、`include/libplatform/` 和 `lib/`，启动快照及 ICU 数据应内置到库中，或在构建 V8 时关闭 ICU。默认链接 `v8_monolith`，可用 `--interpreter_v8_libs` 指定逗号分隔的库名，并用 `--interpreter_v8_defines` 提供与该 SDK 一致的 V8 ABI 宏。

链接可选的 `interpreter_inspector` 后，把解释器传给独立的 `Inspector::Server` 即可启动本机调试端口。 [Chrome DevTools 接入说明](inspector/README.md)
