# Interpreter

在编译时选择 V8 或 QuickJS-NG。两个后端共用 C++20 的 `Interpreter`、`Object`、类绑定、异常通知和扩展注册接口，最终只链接一个引擎。默认构造创建独立的运行时，脚本状态会跨调用保留。实例和句柄由创建它们的线程使用和释放。

## 快速开始

```sh
xmake f --interpreter_only=y --interpreter_engine=quickjs --interpreter_inspector=n -m release
xmake build interpreter-binding
xmake test interpreter_tests/bindings interpreter_binding_tests/extensions interpreter_support_tests/support
```

默认后端为 V8。切换时重新配置 `--interpreter_engine=v8` 并重新编译。构建 `interpreter-binding` 会同时构建核心库。宿主目标使用 `add_deps("interpreter-binding")`，只需要核心 API 时使用 `add_deps("interpreter")`。在 Windows 上用 MSVC 编译包含中文等 UTF-8 脚本字面量的宿主时，请启用 `/utf-8`。

```cpp
#include <components/interpreter/interpreter.h>

int main() {
    using namespace XOS::Interpreter;
    if (GetBackend() == Backend::UNSUPPORTED) {
        return 0;
    }
#if XOS_INTERPRETER_AVAILABLE
    Interpreter js;
    js.Bind("add", [](int a, int b) { return a + b; });
    const auto value = js.Evaluate<int>("add(40, 2)");
    js.CollectGarbage();
    return value == 42 ? 0 : 1;
#endif
}
```

`XOS::Interpreter::GetBackend()` 和 `Interpreter::GetBackend()` 均可在创建引擎前使用，返回 `Backend::V8`、`Backend::QUICKJS` 或 `Backend::UNSUPPORTED`。已有实例也可调用 `js.GetBackend()`。

## 宿主与引擎的边界

宿主和扩展包含 `<components/interpreter/interpreter.h>` 即可。公开接口使用 C++ 类型，无需引入引擎头文件或访问 `Detail`。两个后端在编译时选择，切换时需要重新链接。包含该头文件后，`XOS_INTERPRETER_AVAILABLE` 表示能否编译脚本执行代码。只面向已启用引擎的目标时可以省去这个条件。

