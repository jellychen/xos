# XCOM

XCOM 是进程内的原生组件运行时，提供 XPCOM 风格的接口查询、对象所有权、类厂和共享服务。宿主和插件使用现有 C++20 编译器，支持 xmake 和 CMake。模块通过有版本的 C ABI 交换函数表和对象句柄。

## 创建第一个插件

安装 XCOM SDK 后，在工作目录运行下面的命令。

```sh
/path/to/xcom-sdk/bin/xcom_idl init counter-demo
xmake run -P counter-demo host
```

命令会创建一个新项目，包含 C++ 宿主、插件、`counter.xcom` 和已生成的头文件。运行宿主时会编译并加载插件，执行计数接口，验证注销后的实例仍能调用，最后输出 `XCOM counter value: 3`。每个项目有自己的 IID、CID 和模块 UUID。

同一个项目也包含 `CMakeLists.txt`。两种构建方式共享接口、宿主和插件源码，并自动查找创建项目时使用的 SDK。

```sh
cmake -S counter-demo -B counter-demo/cmake-build -DCMAKE_BUILD_TYPE=Release
cmake --build counter-demo/cmake-build --config Release
(cd counter-demo/cmake-build && ctest -C Release --output-on-failure)
```

日常开发时，在 `counter-impl.h` 写普通 C++ 实现，在 `counter.xcom` 声明公开接口。新项目的原生构建会在编译前调用 SDK 中的 `xcom_idl`，补齐缺失的头文件，仅在内容变化时写入。交叉编译时可以在构建机上先运行 `xcom_idl generate counter-demo/counter.xcom`。

如果生成器和 SDK 分开放置，运行 `xcom_idl init counter-demo --sdk /path/to/xcom-sdk`。SDK 移动后，在 xmake 配置时传入 `--xcom_sdk=/new/path/to/xcom-sdk`，或在 CMake 配置时传入 `-DCMAKE_PREFIX_PATH=/new/path/to/xcom-sdk`。

## 按路径加载一个插件

每个 `XOS::Xcom::Loader` 管理一个动态库，类厂只在该实例内可见。要统一管理多个插件、缓存服务或注册静态插件时，可使用 `Registry`。在上面生成的计数器项目中，将示例里的 `XcomStarter` 换成 `component-ids.h` 中的实际命名空间。

```cpp
#include "component-ids.h"
#include "counter.h"
#include "components/xcom/xcom.h"

#include <cstdio>

XcomStatus RunCounter(const std::filesystem::path& path) {
    using namespace XOS::Xcom;
    using namespace XcomStarter;

    Loader loader;
    std::string diagnostic;
    auto status = loader.Load(path, &diagnostic);
    if (status != XCOM_OK) {
        std::fprintf(stderr, "%s  %s\n", StatusName(status), diagnostic.c_str());
        return status;
    }

    XComPtr<Counter> counter;
    status = loader.CreateInstance(kCounterClassId, counter);
    if (status != XCOM_OK) {
        return status;
    }
    loader.Unload();
    std::printf("Counter = %u\n", static_cast<unsigned>(counter->Add(1)));
    return XCOM_OK;
}
```

只关心创建是否成功时可写 `auto counter = loader.CreateInstance<Counter>(kCounterClassId);`，失败返回空指针。类 UUID 也可换成契约名 `kCounterContract`。需要枚举时，用 `GetModuleId()` 读取模块 UUID，用 `GetClasses(classes)` 将类 UUID 和契约名复制到 `std::vector<ClassInfo>`。

可以在加载前调用 `Loader::IsSupported()` 检查目标能力。缺少原生加载器时，`Load`、`GetClasses` 和带输出参数的 `CreateInstance` 都返回 `XCOM_UNSUPPORTED`。支持加载但未挂载插件时，后两者返回 `XCOM_NOT_FOUND`。

需要函数地址时，加载成功后可直接取得以下句柄。

```cpp
auto entry = loader.GetModuleEntry();               // XcomGetModule
auto factory = loader.GetFactory(kCounterClassId);   // 该类的创建函数
if (factory) {
    XcomFactory create = factory.get();
    XcomInterface raw{};
    if (create(&Counter::id_, &raw) == XCOM_OK) {
        raw.ops_->release_(raw.object_);
    }
}
```

`entry.get()` 返回 `XcomModuleEntry`。入口用 ABI 版本取得模块描述符，类厂按接口 UUID 创建对象。句柄为空表示当前没有已加载的模块或找不到指定类。裸函数地址和描述符只在持有对应句柄时有效。直接调用类厂时，必须保留 `factory` 直到所有裸接口释放。日常 C++ 代码用 `CreateInstance` 即可自动管理这些生命周期。

