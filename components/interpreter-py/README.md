# interpreter-py

在 C++20 宿主中运行 Python 3，也可以让脚本调用 C++ 函数、操作已有实例、导入原生包。宿主只需依赖 `interpreter-py` 并包含 `<components/interpreter-py/interpreter.h>`，无需包含 `Python.h` 或手动管理引用计数。

[接入工程](#宿主只链接-interpreter-py) · [包和子包](#可导入的包和子包) · [类和实例](#c-类和已有对象) · [双向持有](#双向调用和持有) · [TraceReferences](#tracereferences) · [类型转换](#类型和错误) · [性能基准](#如何解读基准)

## 最小可运行示例

```cpp
#include <components/interpreter-py/interpreter.h>

#include <cstdint>
#include <iostream>

namespace Py = XOS::Python;

std::int64_t Add(int a, int b) noexcept {
    return static_cast<std::int64_t>(a) + b;
}

int main() {
    Py::Interpreter py;
    py.Bind<&Add>("add")
      .Bind("base", 40)
      .Bind("scale", [factor = 2](int n) { return factor * n; });

    py.Run("def answer(n): return add(base, scale(n))");
    std::cout << py.Call<int>("answer", 1) << '\n';        // 42
    std::cout << py.Evaluate<int>("add(20, 22)") << '\n';  // 42
}
```

程序输出两行 `42`。第一行由宿主调用脚本函数 `answer`，脚本再调用原生函数 `scale` 和 `add`。第二行由宿主直接求值。

在仓库根目录运行以下命令可以分别验证绑定、对比静态库和共享库的调用耗时。每条命令都使用独立的临时目录，结束后自动清理。

```sh
python3 benchmark/run-clean.py --interpreter_py_only=y -m release
python3 benchmark/run-clean.py --interpreter_py_only=y -m release -- xmake run interpreter_py_bench
python3 benchmark/run-clean.py --interpreter_py_only=y --interpreter_py_shared=y -m release -- xmake run interpreter_py_bench
```

## 宿主只链接 interpreter-py

完整工程用 `xmake f --interpreter_py=y -m release` 打开模块。支持异常的 C++20 业务目标只需添加一个依赖。Python 头文件路径和库名都由模块处理。

```lua
add_deps("interpreter-py")
```

仓库内默认使用静态库，xmake 自动传递底层链接依赖。高频调用建议在宿主的 Release 配置中开启 `set_policy("build.optimization.lto", true)`，以便跨文件内联。仓库内也可用 `--interpreter_py_shared=y` 构建共享库。

独立构建默认生成共享库。下面以 macOS 为例，在仓库根目录将最小示例保存为 `main.cc` 后，宿主直接链接安装目录里的 `interpreter-py`。

```sh
xmake f -P components/interpreter-py -m release
xmake build -P components/interpreter-py interpreter-py
xmake install -P components/interpreter-py -o "$PWD/build/python-sdk" interpreter-py
clang++ -std=c++20 -O3 main.cc -Ibuild/python-sdk/include -Lbuild/python-sdk/lib \
    -Wl,-rpath,"$PWD/build/python-sdk/lib" -linterpreter-py -o build/python-host
./build/python-host
```

构建模块时默认从 `python3` 获取开发头文件和库目录，Windows 默认用 `python`。可传 `--interpreter_py_python=/absolute/path/to/python3` 选择安装。需要带 GIL 的 CPython 3 和同版本同架构的开发库。共享库把 CPython 链接依赖留在模块内部，运行时仍需能找到对应版本的 Python 动态库和标准库。宿主和模块要使用兼容的 C++ ABI。

## 常用操作

除标注为独立程序的示例外，以下代码段可分别放在最小示例的 `main` 末尾，沿用已有的 `Py`、`py` 和 `Add`。

```cpp
py.Run("total = 0");
auto step = py.Compile("total += 1", "step.py");
py.Run(step);
py.Run(step);
int total = py.Get<int>("total");                 // 2

auto math = py.Import("math");
double root = math.CallMethod<double>("sqrt", 81);
py.Bind("math", math);                           // 脚本也能访问这个模块

py.Module("host").Bind<&Add>("add").Bind("limit", 100);
int sum = py.Evaluate<int>("host.add(1, host.limit)");

auto data = py.Evaluate("{'items': [10, 20]}");
auto items = data.Item("items");
items.SetItem(1, 42).CallMethod<void>("append", 99);
int item = items.Item<int>(1);                   // 42
py.Bind("data", data);                           // 保留同一对象
```

- `Run` 执行语句，`Evaluate<T>` 计算表达式。已有脚本文件时，调用 `py.RunFile("scripts/init.py")` 会设置 `__file__`，异常回溯也会显示文件路径。
- `Evaluate`、`Get` 和 `Call` 省略结果类型时返回持有强引用的 `Py::Object`，用 `As<T>()` 取出 C++ 值。`Call<void>` 会丢弃结果并检查调用是否成功。
- `Get` 和 `Set` 访问对象属性，`Item` 和 `SetItem` 访问下标。用 `Is` 比较对象身份，`IsNone` 判断空值。

每个 `Interpreter` 有独立的全局字典。不同上下文共享主解释器、内置模块和导入缓存。`Module("host")` 把对象放入当前全局字典，脚本直接使用 `host.add(...)` 即可。它不会修改进程的 `sys.modules`。请只执行信任的脚本。

## 可导入的包和子包

```cpp
struct Reading {
    explicit Reading(int value) : value_(value) {}
    int Get() const { return value_; }
    int value_;
};

auto tools = py.Package("pet_native.tools");
tools.Bind("limit", 100).Bind<&Add>("add");
tools.BindClass<Reading, int>("Reading")
     .Method<&Reading::Get>("get")
     .Property<&Reading::value_>("value");

py.Run(R"PY(
import pet_native.tools
from pet_native.tools import Reading, add, limit
assert Reading(add(40, 2)).get() == 42
assert pet_native.tools.limit == limit
)PY");
```

`Package` 自动创建缺失的父包，同一上下文可以重复打开。包在进程的导入缓存中可见。遇到其他上下文已注册的同名模块或冲突的父包属性会报错。创建者销毁时移除仍指向原包的注册项，已经导入的对象可以继续使用。现有第三方包可以通过 `py.Import("包名")` 取得，再用 `Bind` 设置别名。

## 关键字、可选参数和可变参数

固定签名直接按位置取参。在回调末尾声明 `const Py::Arguments&` 可以接收其余位置参数和关键字参数。

```cpp
py.Bind("scale_by", [](const Py::Arguments& args) {
    int value = args.Get<int>(0, "value");
    int factor = args.GetOr<int>(1, "factor", 2);
    return value * factor;
});
py.Run("assert scale_by(21) == scale_by(value=14, factor=3) == 42");

py.Run("def label(value, *, unit): return str(value) + unit");
auto keywords = Py::Object::Dict();
keywords.SetItem("unit", "ms");
auto label = py.Get("label").CallWith<std::string>(std::tuple{42}, keywords);
```

`Size()` 统计剩余位置参数，`Get<T>(i)` 逐项读取，`Keywords()` 取得完整关键字字典。重复提供同一位置和关键字会报错。动态回调自行决定如何处理额外输入。宿主也可用 `Object::From(value)` 预先构造可复用的 Python 值。

## C++ 类和已有对象

```cpp
struct Counter {
    explicit Counter(int start) : value_(start) {}

    int Add(int delta) { return value_ += delta; }
    int Get() const noexcept { return value_; }
    void Set(int value) {
        if (value > limit_) {
            throw std::out_of_range("reading exceeds limit");
        }
        value_ = value;
    }

    int value_;
    const int limit_ = 100;
};

auto counter = py.BindClass<Counter, int>("Counter");
counter.Method<&Counter::Add>("add")
       .Method<&Counter::Get>("get")
       .Method<&Counter::Add>("__call__")
       .Property<&Counter::Get, &Counter::Set>("reading")
       .Property<&Counter::value_>("value")
       .Property<&Counter::limit_>("limit")
       .StaticMethod<&Add>("sum");

auto native = std::make_shared<Counter>(40);
auto wrapped = counter.Wrap(native);
py.Bind("counter", wrapped).Bind("alias", wrapped);
py.Run(R"PY(
assert counter is alias
counter.value = 41
assert counter.add(1) == 42
counter.reading = 40
assert counter(2) == counter.reading == 42
assert Counter(10).get() == 10
)PY");

int reading = native->Get();                     // 42
auto same = wrapped.As<std::shared_ptr<Counter>>();
auto another = py.Call("Counter", 7);
another.Set("value", 8);
```

`BindClass<T, Args...>` 指定构造参数，在共享存储中直接构造 `T`。如果 `T` 没有默认构造函数，省略构造参数的 `BindClass<T>` 只允许宿主用 `Wrap` 提供实例。成员调用会检查接收者的 C++ 类型。用 `Wrap` 共享已有实例，复用返回的 `Object` 可以保留 Python 身份。返回对象的原生函数也可以直接返回 `counter.Wrap(...)`。

`Property<&Counter::value_>` 直接读写字段，常量和借用视图只读。`Property<&Counter::Get, &Counter::Set>` 通过成员函数访问，省略 setter 即为只读。示例将两种方式放在一起演示。要保证所有赋值都经过校验，只公开 `reading`。特殊方法也可以直接注册，例如 `__call__` 让实例支持 `counter(2)`。

## 双向调用和持有

先确定谁需要让对象保持存活，再选择持有方式。

| 场景 | 推荐写法 | 生命周期 |
| --- | --- | --- |
| 宿主缓存脚本对象或函数 | `py.Get("fn")` 或 `py.GetFunction<int>("fn")` | 即使脚本覆盖原名称，宿主仍持有原对象 |
| 脚本访问已有的 C++ 实例 | `type.Wrap(shared)` | 包装对象与宿主共享原生实例 |
| 原生函数需要固定的脚本接收者 | `py.Bind(name, receiver, fn)` | 绑定函数强持有接收者，回收器能追踪这条引用 |
| C++ 实例与脚本回调互相强持有 | [`TraceReferences()`](#tracereferences) | 外部持有者释放后，回收器可以清理不可达的环 |
| 目标存在时才调用 | [`object.Weak()`](#只需回指时用弱引用) | 目标释放后，弱引用返回 `None` |

### 给原生函数绑定接收者

用三参数 `Bind` 让 Python 垃圾回收器能追踪接收者。全局、模块和包都支持这种写法。脚本传入的参数从 C++ 签名的第二项开始。

```cpp
py.Run("def twice(n): return n * 2");
py.Bind("forward", py.Get("twice"), [](const Py::Object& fn, int n) {
    return fn.Call<int>(n);
});
py.Run("assert forward(21) == 42");
```

### TraceReferences

当 C++ 实例保存了脚本回调，而回调又持有该实例时，单独删除脚本变量仍会留下一个环。业务类通过 `TraceReferences()` 告诉回收器自己持有哪些脚本对象。只保存数值、字符串等普通数据的类可以省略这个方法。

**声明规则**

- 定义公开的无参成员函数 `auto TraceReferences() noexcept`。绑定模板在编译期识别它，无需继承基类或额外注册。
- 用 `std::tie` 返回字段引用。支持 `Object` 和 `std::optional<Object>`。有多个字段时可以写 `return std::tie(callback_, owner_);`。每个强引用字段列一次，即使两个字段指向同一个对象也要分别列出。
- 回收期间只返回引用，不能修改字段、调用脚本或抛出异常。`Property` 控制脚本能否访问字段，`TraceReferences` 控制回收器能否看到字段。私有字段也应列出。

**从旧版迁移时，请将业务类中带语言前缀的旧方法改名为 `TraceReferences`。** 保留 `noexcept` 和原有的 `std::tie(...)`，重新编译绑定该类的目标。只保留旧名称的类仍可能编译通过，但绑定层会跳过这些字段，导致引用环无法回收。

下面是一个独立程序。将它保存为 `main.cc`，即可使用[共享库接入命令](#宿主只链接-interpreter-py)编译。示例同时检查 C++ 实例和脚本包装对象的生命周期。

```cpp
#include <components/interpreter-py/interpreter.h>

#include <iostream>
#include <memory>
#include <optional>
#include <tuple>

namespace Py = XOS::Python;
using Py::Object;

struct Peer {
    std::optional<Object> callback_;

    auto TraceReferences() noexcept {
        return std::tie(callback_);
    }

    int Invoke(int n) const {
        return callback_.value().Call<int>(n);
    }
};

int main() {
    Py::Interpreter py;
    auto peers = py.BindClass<Peer>("Peer");
    peers.Property<&Peer::callback_>("callback").Method<&Peer::Invoke>("invoke");

    auto host = std::make_shared<Peer>();
    std::weak_ptr<Peer> weakHost = host;
    py.Bind("peer", peers.Wrap(host));
    auto weakPeer = py.Get("peer").Weak();

    py.Run(R"PY(
peer.callback = lambda n, owner=peer: n + (owner is not None)
assert peer.invoke(41) == 42
del peer
)PY");

    py.CollectGarbage();
    {
        Py::Lock lock;
        if (weakPeer.Call().IsNone() || host->Invoke(41) != 42) {
            return 1;
        }
        std::cout << "callback = 42\n";
    }

    host.reset();
    py.CollectGarbage();
    if (!weakHost.expired() || !weakPeer.Call().IsNone()) {
        return 2;
    }
    std::cout << "both released\n";
}
```

**两次回收分别验证什么**

1. `owner=peer` 把包装对象存进回调的默认参数，`Peer::callback_` 又保存着回调。`del peer` 删除全局名称后，宿主的 `host` 仍持有实例。第一次回收后，回调仍能执行，程序输出 `callback = 42`。
2. `host.reset()` 释放最后一个外部原生持有者。此时没有其他强引用指向这个环。第二次回收后，`weakHost.expired()` 和 `weakPeer.Call().IsNone()` 都为真，程序输出 `both released` 并以 0 退出。

`CollectGarbage()` 在这里用于确定检查时机。正常使用时可由运行时自动回收。直接从宿主读写这些字段时应持有 `Py::Lock`。

**运行成本**　绑定层通过 C++20 的 `requires` 和 `if constexpr` 识别方法。未声明该方法的类跳过包装对象的身份查找。对可追踪实例，`Wrap` 在同一绑定类和共享所有者下复用仍然存活的包装对象，避免重复计算引用。回收器遍历实例时才读取字段，普通成员调用无需枚举引用。

**排查未释放的对象**　如果第二次检查失败，先确认局部 `Object`、缓存的绑定方法、脚本全局变量或其他 `shared_ptr` 是否仍持有实例，再检查 `TraceReferences()` 是否漏掉字段。用弱引用观察释放结果，避免检查代码本身延长对象的生命周期。

### 只需回指时用弱引用

```cpp
py.Run("def temporary(n): return n * 2");
auto weakTarget = py.Get("temporary").Weak();
py.Bind("try_twice", [weakTarget](int n) {
    auto target = weakTarget.Call();
    return target.IsNone() ? 0 : target.Call<int>(n);
});
py.Run("assert try_twice(21) == 42\ndel temporary");
py.CollectGarbage();
py.Run("assert try_twice(21) == 0");
```

`Weak()` 返回可调用的 Python 弱引用，目标释放后调用得到 `None`。目标类型必须支持弱引用。普通 lambda 的捕获列表和 C++ 容器不会被 Python 自动扫描。会形成环的关系请使用上述显式接收者、可追踪字段或弱引用。纯 C++ 的 `shared_ptr` 环仍需使用 `std::weak_ptr` 断开。引用捕获的宿主变量必须活到最后一次回调结束。

## 类型和错误

| C++ 接口 | Python 表示及约束 |
| --- | --- |
| `bool` | 只接受 `True` 和 `False` |
| 整数、枚举 | `int`，检查目标范围和符号，拒绝布尔值和小数 |
| `float`、`double` | `float` 或 `int`，检查浮点缩窄溢出 |
| `std::string` | `str`，UTF-8，保留内嵌空字符 |
| `std::string_view` | 回调期间借用 UTF-8，仅在本次调用有效 |
| `std::vector<std::byte>` | `bytes`，取得独立副本 |
| `std::span<const std::byte>` | 回调直接借用不可变 `bytes` 的存储 |
| `std::optional<T>`、`nullptr` | 可选值和 `None` |
| `std::vector<T>` | 写入 `list`，读取 `list` 或 `tuple` |
| `std::tuple`、`std::pair`、`std::array` | 按位置转换，读取时核对长度 |
| `std::map`、`std::unordered_map` | `dict`，递归转换键和值 |
| `Py::Object` | 任意 Python 对象，保留身份 |
| `std::shared_ptr<T>` | 读取类型匹配的原生实例，写入用 `Class<T>::Wrap` |

重载函数需要先选定签名，泛型 lambda 可以用带具体参数类型的 lambda 包一层。需要长期保留输入时使用拥有数据的类型。字符串和字节视图不应保存到构造出的对象或异步任务里。

```cpp
try {
    py.Run("raise ValueError('invalid input')", "job.py");
} catch (const Py::Error& error) {
    std::cerr << error.Type() << '\n' << error.what();
}
```

Python 异常包含类型和回溯。嵌套调用将原异常传回 Python。原生回调中的 `std::invalid_argument`、`std::overflow_error`、`std::out_of_range` 分别映射为 `TypeError`、`OverflowError`、`IndexError`。其他常规 C++ 异常映射为 `RuntimeError`。宿主侧的类型和范围检查也可能直接抛出 C++ 标准异常。

## 高频调用

```cpp
auto answer = py.GetFunction<int>("answer");
int single = answer(1);                          // 缓存函数，自动加锁

auto target = py.Get("answer");
std::int64_t sum = 0;
{
    Py::Lock lock;
    for (int i = 0; i < 100000; ++i) {
        sum += target.CallLocked<int>(lock, i);
    }
}
```

- 绑定固定目标时用 `Bind<&Add>` 或无捕获 lambda。模板按签名展开，没有中间动态值、字符串序列化或额外的函数表分发。捕获 lambda 的状态在注册时保存，调用期间直接借用。
- 循环中缓存可调用对象。用 `CallLocked` 时，同一线程上的 `Lock` 必须覆盖整个调用。等待另一个需要 Python 的线程前先退出该作用域。
- 共享库对常用的同类型数值调用预先生成入口。宿主调用 Python 时，返回值和 0～4 个参数同为 `int`、`unsigned`、`std::int64_t`、`std::uint64_t`、`float` 或 `double` 时，只跨一次库边界。Python 回调同时转换 2～4 个同类型数值参数。其他签名使用通用模板，类型检查规则相同。
- Python 到 C++ 在 3.7 起使用 [METH_FASTCALL](https://docs.python.org/3/c-api/structures.html#c.METH_FASTCALL)。C++ 到 Python 在 3.9 起使用 [vectorcall](https://docs.python.org/3/c-api/call.html#c.PyObject_Vectorcall)，参数指针放在栈上。更老的接口使用位置参数元组。
- VM 按进程初始化一次。已有主解释器可以直接复用。上下文销毁会释放它的全局字典引用，保留的对象可以继续使用。模块不会在上下文销毁时关闭整个进程的 Python。外部管理的运行时必须活过所有对象、回调、异常和锁。

[对照基准](../../benchmark/interpreter-py/interpreter-bench.cc)和[手写基线](../../benchmark/interpreter-py/baseline.cc)对相同的两个小整数执行加法、范围检查和引用释放。每条路径预热后交替计时 11 轮，每轮 500,000 次，核对结果总和并报告每次调用的中位耗时。基准要求 CPython 3.9 或以上。比值为绑定用时除以手写用时，接近 1 表示本次测量接近手写实现。它不覆盖大容器复制、首次编码、脚本编译或线程争用。

### 如何解读基准

`elapsed` 是实际经过时间，包含等待调度的时间。`clock` 来自 `std::clock()`，在本次 macOS 测试中表示进程 CPU 时间。机器繁忙时，两者都可能受到频率变化和缓存竞争的影响。建议在目标硬件上关闭竞争负载后复测。

下表记录 macOS arm64、CPython 3.14.7、Apple Clang 17、Release + LTO 的结果。每列先算每个进程的绑定与手写耗时比值，再对比值取中位数。第一组各运行 3 个进程，第二组在系统负载较高时各运行 5 个进程。

| 构建与调用方向 | 第一组 elapsed | 第二组 elapsed | 第二组 clock |
| --- | ---: | ---: | ---: |
| 静态库，Python → C++ | 1.012 | 1.006 | 1.034 |
| 静态库，C++ → Python，批量持锁 | 0.966 | 0.946 | 0.962 |
| 静态库，C++ → Python，逐次加锁 | 1.005 | 0.968 | 1.005 |
| 共享库，Python → C++ | 1.057 | 1.025 | 0.948 |
| 共享库，C++ → Python，批量持锁 | 1.020 | 1.033 | 1.029 |
| 共享库，C++ → Python，逐次加锁 | 1.035 | 0.954 | 0.992 |

这些数据只描述双整数加法。小于 1 的比值也可能来自测量波动。不同签名、平台和负载下的成本需要单独计量，无法保证所有绑定都零开销。

## 验证范围

| 验证项目 | 本次结果 |
| --- | --- |
| 本文的 10 段 C++ 示例 | 2 个独立程序和 8 个分别插入最小示例的片段均编译运行通过。宿主只链接 `interpreter-py` 和系统库 |
| [接口测试](../../benchmark/interpreter-py/interpreter-tests.cc) | 函数、对象、脚本、异常、包、动态参数和跨线程调用通过 |
| [生命周期测试](../../benchmark/interpreter-py/lifetime-tests.cc) | 外部宿主持有时回调可用。回收 1,000 组互相引用的实例后，仍存活的测试实例数为 0 |
| 内存检查 | ASan 和 UBSan 未报告错误，macOS `leaks` 在测试进程退出时报告 0 字节泄漏。检查范围限于上述测试场景 |

在 macOS arm64 上实际运行了 CPython 3.9.6、3.11.16、3.12.14、3.13.15 和 3.14.7。旧版兼容代码用 3.0.1 的头文件做过语法检查，未运行 3.0.1 解释器。
