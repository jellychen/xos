# XCOM

XCOM 是进程内的原生组件运行时，提供 XPCOM 风格的接口查询、对象所有权、类厂和共享服务。宿主和插件使用现有 C++20 编译器，支持 xmake 和 CMake。模块通过有版本的 C ABI 交换函数表和对象句柄。

## 创建第一个插件

安装 XCOM SDK 后，在工作目录运行下面的命令。

```sh
/path/to/xcom-sdk/bin/xcom_idl init counter-demo
xmake run -P counter-demo host
```

命令会创建一个新项目，包含 C++ 宿主、动态插件、`counter.xcom` 和已生成的头文件。运行宿主时会编译并加载插件，执行计数接口，验证注销后的实例仍能调用，最后输出 `XCOM counter value: 3`。每个项目有自己的 IID、CID 和模块 UUID。

同一个项目也包含 `CMakeLists.txt`，两种构建方式共享接口、宿主和插件源码。

```sh
cmake -S counter-demo -B counter-demo/cmake-build \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/xcom-sdk
cmake --build counter-demo/cmake-build --config Release
(cd counter-demo/cmake-build && ctest -C Release --output-on-failure)
```

如果生成器和 SDK 分开放置，运行 `xcom_idl init counter-demo --sdk /path/to/xcom-sdk`。SDK 移动后，运行 `xmake f -P counter-demo --xcom_sdk=/new/path/to/xcom-sdk`。

## 接入目标程序

仓库内的宿主目标添加 `add_deps("xcom")`，插件目标只需添加 `add_deps("xcom_sdk")`。源码通过 `#include "components/xcom/xcom.h"` 使用 C++ 接口。插件 SDK 是纯头文件，生成后的接口也可随源码提交。

安装版 SDK 提供 `share/xcom/sdk-import.lua`。外部 xmake 工程用 `includes("/path/to/xcom-sdk/share/xcom/sdk-import.lua")` 导入同名目标。预编译宿主库需匹配目标平台、架构和 C++ 工具链的构建配置。插件通过带版本的 C ABI 与宿主通信。

CMake 工程把 SDK 加入 `CMAKE_PREFIX_PATH` 后，可以直接链接安装目标。

```cmake
find_package(XCOM CONFIG REQUIRED)
target_link_libraries(my_host PRIVATE XCOM::runtime)
target_link_libraries(my_plugin PRIVATE XCOM::sdk)
```

外部 xmake 工程可在定义宿主目标前加入 `includes("/path/to/pet/components/xcom/xmake.lua")`，再使用 `add_deps("xcom")`。只构建插件的工程加入 `includes("/path/to/pet/components/xcom/sdk.lua")`，使用 C++20 的 `shared` 目标并依赖 `xcom_sdk`。

### 从源码打包 SDK

```sh
xmake f --xcom_only=y -m release
xmake build xcom xcom_idl xcom_inspect
xmake install -o ./dist/xcom-sdk xcom xcom_sdk dll xcom_idl xcom_inspect
```