`Load` 先验证新库，成功后一次替换。失败时原插件仍可用，成功时清空旧诊断。多线程下每次查询都持有一次完整的加载结果。可重复调用 `Unload()` 停止新查询，析构也会释放加载器持有的引用。正在执行的调用、已取得的入口、类厂和 `XComPtr` 都会延长动态库的寿命，最后一个引用释放后才交还系统。

| `Loader::Load` 返回值 | 处理方式 |
| --- | --- |
| `XCOM_LOAD_FAILED` | 检查路径、架构、依赖和系统诊断 |
| `XCOM_ENTRY_NOT_FOUND` | 找不到可调用的 `XcomGetModule`，可跳过该库 |
| `XCOM_ABI_MISMATCH` | 使用与宿主 ABI 匹配的插件 |
| `XCOM_INVALID_COMPONENT` | 检查模块和类 UUID、类厂、契约名及重复项 |
| `XCOM_UNSUPPORTED` | 当前构建无法动态加载，可使用静态注册 |
| `XCOM_OUT_OF_MEMORY` | 内存不足，诊断字符串可能为空 |

只加载可信的原生库。系统可能在查找入口前执行库的初始化代码。进程内的检查无法隔离错误的函数签名、无效内存访问或插件崩溃。

## 目标平台和插件模式

同一份 `XCOM_EXPORT_MODULE` 源码可以编译为动态库或链接进宿主。两种形式共享 ABI 版本检查、工厂、`XComPtr`、接口查询、服务缓存和注销语义。生成的工程按目标平台选择默认模式。

| 目标系统 | 默认模式 | 构建和加载方式 |
| --- | --- | --- |
| Windows | 动态 | MSVC 或 MinGW，导出 `XcomGetModule` |
| macOS、Linux | 动态 | 使用 `dll` 的 Mach-O 或 ELF 后端 |
| Android、Wear OS | 动态 | 使用 Android NDK，为各 ABI 构建并随应用打包 `.so` |
| HarmonyOS / OpenHarmony | 动态 | 使用兼容的原生 SDK 和目标 ABI，打包 `.so` |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD | 动态 | 使用 POSIX `dlopen` 和 `dlsym` |
| Solaris、AIX、Haiku、Cygwin | 动态 | 使用目标系统的 `dlfcn.h` 和 C++20 工具链，Cygwin 使用 POSIX 路径 |
| iOS、iPadOS、watchOS、tvOS、visionOS | 静态 | iPadOS 共用 iOS SDK。可按应用嵌入和签名条件使用原生加载器 |
| Emscripten、WASI、Generic | 静态 | 在链接时加入插件。运行时按模块注册和注销，`Loader::Load` 和 `Registry::LoadModule` 返回 `XCOM_UNSUPPORTED` |

构建时会检查目标 SDK 的 Win32 或 POSIX 加载接口。没有原生加载后端时，安装包会记录这一结果，新项目默认静态链接。应用可通过 `XOS::Xcom::IsCurrentSystemSupported()` 查询组件能力，同时具备静态和动态注册时返回 `SystemSupport::SUPPORTED`，仅支持静态注册时返回 `SystemSupport::PARTIALLY_SUPPORTED`。`Loader::IsSupported()` 和 `Registry::SupportsDynamicLoading()` 使用同一个能力判断。

| `Registry::LoadModule` 返回值 | 含义 |
| --- | --- |
| `XCOM_UNSUPPORTED` | 当前构建没有原生加载能力，或后端明确报告该操作不可用。可改用 `RegisterModule` 注册已链接的插件 |
| `XCOM_LOAD_FAILED` | 加载器存在，但文件、库依赖或模块入口有问题。查看可选的 `diagnostic` |
| `XCOM_ABI_MISMATCH` | 插件拒绝当前 ABI 版本，或描述符版本、大小不兼容 |
| `XCOM_SHUTDOWN` | 注册表已关闭，优先返回此状态 |

