# Interpreter

`interpreter` 是桌面端 C++20 静态库。构造 `Interpreter` 即可执行 JavaScript，脚本状态会跨调用保留。默认构造会创建独立的 V8 isolate。实例和对象句柄由创建它们的线程使用和释放。

## 在同一个 isolate 快速创建上下文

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

`CreateContext()` 只创建新的 JS 环境，复用已有 isolate 和堆。三个实例各自维护全局变量、原型、绑定、微任务队列和 JS 对象句柄。要把数据传给另一个 context，可以传普通 C++ 数据或重新绑定同一个原生智能指针。

共享同一个 isolate 的实例在同一线程上使用和释放，创建它们的实例可以先销毁。最后一个 context 关闭后，解释器释放 isolate。需要不同线程并行执行时，分别默认构造 `Interpreter`。

`CollectGarbage()` 会回收整个共享堆中的不可达对象。context 关闭时会清理其绑定和持久句柄，宿主保存的该 context 的 `Object` 句柄随即失效。宿主持有的原生 `shared_ptr` 仍按共享所有权存活。

`GetMemoryStats()` 的堆数据由这些实例共享，绑定实例数和 C++ 对象句柄数以当前 context 为准。每个 isolate 同时支持一个 Inspector。结束调试后释放 `Inspector::Server`，它会放开对被调试 context 的持有。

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

## 启动时挂载扩展

在宿主的 xmake 目标中使用 `add_deps("interpreter_binding")`。创建解释器后、运行应用脚本前，调用 `InstallAll(js)` 注册全部扩展，也可以用 `Console::Install(js)` 和 `Performance::Install(js)` 按需挂载。通过 `CreateContext()` 创建的上下文独立选择扩展。每个上下文中，同一扩展只需挂载一次。

```cpp
#include <components/interpreter-binding/interpreter-binding.h>
#include <components/interpreter/interpreter.h>

int main() {
    XOS::Interpreter::Interpreter js;
    XOS::InterpreterBinding::InstallAll(js);
    js.Run("console.log('启动耗时', performance.now(), 'ms');");
}
```

`console` 支持 `debug`、`log`、`info`、`warn` 和 `error`。默认将 `warn` 和 `error` 写入标准错误，其余写入标准输出。`InstallAll()` 和 `Console::Install()` 都支持传入接收 `(level, message)` 的宿主回调。宿主消息将各参数转换为字符串并用空格连接，V8 仍接收原始参数。

`performance.now()` 返回从挂载起累计的单调毫秒数。`performance.timeOrigin` 返回挂载时的 Unix 时间戳，单位同样为毫秒。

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

构造需要注入宿主依赖时，可以使用 `BindClass<T>(name, factory, methods)`。工厂可捕获宿主状态，并返回共享或独占智能指针。没有方法需要注册时可省略 `methods`。

`Bind(name, object, methods)` 为该对象单独指定方法。需要复用已注册的类原型和对象身份时，直接使用 `Bind(name, object)`。

`js.New(name, args...)` 直接实例化 `globalThis` 上的构造器。已持有构造器句柄时，使用 `constructor.New(args...)`。两者都接受 C++ 数据或同一解释器的 JS 对象作为参数。

### 从 C++ 回调返回实例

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

每个解释器按 C++ 类型、地址和智能指针的控制块识别同一个实例。返回 `shared_ptr` 时，已有的借用包装会原地获得共享所有权。返回 `weak_ptr` 会沿用已有包装的所有权。V8 回收包装时会移除身份记录，并释放包装持有的原生所有权。`js.Wrap(ptr)` 可直接取得包装的 C++ `Object` 句柄，适合宿主主动保存并重复使用同一 JS 对象。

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

宿主的树和它暴露给 JS 的查询函数都使用 `std::shared_ptr<T>`。JS 把包装传回 C++ 时，绑定会验证类型并取得原有的 `shared_ptr<T>`，树可直接保存它。下面用上面注册的 `Counter` 演示节点的身份与生命周期。

```cpp
auto child = std::make_shared<Counter>(40);
js.Bind("getChild", [&] { return child; });
js.Bind("appendChild", [&](std::shared_ptr<Counter> node) { child = std::move(node); });
js.Bind("removeChild", [&] { child.reset(); });

js.Run(R"JS(
    {
        const element = getChild();
        if (element !== getChild()) throw new Error("node identity changed");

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
- JS 和 C++ 的 `Object` 句柄都放开包装后，V8 可回收包装。如果树仍持有原生节点，未来查询可创建新包装，先前包装上的 JS 属性随旧包装一起回收。
- 树和 JS 都放开节点后，V8 在 GC 时清理包装和缓存记录，释放包装持有的 C++ 引用。原生对象在最后一份 `shared_ptr` 释放时析构。

DOM 树保存原生智能指针即可。解释器的身份缓存用弱 JS 引用。如果节点又通过宿主的 `Object` 句柄强持有自己的包装，会形成跨语言的强引用环，需在宿主拆除这条反向引用。

#### 性能与复测

共享实例已有存活包装时直接复用，无需创建新的 V8 对象或 GC 记录。首次返回或旧包装已回收时，运行时使用注册类的实例模板和原型创建包装，绕过 `Value` 数据转换。按值返回只需一次共享存储分配，`shared_ptr` 复用已有的控制块，`unique_ptr` 转为共享所有权时需要创建控制块。

使用 C++ 构造函数的 `BindClass<T, Args...>()` 可以直接登记新实例。应用提供的工厂可能返回已有实例，因此会查询并复用它的包装。

macOS ARM64 Release 低负载实测中，每项预热后采集 7 个样本，每个实例样本执行 20,000 次操作。以下是此前三轮运行的中位耗时范围。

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

`CollectGarbage()` 请求 V8 回收当前 isolate 中不可达的对象，包括共享同一堆的其他 context。C++ 仍持有的句柄、JS 全局对象及其他有效 JS 引用都会保留。V8 回收包装对象后，解释器释放它持有的 C++ 实例和回调捕获。宿主另外持有的 `std::shared_ptr` 会按正常共享所有权规则继续存在。

大量临时包装仍可能造成 GC 前的内存峰值。普通执行由 V8 决定何时触发 GC。长脚本持续创建包装时，解释器会在下一次创建包装时释放已被 GC 回收的包装所持有的原生引用。在宿主发起的大批量处理中，可以分批执行脚本，并按需在批次之间调用 `CollectGarbage()`。

`GetMemoryStats()` 返回当前 isolate 的堆用量、堆容量和上限、已向 V8 记账的外部内存、V8 原生内存、持久句柄及上下文计数。内存数量以字节为单位。C++ 节点自身及其纹理、缓冲等业务资源按宿主分配器记账。进程级 RSS 由操作系统提供。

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