| 需求 | 公开接口与限制 |
| --- | --- |
| 运行脚本、共享堆、注入宿主功能 | `Evaluate`、`RunFile`、`CreateContext`、`Bind`、`BindClass` |
| 判断返回值类型 | [Value 类型查询](#value-类型查询)提供精确类型、类型名和常用分类判断 |
| 直接访问二进制内存 | [共享 ArrayBuffer](#共享-arraybuffer)使用 `GetBuffer()` 取地址，`ShareBuffer()` 接入已有智能指针 |
| 操作 JS 对象或函数 | `Object` 支持读写属性、调用、构造、提取数据和原生实例。句柄仅在所属 context 内使用 |
| 保持原生对象身份 | [返回同一个共享实例](#c-和-js-共享-dom-节点)，存活的包装可用 `===` 比较 |
| 诊断与回收 | `SetExceptionHandler`、`CollectGarbage`、`GetMemoryStats`。错误位置、堆栈文本和内存统计口径随引擎而异 |
| 可选功能 | 字节码先查 `SupportsBytecode()`。调试使用独立的 [Inspector](inspector/README.md)，QuickJS 支持单步调试所需的 CDP 子集 |

当前封装面向全局脚本和同步宿主调用。尚无统一的 ES 模块解析和加载回调、宿主驱动的任务队列、脚本超时中断或堆内存配额接口。共享运行时的 context 也会共享堆和 GC。

## 平台支持

核心库、扩展和独立的 [Inspector](inspector/README.md) 分别提供 `IsCurrentSystemSupported()`。请根据实际构建查询支持情况。

- Windows、macOS、Linux 可选 V8 或内置的 [QuickJS-NG v0.15.1](https://github.com/quickjs-ng/quickjs/tree/v0.15.1)。内置后端直接编译仓库中的 `quickjs/upstream/`。Inspector 使用项目自带的 [WebSocket 实现](inspector/websocket.h)，无需单独安装网络库。V8 调试还需要匹配的 `v8-inspector.h`。
- 使用 `--interpreter_quickjs_root=/path/to/sdk` 可换成匹配的 QuickJS-NG SDK，包含 `include/quickjs.h` 和 `lib/libqjs.a` 或 `lib/qjs.lib`。外部 SDK 缺少内置调试钩子，Inspector 返回 `UNSUPPORTED`。外部 0.15.1 版本的 `Array.prototype.push` 通过通用属性写入保留稀疏数组的空位。内置版本在引擎中修正了该问题，密集数组仍可使用快速路径。
- Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin、Emscripten、WASI 和 Generic 默认提供支持查询。目标有 `val` 且显式提供兼容 QuickJS SDK 时，构建系统可选择该 SDK。请在具体目标上验证。
- 缺少所需后端时返回 `XOS::SystemSupport::UNSUPPORTED`。回退构建允许创建空的 `Interpreter`，调用 `InstallAll()`、`Console::Install()` 和 `Performance::Install()` 查询支持。用 `XOS_INTERPRETER_AVAILABLE` 保护脚本执行代码，调试代码用 `XOS_INTERPRETER_HAS_INSPECTOR`。

`--interpreter_stub=y` 可以在桌面平台强制验证回退路径。

```sh
python3 benchmark/run-clean.py --interpreter_only=y --interpreter_stub=y --interpreter_inspector=y \
    -- xmake test interpreter_support_tests/support interpreter_binding_tests/extensions
```

## 在同一个运行时快速创建上下文

```cpp
#include <components/interpreter/interpreter.h>

int main() {
    XOS::Interpreter::Interpreter root;
    auto task = root.CreateContext();
    auto preview = root.CreateContext();

    root.Bind("name", "root");
    task.Bind("name", "task");
    preview.Bind("name", "preview");

    const bool isolated = task.Evaluate<bool>("name === 'task'") &&
                          preview.Evaluate<bool>("name === 'preview'");
    return isolated ? 0 : 1;
}
```

`CreateContext()` 只创建新的 JS 环境，复用 V8 isolate 或 QuickJS runtime 及其堆。三个实例各自维护全局变量、原型、绑定和 JS 对象句柄。QuickJS 的同一运行时共用任务队列，正常完成最外层脚本或函数调用后处理待执行的任务。要把数据传给另一个 context，可以传普通 C++ 数据或重新绑定同一个原生智能指针。

共享同一个运行时的实例在同一线程上使用和释放，创建它们的实例可以先销毁。最后一个 context 关闭后，解释器释放运行时。需要不同线程并行执行时，分别默认构造 `Interpreter`。

`CollectGarbage()` 会回收整个共享堆中的不可达对象。context 关闭时会清理其绑定和持久句柄，宿主保存的该 context 的 `Object` 句柄随即失效。宿主持有的原生 `shared_ptr` 仍按共享所有权存活。

`GetMemoryStats()` 的堆数据由这些实例共享，绑定实例数和 C++ 对象句柄数以当前 context 为准。每个运行时同时支持一个 Inspector。结束调试后释放 `Inspector::Server`，它会放开对被调试 context 的持有。

## QuickJS 字节码

在创建解释器前调用 `XOS::Interpreter::SupportsBytecode()` 或 `Interpreter::SupportsBytecode()`。已有实例可以直接用 `js.SupportsBytecode()`。查询覆盖编译、加载和执行，不分配引擎资源。内置 QuickJS 和兼容的外部 QuickJS SDK 返回 `true`，V8 和无引擎构建返回 `false`。V8 的代码缓存需要配套源码，当前接口只处理能独立加载的脚本字节码。

编译只生成字节码，不执行脚本。`LoadBytecode` 将字节码加载一次，返回可重复调用的 `Object`，适合反复执行。只需执行一次时可用 `RunBytecode`。V8 为下列六个接口返回 `SystemSupport::UNSUPPORTED`，保留输出参数且不读文件。QuickJS 成功返回 `SUPPORTED`，编译、读取或执行出错时抛出异常。

```cpp
#include <components/interpreter/interpreter.h>

int main() {
    using namespace XOS::Interpreter;
    if (!Interpreter::SupportsBytecode()) {
        return 0;
    }
    Interpreter js;
    Bytecode bytes;
    if (js.CompileBytecode("globalThis.n = (globalThis.n || 0) + 1", bytes, "counter.js")
        != XOS::SystemSupport::SUPPORTED) {
        return 1;
    }
    std::optional<Object> program;
    if (js.LoadBytecode(bytes, program) != XOS::SystemSupport::SUPPORTED) {
        return 1;
    }
    const int first = program->Call<int>();
    const int second = program->Call<int>();
    return first == 1 && second == 2 ? 0 : 1;
}
```

| 操作 | 内存 | 文件 |
| --- | --- | --- |
| 编译脚本 | `js.CompileBytecode(source, bytes, "file.js")` | `js.CompileBytecodeFile("file.js", bytes)` |
| 加载并保留 | `js.LoadBytecode(bytes, program)` | `js.LoadBytecodeFile("file.qjbc", program)` |
| 直接执行 | `js.RunBytecode(bytes, &result)` | `js.RunBytecodeFile("file.qjbc", &result)` |

`bytes` 是 `std::vector<std::byte>`，加载和执行也接受 `std::span<const std::byte>`。加载完成可释放输入。可选输出 `result` 为 `Value`，省略时跳过结果转换。每次调用都在当前全局环境执行，重复声明顶层 `let` 或 `const` 会报错。

桌面 QuickJS 构建另提供两个工具。示例脚本可写为 `console.log("answer", 6 * 7)`，默认构建的运行工具会安装 `interpreter-binding`。

```sh
xmake build qjs_compile
xmake build qjs_run
xmake run qjs_compile app.js app.qjbc
xmake run qjs_run app.qjbc
xmake install -o build/quickjs-tools qjs_compile
xmake install -o build/quickjs-tools qjs_run
```

**只加载可信来源、相同 QuickJS 版本和兼容构建生成的字节码。** 校验和用于检测损坏，不能证明来源。当前接口面向全局脚本。需要断点或单步时请使用源码。内置 QuickJS 每个上下文缓存最近一次可缓存的全局脚本，源码上限 64 KiB，文件名上限 1024 字节。源码和文件名都相同才会复用，包含反引号或已挂接调试器时跳过缓存。每次执行都会重新产生脚本副作用。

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

### 可选参数和 undefined

混合类型的变长参数可以声明为唯一参数 `const XOS::Interpreter::Arguments& args`。用 `args.Size()` 获取实参数量，`args.IsString(i)` 检查字符串，`args.Get<T>(i)` 读取类型化值。支持 `Object` 和已注册的原生共享实例，按需转换。读取器和借用的字符串视图只在本次调用内有效。

JS 调用原生函数、构造器、工厂和方法时，可以省略末尾连续的 `std::optional<T>` 参数。省略、传入 `undefined` 或 `null` 都会得到空的可选值。中间位置需要显式占位，缺少必填参数或传入多余参数会抛出异常。可选的 `Object` 保留 JS 对象身份，可选的 `std::string_view` 只在回调期间有效。

```cpp
using namespace XOS::Interpreter;
Interpreter js;
js.Bind("scale", [](int n, std::optional<int> factor, std::optional<int> offset) {
    return n * factor.value_or(2) + offset.value_or(0);
});
js.Bind("done", [] { return Undefined{}; });
js.Run("globalThis.withDefault = (value = 42) => value");
const auto a = js.Evaluate<int>("scale(21)");            // 42
const auto b = js.Call<int>("scale", 20, Undefined{}, 2); // 42
const auto c = js.Call<int>("withDefault", Undefined{});  // 42
const auto d = js.Evaluate<bool>("done() === undefined"); // true
```

`Undefined{}` 用于从 C++ 向 JS 传递单个值，支持绑定、属性赋值、调用参数和回调返回值。原有的 `void` 回调仍返回 JS `null`。读取为 `Value` 快照时，`undefined` 和 `null` 都表示为空值。

## 启动时挂载扩展

在宿主的 xmake 目标中使用 `add_deps("interpreter-binding")`。调用 `XOS::InterpreterBinding::IsCurrentSystemSupported()` 可以在创建解释器前查询支持状态。创建解释器后、运行应用脚本前，调用 `InstallAll(js)` 注册全部扩展，也可以用 `Console::Install(js)` 和 `Performance::Install(js)` 按需挂载。注册成功返回 `SUPPORTED`，缺少后端时返回 `UNSUPPORTED`。通过 `CreateContext()` 创建的上下文独立选择扩展，每个扩展在同一上下文中只需挂载一次。

```cpp
#include <components/interpreter-binding/interpreter-binding.h>
#include <components/interpreter/interpreter.h>

int main() {
    XOS::Interpreter::Interpreter js;
    if (XOS::InterpreterBinding::InstallAll(js) == XOS::SystemSupport::UNSUPPORTED) {
        return 0;
    }
#if XOS_INTERPRETER_AVAILABLE
    js.Run("console.log('启动耗时', performance.now(), 'ms');");
#endif
}
```

`console` 支持 `debug`、`log`、`info`、`warn` 和 `error`。默认将 `warn` 和 `error` 写入标准错误，其余写入标准输出。`InstallAll()` 和 `Console::Install()` 都支持传入接收 `(level, message)` 的宿主回调。宿主消息将各参数转换为字符串并用空格连接，V8 仍接收原始参数。

`performance.now()` 返回从挂载起累计的单调毫秒数。`performance.timeOrigin` 返回挂载时的 Unix 时间戳，单位同样为毫秒。还可使用 [performance 计时记录](#performance-计时记录)。

自定义扩展可以用 `js.HasOwnGlobal("trace")` 检查自有属性。查询不会调用 getter，属性值为 `undefined` 时仍返回 `true`。普通函数直接用 `Bind()`。需要保留原日志方法并接收格式化参数时可这样注册。

```cpp
js.BindLogMethods("trace", {"info", "warn"}, [](std::string_view level, std::string_view line) {
    // 在回调内使用 level 和 line。异步保存时复制字符串。
});
js.Run("trace.info('answer', 42)");
```

`BindLogMethods()` 在启动时创建一个只读全局绑定。已有可配置的普通日志对象会被浅复制，原方法先收到原始参数，再通知宿主。新方法可枚举、可写、可配置，返回 `undefined`。需要保护方法免于改写时，使用普通的分组 `Bind()`。

### performance 计时记录

`InstallAll(js)` 或 `Performance::Install(js)` 后，每个上下文有独立的计时记录。下面的脚本测量一段计算耗时。

```js
performance.mark("start", { detail: { batch: 1 } });
const result = Array.from({ length: 1000 }, (_, i) => i * i);
performance.mark("end");
const span = performance.measure("compute", "start", "end");
console.log(result.length, span.duration, "ms");
performance.clearMarks("start");
performance.clearMarks("end");
performance.clearMeasures("compute");
```

| 方法 | 行为 |
| --- | --- |
| `mark(name, options?)` | 记录当前时间，或用 `options.startTime` 指定毫秒数。同名标记可以重复，测量时使用最后添加的一个。 |
| `measure(name, startMark?, endMark?)` | 用标记名定位起点和终点。省略起点时从 0 开始，省略终点时用当前时间。找不到标记会抛出异常。 |
| `measure(name, options)` | `start` 和 `end` 可填标记名或毫秒数。指定 `duration` 时只填一个端点，例如 `{ end: 12, duration: 5 }` 表示从第 7 毫秒开始。 |
| `getEntries()`、`getEntriesByType(type)`、`getEntriesByName(name, type?)` | 返回按 `startTime` 升序排列的快照，相同时间按添加顺序排列。类型为 `"mark"` 或 `"measure"`。 |
| `clearMarks(name?)`、`clearMeasures(name?)` | 移除指定类型的所有同名记录。省略名称时清空该类型。 |

`mark` 和 `measure` 返回包含 `name`、`entryType`、`startTime`、`duration`、`detail` 的普通对象快照。两者的选项都可传入能转换为 `Value` 的 `detail` 数据，默认是 `null`。时间和时长参数需要是非负有限数。记录会一直保留到显式清理或上下文销毁，长时间运行的脚本应定期清理。

## 绑定 C++ 类

把成员变量和成员函数放在同一份列表里。注册一次后，宿主直接传 `shared_ptr`，JS 也可以用 `new` 创建实例。

```cpp
struct Counter {
    int value_ = 0;
    const int limit_ = 100;
    int Add(int delta) { return value_ += delta; }
};

js.BindClass<Counter>("Counter", {
    {"value", &Counter::value_},
    {"limit", &Counter::limit_},
    {"add", &Counter::Add},
});

auto counter = std::make_shared<Counter>();
js.Bind("counter", counter);
js.Run("counter.value = 40; counter.add(2)");
const int result = counter->value_;  // 42
counter->value_ = 7;
const int current = js.Evaluate<int>("counter.value");  // 7
```

JS 访问 `value` 会直接读写当前的 C++ 实例。写入前会检查类型，转换失败时字段保持原值。`const` 字段和 `std::string_view` 等借用视图只提供读取。链式描述符可以用 `Class<Counter>{}.Property("value", &Counter::value_)`。方法支持普通和 `const` 成员函数。

`BindClass<T>()` 使用默认构造函数，`BindClass<T, Args...>()` 指定构造参数。使用工厂时，解释器可以从返回类型推导出类，支持直接返回实例、`std::shared_ptr<T>` 和 `std::unique_ptr<T>`。按值返回的实例直接构造在共享存储中，支持禁用拷贝和移动的类型。需要指定基类时仍可显式写出 `BindClass<T>(name, factory, methods)`。

```cpp
js.BindClass("StartedCounter", [](int n) { return Counter{n}; },
             {{"value", &Counter::value_}, {"add", &Counter::Add}});
auto started = js.New("StartedCounter", 40);
const int answer = started.CallMethod<int>("add", 2);  // 42
```

`Bind(name, object, methods)` 为该对象单独指定方法。需要复用已注册的类原型和对象身份时，直接使用 `Bind(name, object)`。

`js.New(name, args...)` 直接实例化 `globalThis` 上的构造器。已持有构造器句柄时，使用 `constructor.New(args...)`。两者都接受 C++ 数据或同一解释器的 JS 对象作为参数。

### 从 C++ 回调返回实例

注册原生类时，可以用 `{"enabled", &Control::IsEnabled, &Control::SetEnabled}` 提供实时属性。读取函数是无参数的 const 成员函数，写入函数接收一个类型化参数并返回 void。将写入函数换成 `nullptr` 可注册只读属性。

下面的程序展示了完整流程，包括注册类、绑定三种返回方式、从 JS 调用成员方法，以及让 C++ 持有 JS 返回的对象。

```cpp
#include <components/interpreter/interpreter.h>

#include <memory>

class Counter {
public:
    explicit Counter(int start) : count_(start) {}
    int Add(int delta) { return count_ += delta; }
    int Get() const { return count_; }
    std::unique_ptr<Counter> Copy() const { return std::make_unique<Counter>(count_); }

private:
    int count_;
};

int main() {
    using XOS::Interpreter::Interpreter;
    using XOS::Interpreter::Object;

    Interpreter js;
    auto shared = std::make_shared<Counter>(20);

    js.BindClass<Counter, int>("Counter", {
        {"add", &Counter::Add},
        {"get", &Counter::Get},
        {"copy", &Counter::Copy},
    });
    js.Bind("makeCounter", [](int start) { return Counter(start); });
    js.Bind("makeUniqueCounter", [](int start) { return std::make_unique<Counter>(start); });
    js.Bind("getSharedCounter", [shared] { return shared; });
    js.Bind("findCounter", [] { return std::shared_ptr<Counter>{}; });

    const bool scriptPassed = js.Evaluate<bool>(R"JS(
        (() => {
            const counter = makeCounter(40);
            const owned = makeUniqueCounter(10);
            const copy = counter.copy();
            const a = getSharedCounter();
            const b = getSharedCounter();

            return counter instanceof Counter && counter.add(2) === 42 &&
                owned.get() === 10 && copy.get() === 40 &&
                a === b && a.add(2) === 22 && b.get() === 22 && findCounter() === null;
        })()
    )JS");

    const auto counter = js.Call<Object>("makeCounter", 10);
    return scriptPassed && shared->Get() == 22 && counter.CallMethod<int>("add", 5) == 15 ? 0 : 1;
}
```

返回类型按宿主的所有权需求选择。

- `T` 适合工厂直接创建实例。回调结果在共享存储中原位构造，即使类禁止复制和移动也能使用。
- `std::unique_ptr<T>` 将已有实例的所有权移交给包装。兼容的自定义 deleter 会随所有权保留。
- `std::shared_ptr<T>` 让宿主和 JS 共享同一个 C++ 实例。任一侧持有它时，它都能继续使用。只要该实例的 JS 包装仍存活，重复返回就会复用它，JS 中 `===` 为 `true`。
- `std::weak_ptr<T>` 让 JS 借用宿主拥有的 C++ 实例。宿主销毁实例后，原有包装的原生方法会抛出异常，后续查询该弱引用会得到 `null`。

非空实例按类型 `T` 查找当前解释器中的类注册。智能指针使用其元素类型。若同一个 C++ 类型注册了多个 JS 类名，返回值使用最先成功注册的类。类型尚未注册时，调用会抛出可在 JS 中捕获的错误。空智能指针对应 JS 的 `null`。有 `ValueConverter<T>` 或字段映射的按值返回仍沿用原来的数据转换。

每个解释器按 C++ 类型、地址和智能指针的控制块识别同一个实例。返回 `shared_ptr` 时，已有的借用包装会原地获得共享所有权。返回 `weak_ptr` 会沿用已有包装的所有权。引擎回收包装时会移除身份记录，并释放包装持有的原生所有权。`js.Wrap(ptr)` 可直接取得包装的 C++ `Object` 句柄，适合宿主主动保存并重复使用同一 JS 对象。

注册类后，可以直接把智能指针交给 `Bind()`、`Set()` 和对象初始化列表。`Call()` 和 `New()` 的参数也接受 `shared_ptr` 与 `weak_ptr`。所有路径都复用同一份包装。需要转移 `unique_ptr` 所有权时，可以移动给 `Bind()`、`Set()` 或 `Wrap()`。

```cpp
auto selected = std::make_shared<Counter>(42);
js.Set("selected", selected);
js.Bind("panel", {{"current", selected}});
js.Run("globalThis.isSelected = node => node === selected && node === panel.current;");
const bool same = js.Call<bool>("isSelected", selected);
```

需要从 JS 取回原生实例时，用 `std::shared_ptr<T>` 作为 `Get`、`Evaluate`、`Call` 或 `Object::CallMethod` 的结果类型。手里已经有 `Object` 时，可以直接用 `GetValue<std::shared_ptr<T>>()`。这些接口只取得 C++ 共享所有权，无需保留 JS 包装句柄。

```cpp
auto original = js.Get<std::shared_ptr<Counter>>("selected");
auto fromScript = js.Evaluate<std::shared_ptr<Counter>>("panel.current");
```

`null` 和 `undefined` 对应空指针。包装类型不匹配或借用的原生实例已过期时会报错。自定义的 `ValueConverter<T>::FromValue` 仍优先用于数据转换。

### C++ 和 JS 共享 DOM 节点

同一 context 内，以相同的注册类型 `T` 返回指向同一实例、共享同一个控制块的 `std::shared_ptr<T>` 时，只要旧包装仍可达，`getChild() === getChild()` 就成立。中间执行 GC 也不会改变存活对象的身份。按值返回、每次新建实例或转成 JSON 再读回都会得到独立对象。

不同 context 各自维护包装。即使它们共享堆并访问同一个原生节点，JS 添加的属性也只在各自的 context 可见。若宿主需要在 JS 放开所有引用后仍保留这些属性，可在宿主中持有 `auto handle = js.Wrap(child)`，不再需要时释放句柄。

宿主的树和它暴露给 JS 的查询函数都使用 `std::shared_ptr<T>`。JS 把包装传回 C++ 时，绑定会验证类型并取得原有的 `shared_ptr<T>`，树可直接保存它。下面用上面注册的 `Counter` 演示节点的身份与生命周期。

```cpp
auto child = std::make_shared<Counter>(40);
js.Bind("getChild", [&] { return child; });
js.Bind("appendChild", [&](std::shared_ptr<Counter> node) { child = std::move(node); });
js.Bind("removeChild", [&] { child.reset(); });

js.Run(R"JS(
    {
        const element = getChild();
        element.tag = "selected";
        if (element !== getChild() || getChild().tag !== "selected") {
            throw new Error("node identity changed");
        }

        removeChild();
        if (getChild() !== null || element.get() !== 40) throw new Error("invalid node lifetime");

        appendChild(element);
        if (element !== getChild()) throw new Error("node identity changed after reattachment");
    }
)JS");
child.reset();
js.CollectGarbage();
```

- JS 仍持有 `element` 时，重复查询得到同一个对象，保留 `===`、原型和附加的 JS 属性。从树中移除节点后，JS 手中的节点仍可调用和重新加入树。
- JS 和 C++ 的 `Object` 句柄都放开包装后，引擎可回收包装。如果树仍持有原生节点，未来查询可创建新包装，先前包装上的 JS 属性随旧包装一起回收。
- 树和 JS 都放开节点后，引擎在 GC 时清理包装和缓存记录，释放包装持有的 C++ 引用。原生对象在最后一份 `shared_ptr` 释放时析构。

如果需要让 JS 附加属性和节点在宿主树中的存活时间一致，可以由树的管理器按需保存包装句柄，移除节点时同步释放。下面的例子沿用上面的 `child` 和 `getChild()`。

```cpp
child = std::make_shared<Counter>(40);
{
    auto handle = js.Wrap(child);
    js.Run("getChild().tag = 'selected'");
    js.CollectGarbage();
    const bool retained = js.Evaluate<bool>("getChild().tag === 'selected'");
    // handle 离开作用域后，宿主不再保留这个 JS 包装。
}
child.reset();
js.CollectGarbage();
```

避免让节点自己强持有指向自身的 `Object`。包装通过 `shared_ptr` 持有节点，节点再持有包装，就会形成跨语言强引用环，必须由宿主主动打断。宿主释放节点所有权后，如果 JS 仍有引用，节点仍可正常使用。需要宿主销毁节点后立刻使原生方法失效时，从首次暴露起使用 `weak_ptr` 借用，且不要将同一个包装升级为共享所有权。已失效的包装仍可被 JS 引用，最后一个引用消失后才可回收。

#### 性能与复测

共享实例已有存活包装时直接复用，无需创建新的 JS 对象或 GC 记录。首次返回或旧包装已回收时，运行时使用注册类的实例模板和原型创建包装，绕过 `Value` 数据转换。按值返回只需一次共享存储分配，`shared_ptr` 复用已有的控制块，`unique_ptr` 转为共享所有权时需要创建控制块。

使用 C++ 构造函数的 `BindClass<T, Args...>()` 可以直接登记新实例。应用提供的工厂可能返回已有实例，因此会查询并复用它的包装。

V8 在 macOS ARM64 Release 低负载实测中，每项预热后采集 7 个样本，每个实例样本执行 20,000 次操作。以下是此前三轮运行的中位耗时范围。

- 回调按值返回原生实例并立刻调用一次方法，**149–160 ns/次**。
- 在 JS 里用 `new` 创建同类实例并调用同一个方法，**135–170 ns/次**。
- 返回整数的简单 C++ 函数，**22 ns/次**左右。该工作负载只执行普通回调。

这两种实例创建路径的实测区间重叠。机器负载和 GC 时机会影响结果。高频使用同一个实例时，JS 可以保存返回的对象并直接调用它的方法。宿主也可以持有 `Object` 句柄并直接返回它，直到宿主主动释放该句柄。

完成下文的 Release 构建配置后，可以复测同一组工作负载。

```sh
xmake build interpreter_bench
xmake run interpreter_bench
```

`Return native + method` 和 `new native + method` 测新建实例。`Return shared + method` 测共享实例的身份查找，`Return wrapped + method` 测直接返回已有 `Object` 句柄。[基准源码](../../benchmark/interpreter/interpreter-bench.cc)

`New isolate + script` 和 `Shared context + script` 对比两种启动方式，均包含执行第一个脚本与销毁该实例的耗时。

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

多次调用同一个全局函数时，用 `GetFunction<R>()` 只查找一次。返回的 C++ 可调用对象保存原函数，后续改写同名全局属性不会改变它。调用时没有显式接收者，需要保留 `this` 时使用 `CallMethod<R>()` 或按全局名称调用 `js.Call<R>()`。

```cpp
js.Run("globalThis.sum = (a, b) => a + b");
auto sum = js.GetFunction<int>("sum");
const int total = sum(40, 2);  // 42
```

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

最后一个 C++ 句柄释放后，引擎可以回收 JS 中也已不可达的对象。回调捕获的 C++ 状态和通过 `new` 创建的 C++ 实例在 GC 完成后释放。原生回调捕获 `Object` 会继续持有该 JS 对象。

## Value 类型查询

```cpp
using namespace XOS::Interpreter;
const Value value = js.Evaluate("({ count: 42 })");
const ValueType type = value.GetType();  // ValueType::OBJECT
const auto name = value.GetTypeName();   // "object"
if (value.IsObject()) {
    const Value* count = value.Find("count");
    if (count && count->IsNumber()) {
        const int result = FromValue<int>(*count);
    }
}
```

`GetType()`、`Is(ValueType::BUFFER)` 和各类判断直接检查存储标记。`GetTypeName()` 返回静态 `std::string_view`，可取 `null`、`bool`、`int64`、`uint64`、`double`、`string`、`array`、`object`、`buffer`。查询不会分配内存，也不会触发数据转换。

常用分类有 `IsNull()`、`IsBool()`、`IsNumber()`、`IsString()`、`IsArray()`、`IsObject()` 和 `IsBuffer()`。JS 数字在两个后端中可能存成不同数值类型，用 `IsNumber()` 统一判断。这里查询的是 C++ 数据快照，JS 的 `undefined` 和 `null` 都转为 `null`。要保留函数、原型和对象身份，请直接获取 `Object`。

## 共享 ArrayBuffer

### 宿主直接读写 JS 内存

```cpp
using namespace XOS::Interpreter;
js.Run("globalThis.data = new Uint8Array([1, 2, 3]).buffer");
if (js.SupportsBufferAccess()) {
    auto buffer = js.GetBuffer("data");
    std::uint8_t* address = buffer.Data();
    const std::size_t size = buffer.Size();
    if (size > 0) {
        address[0] = 42;
    }
    const int first = js.Evaluate<int>("new Uint8Array(data)[0]");  // 42

    js.Bind("clear", [](ArrayBuffer bytes) {
        for (auto& byte : bytes.Bytes()) {
            byte = 0;
        }
    });
    js.Run("clear(data)");
}
```

`Data()` 返回原内存地址，`Size()` 返回字节数，`Bytes()` 返回可写的 `std::span<std::uint8_t>`。空缓冲区长度为 0。**持有 `ArrayBuffer` 的时间必须覆盖所有裸指针和 span 的使用。** 直接从临时对象取裸指针或视图会被编译器拒绝。复制 `ArrayBuffer` 只增加共享引用。首次获取时引擎可能建立所有权记录，整个过程不复制字节内容。

| 场景 | 写法 |
| --- | --- |
| 获取全局缓冲区 | `js.GetBuffer("data")` 或 `js.Get<ArrayBuffer>("data")` |
| 从已有 JS 对象读取 | `object.GetBuffer("data")`，对象本身就是缓冲区时用 `object.GetBuffer()` |
| 从脚本或函数取得缓冲区 | `js.Evaluate<ArrayBuffer>("new ArrayBuffer(1024)")`、`js.Call<ArrayBuffer>("make")`、`fn.Call<ArrayBuffer>()` |
| 共享字节并创建新的 JS 包装 | `js.Bind("other", buffer)`、`js.ToObject(buffer)`，也可直接从 C++ 回调返回 `buffer` |
| 同时保持 JS 的 `===` 和附加属性 | `auto object = js.Get<Object>("data");`，重复传递 `object`，用 `object.GetBuffer()` 取内存 |
| 需要独立数据快照 | `auto value = js.Get<Value>("data");`，再用 `value.GetBuffer()` 借用快照中的只读字节 |

只接受仍连接到内存、长度固定且可写的普通 `ArrayBuffer`。对 TypedArray 或 DataView，应取其 `.buffer`，并按照 `.byteOffset` 和 `.byteLength` 限制访问范围。对已分离、可调整长度、不可变的缓冲区以及 `SharedArrayBuffer`，接口会拒绝访问。

JS 释放包装、触发 GC 或销毁解释器后，已有的 C++ `ArrayBuffer` 仍保留原内存，最后一个所有者释放时才回收。JS 执行 `transfer()` 后旧包装失效，已有 C++ 视图继续指向原分配。转移时若需要扩缩容或更改可写性，引擎可以创建独立存储。需要操作转移后的数据时，请获取新包装对应的视图。共享所有权不会同步并发读写，建议在解释器线程使用。

### 将宿主已有内存交给 JS

```cpp
if (js.SupportsSharedBuffer()) {
    constexpr std::size_t kSize = 1024 * 1024;
    auto memory = std::make_shared<std::uint8_t[]>(kSize);
    auto object = js.ShareBuffer(memory, kSize);
    js.Bind("pixels", object);
    js.Run("new Uint8Array(pixels)[0] = 255");
    const int first = memory[0];  // 255
}
```

`ShareBuffer()` 接受 `std::shared_ptr<std::uint8_t[]>` 或 `std::shared_ptr<std::byte[]>`。长度必须在实际可写范围内，地址必须保持固定。每块内存只注册一次，重复调用请复用返回的 `Object`。宿主可以提前释放自己的智能指针。自定义删除器应能在其他线程安全执行，并且不能调用解释器。

`SupportsBufferAccess()` 在 V8 和内置 QuickJS 上可用。`SupportsSharedBuffer()` 表示可直接接入宿主分配的内存，支持内置 QuickJS 和关闭内存沙箱的 V8。外部 QuickJS SDK 缺少安全固定内存所需的扩展，两项查询均为 `false`。无法共享时可以传 `std::span<const std::byte>` 或 `std::vector<std::byte>`，引擎会持有独立副本。

## JSON 与 C++ 对象转换

```cpp
using XOS::Interpreter::ParseJson;

auto value = ParseJson(R"({"title":"Panel","sizes":[320,640]})");
auto panel = js.ToObject(value);
auto json = panel.ToJson(2);
auto sizes = panel.Get<std::vector<int>>("sizes");
```

`ParseJson()` 可在创建解释器前调用，返回 `Value`，支持 JSON 对象、数组和标量。64 位有符号和无符号整数精确保留，小数和带指数的数字读为 `double`。重复键以后一个值为准，非法 JSON 会抛出带字节位置的异常。

`ToObject()` 将 `Value`、C++ 容器或业务结构体转成新的 JS 对象，`GetValue<T>()` 将 JS 对象转回独立的 C++ 数据。`ToJson()` 调用当前引擎的 JSON 序列化，支持 `toJSON`、属性 getter 和缩进。循环引用、未提供 `toJSON` 转换的 `BigInt` 以及无法生成 JSON 的根对象会抛出异常。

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

## 异常回调

用 `SetExceptionHandler()` 接收同步执行时传到 C++ 的 JS 异常。回调会收到错误消息、实际脚本名、行列号和可用的 JS 堆栈。即使回调本身抛出异常，原来的 C++ 调用仍会以 `std::runtime_error` 报告原始 JS 错误。

```cpp
#include <components/interpreter/interpreter.h>

#include <iostream>
#include <stdexcept>

int main() {
    XOS::Interpreter::Interpreter js;
    js.SetExceptionHandler([](const XOS::Interpreter::ScriptException& error) {
        std::cerr << error.source_name_ << ':' << error.line_ << ':' << error.column_
                  << ' ' << error.message_ << '\n';
        if (!error.stack_.empty()) {
            std::cerr << error.stack_ << '\n';
        }
    });

    try {
        js.Run("throw new Error('无法打开文档');", "document.js");
    } catch (const std::runtime_error&) {
        return 1;
    }
    return 0;
}
```

- 每个 context 单独设置回调，回调在解释器线程上同步执行。再次设置会替换当前回调，传入空回调 `js.SetExceptionHandler({})` 会清除它。
- 语法错误、执行错误、函数和属性访问中传到 C++ 的异常都会通知。JS 自己捕获的异常不会通知。异步 Promise 拒绝由 JS 的 `.catch()` 处理。
- 行号和列号从 1 开始，未知时为 0。堆栈不可用时为空。需要在回调返回后保留诊断时，可复制 `ScriptException`。

## GC 和内存统计

```cpp
const auto before = js.GetMemoryStats();
js.CollectGarbage();
const auto after = js.GetMemoryStats();
```

`CollectGarbage()` 请求引擎回收当前运行时中不可达的对象，包括共享同一堆的其他 context。C++ 仍持有的句柄、JS 全局对象及其他有效 JS 引用都会保留。引擎回收包装对象后，解释器释放它持有的 C++ 实例和回调捕获。宿主另外持有的 `std::shared_ptr` 会按正常共享所有权规则继续存在。

大量临时包装仍可能造成 GC 前的内存峰值。普通执行由引擎决定何时触发 GC。长脚本持续创建包装时，解释器会在下一次创建包装时释放已被 GC 回收的包装所持有的原生引用。在宿主发起的大批量处理中，可以分批执行脚本，并按需在批次之间调用 `CollectGarbage()`。

QuickJS 采用引用计数和循环引用回收。内置版本可设置 `--interpreter_quickjs_generational=y` 试用分代循环回收，默认关闭。自动回收优先检查新对象，老对象指向新对象的引用仍计入存活判断。至多连续进行三次局部回收，遇到跨代引用计数降至零、新建的 WeakMap 或堆显著增长时扩大为全堆回收。跨代循环可能延后释放。主动调用 `CollectGarbage()` 始终执行全堆回收并清理调用上下文的脚本缓存。V8 使用自身的 GC 策略。

分代开关只在创建运行时时设置回收策略，解释执行和对象分配共用相同的代码。没有循环的临时对象通常在最后一次引用释放时就能回收。只有自动循环回收实际占用较多时间时，减少扫描范围才可能带来明显收益。设置硬内存上限后，自动回收也会扫描全堆。建议先用业务脚本对比吞吐量、内存峰值和停顿时间，再决定是否开启。

`GetMemoryStats()` 以字节为单位。QuickJS 的 `used_heap_bytes_` 是包含外部缓冲区的逻辑用量估算，`malloced_bytes_` 保留分配器原始计数，`total_heap_bytes_` 取两者较大值，`heap_limit_bytes_` 为 0 表示未设置限制。V8 单列外部内存、物理内存和持久句柄用量等信息。引擎未提供的字段为 0，不能将各字段简单相加。原生业务资源另由宿主记账，进程 RSS 由操作系统提供。

## 数据转换和扩展

- 参数、返回值、绑定值和读取结果都可使用布尔值、64 位以内的整数、`float`、`double`、UTF-8 字符串、枚举、`std::optional`、`std::vector`、`std::array`、字符串键的 `std::map` 和 `std::unordered_map`。容器可以嵌套。回调中的 `std::string_view` 只在当次调用内有效。`Value` 复用 `XOS::Val::Value`，适合形状由脚本决定的数据。
- C++ 容器作为普通 JS 数组或对象发布。JS 的 TypedArray 和 Set 可以读成数组，字符串键的 Map 可以读成对象。JS `null`、`undefined` 和数组空位可读为空的 `optional`。`void` 返回 JS `null`。超出 JS 安全整数范围的 C++ 整数使用 `BigInt`。转换会检查类型和数值范围，拒绝循环引用、超过 64 层的容器及超过 100 万个节点的 JS 值。
- 为业务类型特化 `XOS::Interpreter::ValueConverter<T>`，可分别提供 `static Value ToValue(const T&)` 和 `static T FromValue(const Value&)`。同一套转换适用于类的构造参数、方法、函数及对象属性。
- 固定签名先检查实参数量，再按目标 C++ 类型转换。JS Number 能精确表示为 `int32_t` 时可直接传给对应参数。需要可变参数时，声明一个 `std::span<const Value>` 参数即可接收当次调用的全部数据参数。需要保留转换数据时才准备缓冲，短参数列表使用栈空间。传递 `Object` 时直接复用现有 JS 对象。分组绑定只进入一次 JS 上下文。
- Val 的 `Value::Buffer()`、C++ 字节 span 和 `std::vector<std::byte>` 可发布为 JS `ArrayBuffer`。向 `Bind`、`Set`、`Call`、`New` 和 `ToObject` 直接传入字节 span 或 `std::vector<std::byte>`，会把字节一次复制到引擎的独立缓冲区。同步传入的字节和字符串需要在参数转换期间保持有效。C++ 可将 `ArrayBuffer`、`DataView` 和 8 位无符号 TypedArray 读为独立数据，也可用 `Object` 保留原 JS 对象。
- 已准备好的 `std::vector<Value>` 可以用 `Bind(name, std::move(items))` 交给转换层复用数组存储。JS 会持有自己的数组，已有 JS 对象需要共享身份时使用 `Object`。
- C++ 回调抛出的异常可以在 JS 中捕获。`Evaluate()` 和 `EvaluateObject()` 报告脚本错误时会包含源文件名和行号。

内置 QuickJS 在未设置堆上限时按需缓存 0 到 127 的十进制字符串，另保留最多 128 个短浮点格式化结果，每个最多 32 个字符。命中时会核对数值位模式、精度和格式。小型 BigInt 按长度复用临时存储，最多保留 8 个非空长度各一块。全堆回收开始时释放这些缓存。同一堆的多个上下文共用这部分空间。

## 复测 QuickJS 上游基准

将原版 QuickJS-NG v0.15.1 解压到独立目录。使用 Python 3、CMake 和本机 C 编译器执行以下命令。

```sh
python3 benchmark/interpreter/quickjs-bench.py /path/to/quickjs-0.15.1 --rounds 3 --report quickjs-bench.csv
```

脚本用相同 Release 配置构建两套 CLI，执行上游 `api-test` 和 `tests.conf`，交替运行原版 `tests/microbench.js` 默认启用的 57 项。CSV 记录每轮数据、各项中位数及原版耗时除以修改版耗时的比值。另加 `--require-10x` 可要求每一项都达到 10 倍。项目的 `interpreter_bench` 另测绑定、缓存、数组传递和启动耗时，两套成绩分开统计。

要单独看分代回收的影响，加入 `--compare-gc`。脚本会轮换原版、内置默认版和内置分代版的执行顺序，分别记录三组对照。上游校验使用版本自带的本地测试集，未包含完整的 ECMAScript Test262。

```sh
python3 benchmark/interpreter/quickjs-bench.py /path/to/quickjs-0.15.1 \
    --rounds 3 --compare-gc --report quickjs.csv
```

| 文件 | 读法 |
| --- | --- |
| `quickjs.csv` | 原版耗时除以内置默认版耗时 |
| `quickjs-generational.csv` | 原版耗时除以内置分代版耗时 |
| `quickjs-gc.csv` | 内置默认版耗时除以分代版耗时。大于 1 表示开启分代后更快 |
| `quickjs-allocations.csv` | 在独立进程中分别保留 1 个和 6 万个对象，记录创建 100 万个循环对象、替换 100 万个短命对象和连续 12 次全堆回收的耗时，单位为毫秒 |

源码来自 [QuickJS-NG v0.15.1](https://github.com/quickjs-ng/quickjs/tree/v0.15.1)，基准会检查原版 `quickjs.c` 和 `tests/microbench.js` 的 SHA-256。内置版保留引擎及其许可证，修改集中在 `quickjs/upstream/quickjs.c` 和 `quickjs/upstream/quickjs-opcode.h`。CLI 对照不启用 Inspector 和宿主绑定。

## 构建

在仓库主构建中用 `xmake f --interpreter=y` 启用目标，使用方添加 `add_deps("interpreter")` 并启用 C++ 异常。单独构建和验证：

```sh
xmake f --interpreter_only=y -m release
xmake build interpreter
python3 benchmark/run-clean.py --interpreter_only=y -m release -- xmake test interpreter_tests/bindings
```

配置好 Release 构建后运行 `xmake build interpreter_bench` 和 `xmake run interpreter_bench`。基准输出双向调用、类方法、实例返回和构造、数组转换和二进制绑定的预热后中位耗时，单位为 `ns/op`。

`Read 1 MiB snapshot` 与 `Read 1 MiB pinned` 都从同一个现有 JS 对象读取长度和最后一个字节。前者每次生成独立的 `Value`，后者复用已固定的存储。`Call 1 MiB buffer` 每次传入一个普通字节容器，`Call 1 MiB shared` 复用预先创建的 JS 包装，并在每次调用前改变末字节。共享测试不计首次创建成本，结果只代表获取内存和调用的开销。处理完整 1 MiB 数据的业务耗时需要另外测量。

- macOS 默认选择标准 Homebrew 路径下 `brew install node` 提供的 V8 头文件和共享库。运行脚本直接调用 V8 C++ API。
- Linux 和 Windows 默认使用 xmake 的 V8 13.5.212.10 静态包。ARM64 目标通过 `--interpreter_v8_root` 指定匹配的 SDK，缺少 SDK 时使用回退版本。Windows 默认包使用 VS 2022 和 `MT` 运行库，配置时传入 `--runtimes=MT`。
- 三个平台均可通过 `--interpreter_v8_root=/path/to/sdk` 使用匹配目标架构的本地 V8 SDK。SDK 包含 `include/v8.h`、`include/libplatform/` 和 `lib/`，启动快照及 ICU 数据应内置到库中，或在构建 V8 时关闭 ICU。默认链接 `v8_monolith`，可用 `--interpreter_v8_libs` 指定逗号分隔的库名，并用 `--interpreter_v8_defines` 提供与该 SDK 一致的 V8 ABI 宏。

在 Windows 上升级本地 V8 时，请将同一次构建的头文件、静态库和 ABI 宏一起替换。保持上游源码和头文件原样。若编译器的标准库版本过旧，请换用匹配的工具集。若仅在链接时缺少 `__std_*` 符号，可用 `--linkdirs` 指定构建 V8 时使用的 MSVC 库目录。

例如，将逗号分隔的 ABI 宏列表保存为 SDK 根目录下的 `v8-defines.txt` 后，可在项目根目录用 PowerShell 验证本地 SDK。以下示例为 x64 指定了单独的 MSVC 14.39 库目录，已有匹配工具集时可省略 `$vcLib` 和 `--linkdirs`。

```powershell
$sdk = (Resolve-Path 'build/v8/sdk').Path
$vcLib = (Resolve-Path 'build/v8/toolchain/VC/Tools/MSVC/14.39.33519/lib/x64').Path
$defs = (Get-Content -LiteralPath "$sdk/v8-defines.txt" -Raw).Trim()
xmake f --interpreter_only=y --interpreter_engine=v8 "--interpreter_v8_root=$sdk" "--interpreter_v8_defines=$defs" --interpreter_inspector=n --runtimes=MT "--linkdirs=$vcLib" -m release
xmake test interpreter_tests/bindings interpreter_binding_tests/extensions interpreter_support_tests/support
```

链接可选的 `inspector` 后，把解释器传给独立的 `Inspector::Server` 即可启动本机调试端口。 [Chrome DevTools 接入说明](inspector/README.md)