失败时 `moduleId` 归零，之前的诊断会清空。为兼容已有宿主，`Registry::LoadModule` 仍将入口缺失归为 `XCOM_LOAD_FAILED`。支持导出表检查的后端会核对入口，其他后端按名称查找。具体文件能否加载还受架构、签名和系统策略限制。Apple 移动平台的动态代码遵守[应用嵌入和签名规则](https://support.apple.com/guide/security-pdf/app-code-signing-process-sec7c917bf14/web)。

在生成的项目中可以显式选择静态插件。

```sh
xmake f -P counter-demo --xcom_static_plugin=y
xmake run -P counter-demo host
# 或使用 CMake
cmake -S counter-demo -B counter-demo/linked -DXCOM_STATIC_PLUGIN=ON
cmake --build counter-demo/linked --config Release
```

自己管理目标时，只为插件的入口源文件定义 `XCOM_STATIC_MODULE=CounterEntry`。为每个静态插件选一个独立的 C 标识符，在宿主声明并传入对应入口。静态模式注销后停止新建实例，代码留在宿主中。

```cpp
#include "components/xcom/xcom.h"

XCOM_DECLARE_MODULE(CounterEntry);

XcomStatus InstallCounter(XOS::Xcom::Registry& registry, XOS::Xcom::Id& module) {
    return registry.RegisterModule(CounterEntry, module);
}
```

`Generic` 需要具备 C++20 标准库、内存分配、原子操作和 `std::filesystem::path` 的运行环境。无工作线程的 WebAssembly 构建自动选择单线程实现。其他确实没有线程的目标应为运行时、宿主和插件统一定义 `XCOM_SINGLE_THREADED=1`。多线程程序保留默认同步配置。

## 接入目标程序

仓库内的宿主目标添加 `add_deps("xcom")`，插件目标只需添加 `add_deps("xcom_sdk")`。源码通过 `#include "components/xcom/xcom.h"` 使用 C++ 接口。插件 SDK 是纯头文件，生成后的接口也可随源码提交。

安装版 SDK 提供 `share/xcom/sdk-import.lua`。外部 xmake 工程用 `includes("/path/to/xcom-sdk/share/xcom/sdk-import.lua")` 导入同名目标。预编译宿主库需匹配目标平台、架构和 C++ 工具链的构建配置。插件通过带版本的 C ABI 与宿主通信。

CMake 工程把 SDK 加入 `CMAKE_PREFIX_PATH` 后，可以直接链接安装目标。

```cmake
find_package(XCOM CONFIG REQUIRED)
target_link_libraries(my_host PRIVATE XCOM::runtime)
target_link_libraries(my_plugin PRIVATE XCOM::sdk)
```

也可以直接使用 `add_subdirectory(/path/to/pet/components/xcom xcom-build)` 替换 `find_package`。源码构建和安装包使用相同的 `XCOM::runtime` 和 `XCOM::sdk` 目标。

外部 xmake 工程可在定义宿主目标前加入 `includes("/path/to/pet/components/xcom/xmake.lua")`，再使用 `add_deps("xcom")`。只构建插件的工程加入 `includes("/path/to/pet/components/xcom/sdk.lua")`，使用 C++20 的 `shared` 目标并依赖 `xcom_sdk`。

### 从源码打包 SDK

```sh
xmake f --xcom_only=y -m release
xmake build xcom xcom_idl xcom_inspect
xmake install -o ./dist/xcom-sdk xcom xcom_sdk dll xcom_idl xcom_inspect
```

安装目录包含头文件、宿主库、原生工具和项目模板，可整体复制给外部项目。构建原生工具时使用仓库约定的 `common/json/nlohmann/json.hpp` 本地头文件，CI 会恢复并校验 3.12.0 版本。[nlohmann/json 发布页](https://github.com/nlohmann/json/releases/tag/v3.12.0)

使用 CMake 也能独立安装同一布局的 SDK。

```sh
cmake -S components/xcom -B out/xcom -DCMAKE_BUILD_TYPE=Release -DXCOM_BUILD_TOOLS=ON
cmake --build out/xcom --config Release
cmake --install out/xcom --config Release --prefix "$PWD/dist/xcom-sdk"
```

交叉编译时在构建机运行 `xcom_idl`，目标 SDK 只需头文件和运行时库。为每个目标和架构使用独立目录，并为编译器配置对应的 SDK 或 sysroot。xmake 的 `-p cross` 通过 `--target_os` 选择后端，例如 `freebsd`、`netbsd`、`openbsd`、`dragonfly`、`bsd`、`solaris`、`aix`、`haiku`、`cygwin`、`wasi` 或 `generic`。选定目标名称还需要匹配的工具链。

```sh
xmake f --xcom_only=y -m release -p android -a arm64-v8a --ndk="$ANDROID_NDK_HOME" --ndk_sdkver=21
xmake build xcom
xmake install -o ./dist/xcom-android-arm64 xcom xcom_sdk dll
./dist/xcom-sdk/bin/xcom_idl init android-demo --sdk ./dist/xcom-android-arm64
xmake f -P android-demo -p android -a arm64-v8a --ndk="$ANDROID_NDK_HOME" --ndk_sdkver=21
xmake build -P android-demo host
```

CMake 交叉构建传入 `-DCMAKE_TOOLCHAIN_FILE=...`，保留 `XCOM_BUILD_TOOLS=OFF`。`xcom_inspect` 只能检查当前进程可加载的动态库。Emscripten 和 WASI 测试使用 Node 执行。可用 `cmake -S benchmark/xcom -B out/xcom-tests` 生成独立的 C 和 C++ ABI 测试工程。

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

以生成项目的 `Counter` 接口为例，在项目命名空间内定义普通 C++ 类即可。引入 `counter.h` 和 `components/xcom/factory.h` 后，`Make<实现类, 接口>` 会转发构造参数并返回 `XComPtr<接口>`。

```cpp
class CounterImpl final {
public:
    explicit CounterImpl(std::uint32_t initial = 0) noexcept : value_(initial) {}
    std::uint32_t Add(std::uint32_t amount) noexcept { return value_ += amount; }

private:
    std::uint32_t value_;
};

auto counter = XOS::Xcom::Make<CounterImpl, Counter>(40u);
const auto answer = counter->Add(2);
```

同一个类作为动态插件时，在一个 `.cc` 文件的命名空间作用域声明导出入口。示例中的三个常量来自生成的 `component-ids.h`。

```cpp
constexpr const char* kAliases[]{kCounterContract};
XCOM_EXPORT_MODULE(kModuleId, XOS::Xcom::MakeClass<CounterImpl, Counter>(kCounterClassId, kAliases))
```

`MakeClass` 使用默认构造函数，别名数组可省略。一个类提供多个接口时写成 `MakeClass<Impl, First, Second>(cid)`。一个插件导出多个类时，把各个 `MakeClass(...)` 表达式依次传给同一个 `XCOM_EXPORT_MODULE`。编译器生成类厂、模块描述符、ABI 版本检查和导出函数。实现对象的各个接口共享原子引用计数和同一把可重入锁。

实现类可使用标准库类型、重载和 `const` 方法。生成的绑定按接口参数调用相应的 C++ 重载，跨动态库的方法须符合 ABI 返回类型和 `noexcept` 约定。已有项目可运行一次 `xcom_idl generate counter.xcom` 更新重载支持。本地 `Make` 会传播构造异常，插件类厂会将异常转换成状态码。

需要在本地暴露多个接口时，可用 `using Object = XOS::Xcom::Component<Impl, First, Second>;`。这个类型和已有的 `Implements` 组件都支持 `Make<Object>(args...)`、`Make<Object, Second>(args...)` 和 `MakeClass<Object>(cid, aliases)`。类型声明了 `static constexpr Id cid_` 时，可用 `MakeClass<Object>(aliases)` 读取 CID。需要自定义插件构造参数时，可提供符合 `XcomFactory` 契约的类厂。

静态模块用 `registry.RegisterModule(MakeModule(moduleId, classes))` 注册。需要自定义 ABI 协商时，可用 `XCOM_MODULE_ENTRY(uint32_t abiVersion) XCOM_NOEXCEPT` 实现底层入口。宿主通过 `Registry::LoadModule` 加载插件，组件复用仓库的 `dll` 加载器。生成项目附带 Win32 的 `.def` 文件，用于固定导出名称。

```cpp
XOS::Xcom::Registry registry;
XOS::Xcom::Id moduleId;
auto status = registry.LoadModule(pluginPath, moduleId);
if (status != XCOM_OK) {
    return status;
}

auto counter = registry.CreateInstance<Counter>(kCounterClassId);
if (!counter) {
    return XCOM_FACTORY_FAILED;
}
const auto value = counter->Add(1);
auto identity = counter.As<XOS::Xcom::Supports>();
```

`XComPtr` 支持复制、移动、`if (counter)` 和 `counter == nullptr`。赋值 `counter = nullptr` 即可释放当前引用。`CreateInstance` 每次构造新对象。对同一注册类调用 `GetService`，不同契约别名会共享一个延迟创建的实例。注册按模块提交，冲突会使整次注册失败。构造函数可以请求同一注册表中的其他服务，循环依赖返回 `XCOM_SERVICE_CYCLE`。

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