安装目录包含头文件、宿主库、原生工具和项目模板，可整体复制给外部项目。构建原生工具时使用仓库约定的 `common/json/nlohmann/json.hpp` 本地头文件，CI 会恢复并校验 3.12.0 版本。[nlohmann/json 发布页](https://github.com/nlohmann/json/releases/tag/v3.12.0)

## 声明接口和 UUID

```sh
xmake f --xcom_only=y -m release
xmake build xcom_idl
xmake run xcom_idl uuid
xmake run xcom_idl iid benchmark/xcom/counter.xcom
xmake run xcom_idl generate benchmark/xcom/counter.xcom
xmake run xcom_idl generate benchmark/xcom/counter.xcom --check
```

生成器默认把两个头文件写在输入旁边，`--out-dir` 可指定输出目录。构建 `xcom_idl` 和 `xcom_inspect` 后，可以用 `xmake install -o ./dist xcom_idl xcom_inspect` 把两个 C++ 可执行文件复制到 `dist/bin`。它们可在对应系统直接运行。

每个 `.xcom` 文件声明一个接口，字段包括 `namespace`、`name`、`iid` 和有序的 `methods`。每个方法声明 `name`、`returns` 和 `params`。参数使用 `name` 和 `type`。生成器输出 C ABI 头文件和 C++ 头文件，其中包含命名接口方法和编译期函数绑定。可用类型包括 `i8`、`u8`、`i16`、`u16`、`i32`、`u32`、`i64`、`u64`、`f32`、`f64`、`status` 和 `void`，也可声明 `char*`、`id*`、`interface*` 等指针及其 `const` 形式。

`MakeId` 校验编译期的 UUID 字面量，`ParseId` 和 `FormatId` 负责运行时文本转换。`GetIid<T>()` 和 `GetCid<T>()` 读取类型声明的固定 UUID，`Registry::GetClassId` 按已注册的契约别名查找 CID。发布的 IID 对应固定的方法顺序、签名和语义。接口 ABI 改变时用新 IID，并按需要同时实现新旧接口。

## 实现和注册组件

普通 C++ 类可以直接作为组件的实现，保留现有字段和构造函数。通过 `Component<T, Interface...>` 适配后，本地代码和插件宿主都使用同样的 `XComPtr` 和接口方法。

```cpp
class CounterImpl final {
public:
    explicit CounterImpl(std::uint32_t initial = 0) noexcept : value_(initial) {}
    std::uint32_t Add(std::uint32_t amount) noexcept { return value_ += amount; }

private:
    std::uint32_t value_;
};

using CounterComponent = XOS::Xcom::Component<CounterImpl, Counter>;
auto counter = XOS::Xcom::Make<CounterComponent>(40u);
const auto answer = counter->Add(2);
```

`Make` 像普通 C++ 对象构造一样转发参数并传播构造异常，默认返回组件声明的第一个接口。使用同一个 `CounterComponent` 调用 `MakeClass`，即可注册为插件类厂。`Component` 自动串行执行同一对象上的接口调用。对象内部可以照常使用标准库类型，跨动态库的公开接口沿用 XCOM 的 ABI 类型和 `noexcept` 约定。已有 `.xcom` 文件可以用新版本工具重新生成绑定来使用 `Component`。

`Component` 和已有的 `Implements<Object, Interface...>` 组件共享 `QueryInterface`、`AddRef`、`Release` 和类厂。用 `MakeClass<Object>(cid, aliases)` 和 `MakeModule(moduleId, classes)` 注册默认可构造的组件。类型声明了 `static constexpr Id cid_` 时，可用 `MakeClass<Object>(aliases)` 直接读取 CID。需要自定义插件构造参数时，可提供符合 `XcomFactory` 契约的类厂。

静态模块调用 `Registry::RegisterModule`。动态模块通过 `XCOM_MODULE_ENTRY(uint32_t abiVersion) XCOM_NOEXCEPT` 导出 `XcomGetModule`，并在所请求的 ABI 版本匹配时返回模块描述符。宿主调用 `Registry::LoadModule`，组件复用仓库的 `dll` 加载器。需要发布 Win32 插件时可以用 `.def` 文件固定入口的导出拼写。

```cpp
XOS::Xcom::Registry registry;
XOS::Xcom::Id moduleId;
auto status = registry.LoadModule(pluginPath, moduleId);
if (status != XCOM_OK) {
    return status;
}

auto counter = registry.CreateInstance<Counter>("@xos.test/counter;1");
if (!counter) {
    return XCOM_FACTORY_FAILED;
}
const auto value = counter->Add(1);
auto identity = counter.As<XOS::Xcom::Supports>();
```

`CreateInstance` 每次构造新对象。对同一注册类调用 `GetService`，不同契约别名会共享一个延迟创建的实例。注册按模块提交，冲突会使整次注册失败。构造函数可以请求同一注册表中的其他服务，循环依赖返回 `XCOM_SERVICE_CYCLE`。

使用 `CreateInstance(key, result)` 或 `GetService(key, result)` 可取得具体失败状态，`StatusName(status)` 可直接写入日志。编译期禁用异常的工具链使用 `noexcept` 组件构造函数。

## 跨线程使用

每个对象只有一个原子引用计数，各接口共享 `Supports` 身份。不同线程可持有各自的 `XComPtr`，最后一次 `Release` 在对象所属模块销毁对象。若要让多个线程替换同一个指针槽，用 `AtomicXComPtr`。读取一次快照后就能检查和使用它，快照会持有对象和动态库，即使其他线程替换或清空了槽。

```cpp
XOS::Xcom::AtomicXComPtr current{registry.GetService<Counter>("@xos.test/counter;1")};

// 任意读取线程
if (auto counter = current.Load()) {
    static_cast<void>(counter->Add(1));
}

// 更新线程
current.Store(registry.GetService<Counter>("@xos.test/counter;1"));
```

组件内部使用普通可变字段时，可将基类写成 `SynchronizedImplements<MyObject, Interface...>`。通过生成接口进入同一个对象的方法会串行执行，并允许同线程重入。直接调用实现类和后台任务遵循组件自己的同步约定。已自行同步的对象继续使用 `Implements`，走直接函数表调用。

同一个运行时内，服务构造可以依赖其他注册表。跨线程的循环依赖同样返回 `XCOM_SERVICE_CYCLE`。已初始化的服务跳过构造锁。

`UnregisterModule` 立即撤下 CID 和契约名。已有对象及已经取得工厂的调用会保持动态库有效，直到它们释放最后的持有。通过原生 ABI 返回同一模块的新对象时，调用方可用 `AdoptRelated<T>` 接管返回的拥有型句柄。宿主与插件之间传递 ABI 声明的值类型或指针，对象及其内存由创建它的模块释放。

原生动态加载取决于目标系统和 `dll` 后端。对于当前后端不支持加载的目标，使用静态注册入口。Apple 移动平台的动态代码遵守应用嵌入和签名规则。[Apple 代码签名说明](https://support.apple.com/guide/security-pdf/app-code-signing-process-sec7c917bf14/web)

## 检查与基准

```sh
python3 benchmark/run-clean.py --xcom_only=y -m release -- xmake test -y 'xcom_*/*'
xmake f --xcom_only=y -m release
xmake build xcom_inspect
xmake run xcom_inspect --json /path/to/plugin
xmake build xcom_benchmark
xmake run xcom_benchmark
```

`xcom_inspect` 会加载库并调用模块入口，输出模块 UUID、ABI 版本、CID 和契约别名。`--json` 将同一份信息输出为机器可读的 JSON。测试模块的完整声明和实现见 [counter.xcom](../../benchmark/xcom/counter.xcom)、[counter-object.h](../../benchmark/xcom/counter-object.h) 和 [fixture.cc](../../benchmark/xcom/fixture.cc)。
