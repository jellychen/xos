# XCOM

XCOM 是进程内的原生组件运行时，提供 XPCOM 风格的接口查询、对象所有权、类厂和共享服务。宿主和插件使用现有 C++20 编译器，支持 xmake 和 CMake。模块通过统一的 C ABI 交换函数表和对象句柄。

第一次使用，先[运行生成的项目](#创建第一个插件)，再试着[给同一个对象增加第二个接口](#给计数器增加只读接口)。接入已有工程时，先看[构建配置](#接入目标程序)。

| 要做的事 | 入口 |
| --- | --- |
| 直接创建一个本地对象，传入构造参数 | [`Make<Impl, Interface>(args...)`](#实现和注册组件) |
| 编译动态库，自动生成类厂和统一入口 | [`MakeClass` 和 `XCOM_EXPORT_MODULE`](#自动生成类厂) |
| 给定文件路径，直接得到接口指针 | [`Load<Counter>(path)`](#一行代码加载插件) |
| 打开一个插件后反复创建对象、取共享服务或切换插件 | [`Loader`](#按路径加载一个插件) |
| 管理多个插件，按名字取共享对象 | [`Registry` 和 `GetService`](#使用注册表和共享服务) |
| 切换接口、复制对象引用、跨线程发布 | [`XComPtr`](#管理接口的生命周期) 和 [`AtomicXComPtr`](#跨线程使用) |
| 生成 UUID、读取 IID、校验头文件 | [`xcom_idl`](#声明接口和-uuid) |
| 查看动态库提供了哪些类，定位加载失败 | [`xcom_inspect`](#检查与基准) 和 [错误处理](#错误处理) |
| 选择静态插件或交叉编译 | [平台和插件模式](#目标平台和插件模式) |
| 宿主、插件分别用不同的编译器构建 | [接口兼容性](#接口兼容性) |

**升级现有工程**时，替换宿主库和 SDK 头文件，用配套的 `xcom_idl` 重新生成所有接口，清理旧的目标文件并重新编译宿主和插件。动态库统一导出无参数入口 `XComGetModule()`。宿主只按此名称查找。

## 创建第一个插件

准备 C++20 编译器和 xmake 或 CMake。已有 SDK 时，将 `XCOM_SDK` 指向包含 `bin`、`include`、`lib` 和 `share` 的安装目录。也可以先[从源码打包 SDK](#从源码打包-sdk)。下面的命令在同一个工作目录执行，`counter-demo` 应为新目录。

```sh
export XCOM_SDK="/path/to/xcom-sdk"
export PATH="$XCOM_SDK/bin:$PATH"
xcom_idl init counter-demo
xmake run -P counter-demo host
```

在 Windows PowerShell 中，可改用下面的命令。

```powershell
$env:XCOM_SDK = "C:\dev\xcom-sdk"
$env:Path = "$env:XCOM_SDK\bin;$env:Path"
xcom_idl init counter-demo
xmake run -P counter-demo host
```

命令会创建一个新项目，包含 C++ 宿主、插件、`counter.xcom` 和已生成的头文件。运行宿主时会编译并加载插件，执行计数接口，验证注销后的实例仍能调用，最后输出 `XCOM counter value: 3`。每个项目有自己的 IID、CID 和模块 UUID。

同一个项目也包含 `CMakeLists.txt`。两种构建方式共享接口、宿主和插件源码，并自动查找创建项目时使用的 SDK。

```sh
cmake -S counter-demo -B counter-demo/cmake-build -DCMAKE_BUILD_TYPE=Release
cmake --build counter-demo/cmake-build --config Release
ctest --test-dir counter-demo/cmake-build -C Release --output-on-failure
```

### 生成项目的文件分工

| 文件 | 修改时机 |
| --- | --- |
| `counter.xcom` | 定义公开方法、参数和接口 UUID。宿主和插件共享这份声明 |
| `counter-abi.h`、`counter.h` | 工具分别生成 C 函数表和 C++ 视图。修改声明后重新生成，避免手改 |
| `component-ids.h` | 记录模块 UUID、类 UUID 和契约名。宿主可直接包含此文件 |
| `counter-impl.h` | 编写普通的 C++ 业务方法。此文件只供插件使用 |
| `plugin.cc`、`plugin.def` | 注册类和接口。Windows 动态库用 `.def` 固定入口名 |
| `host.cc` | 选择动态加载或静态注册，创建对象、调用方法并注销模块 |
| `xmake.lua`、`CMakeLists.txt` | 配置 SDK、生成器依赖、插件模式和运行参数 |

先在 `host.cc` 找到 `registry.CreateInstance(kCounterContract, counter)`。将它改成 `registry.CreateInstance(kCounterClassId, counter)` 再运行，输出应保持一致。两个键都指向同一个类，`XComPtr<Counter>` 决定请求哪一个接口。

日常开发时，在 `counter-impl.h` 写普通 C++ 实现，在 `counter.xcom` 声明公开接口。新项目的原生构建会在编译前处理项目根目录下的所有 `.xcom` 文件，只更新缺失或内容变化的头文件。交叉编译时在构建机上先运行 `xcom_idl generate counter-demo`。

如果生成器和 SDK 分开放置，运行 `xcom_idl init counter-demo --sdk /path/to/xcom-sdk`。SDK 移动后，更新环境变量和 `PATH`，在 xmake 配置时传入 `--xcom_sdk=/new/path/to/xcom-sdk`，或在新的 CMake 构建目录配置 `-DCMAKE_PREFIX_PATH=/new/path/to/xcom-sdk`。

## 一行代码加载插件

如果动态库只提供一个类，宿主知道接口类型和文件路径就够了。`Load<T>` 返回 `XComPtr<T>`，指针自动保留动态库。一个类可以有多个接口或多个别名，仍然只算一个类。

```cpp
auto counter = XOS::Xcom::Load<Counter>(path);
if (counter) {
    const auto value = counter->Add(1);
    std::printf("%u\n", static_cast<unsigned>(value));
}
```

下面是可直接替换动态模式 `host.cc` 的最小示例。把 `XcomStarter` 换成 `counter.h` 中的实际命名空间。在 macOS 和 Linux 上，将动态库路径作为唯一参数传入。Windows 使用模板的 `wmain` 接收宽字符路径。

```cpp
#include "counter.h"
#include "components/xcom/xcom.h"
#include <cstdio>

#if defined(_WIN32) && !defined(__CYGWIN__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 2) {
        return 2;
    }
    auto counter = XOS::Xcom::Load<XcomStarter::Counter>(argv[1]);
    if (!counter) {
        return 1;
    }
    std::printf("%u\n", static_cast<unsigned>(counter->Add(42)));
    return 0;
}
```

如果插件有多个类，传入 CID 或契约名即可。省略选择条件时，运行时会拒绝歧义，避免为猜测接口而执行多个类的构造函数。

```cpp
auto byId = XOS::Xcom::Load<Counter>(path, kCounterClassId);
auto byName = XOS::Xcom::Load<Counter>(path, kCounterContract);
```

需要知道失败原因时，用输出参数让编译器推导接口类型。`Load(path, kCounterClassId, counter, &diagnostic)` 也支持相同的错误处理。

```cpp
XOS::Xcom::XComPtr<Counter> counter;
std::string diagnostic;
const auto status = XOS::Xcom::Load(path, counter, &diagnostic);
if (status != XCOM_OK) {
    std::fprintf(stderr, "%s  %s\n", XOS::Xcom::StatusName(status), diagnostic.c_str());
    return status;
}
```

每次调用 `Load<T>` 都会打开并验证插件，随后创建一个对象。长期使用时保留返回的指针。反复创建对象时，用下面的 `Loader` 只加载一次。

## 按路径加载一个插件

每个 `XOS::Xcom::Loader` 管理一个动态库，拥有独立的类厂和服务缓存。要统一管理多个插件或注册静态插件时，可使用 `Registry`。在上面生成的计数器项目中，将示例里的 `XcomStarter` 换成 `component-ids.h` 中的实际命名空间。

```cpp
#include "component-ids.h"
#include "counter.h"
#include "components/xcom/xcom.h"

#include <cstdio>
#include <filesystem>
#include <string>

XComStatus RunCounter(const std::filesystem::path& path) {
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

在动态模式的 `host.cc` 中，可以用上面的函数替换原来的 `Run`，并把 `main` 或 `wmain` 里的调用改成 `return RunCounter(argv[1]) == XCOM_OK ? 0 : 1;`。从命令行传入插件文件的完整路径。示例先卸载，再调用 `Add(1)`，预期输出 `Counter = 1`。

单类插件可直接写 `auto counter = loader.CreateInstance<Counter>();`、`loader.CreateInstance(counter)` 和 `loader.GetFactory()`。多类插件则用 `loader.CreateInstance<Counter>(kCounterClassId)` 或传入契约名 `kCounterContract`。返回指针的简写在失败时得到空指针。

要在多次调用之间共享计数器，在 `Load` 成功后用 `GetService`。单类插件可以省略键。需要检查错误码时，使用 `loader.GetService(kCounterClassId, counter)`。

```cpp
auto service = loader.GetService<Counter>();
auto alias = loader.GetService<Counter>(kCounterContract);
if (SameObject(service, alias)) {
    static_cast<void>(service->Add(1));
    std::printf("Counter = %u\n", static_cast<unsigned>(alias->Add(2)));
}
```

首次使用时输出 `Counter = 3`。同一个类的 CID 和契约名共享一个服务实例。`SameObject` 通过 `Supports` 比较两个接口的对象身份，任一指针为空或查询失败时返回 `false`。加载失败会保留原服务。成功重新加载后，即使路径相同，也会重新建立缓存。重新加载或卸载前已取得的接口仍然有效。

需要枚举时，用 `GetModuleId()` 读取模块 UUID，用 `GetClasses(classes)` 将类 UUID 和契约名复制到 `std::vector<ClassInfo>`。每条记录的 `id_` 和 `contracts_` 在卸载后仍然有效。

可以在加载前调用 `Loader::IsSupported()` 检查目标能力。缺少原生加载器时，`Load`、`GetClasses` 和带输出参数的 `CreateInstance`、`GetService` 都返回 `XCOM_UNSUPPORTED`。支持加载但未挂载插件时，这三种查询返回 `XCOM_NOT_FOUND`。

### 取得入口与类厂地址

在 `Load` 成功后，可直接取得以下句柄。通常只在接入已有的 C 代码或调试加载过程时需要这一步。

```cpp
auto entry = loader.GetModuleEntry();               // XComGetModule
auto factory = loader.GetFactory(kCounterClassId);   // 该类的创建函数
if (factory) {
    XComFactory create = factory.get();
    XComInterface raw{};
    if (create(&Counter::id_, &raw) == XCOM_OK) {
        raw.ops_->release_(raw.object_);
    }
}
```

`entry.get()` 返回 `XComModuleEntry`。调用 `entry.get()()` 取得模块描述符，类厂按接口 UUID 创建对象。句柄为空表示当前没有已加载的模块或找不到指定类。裸函数地址和描述符只在持有对应句柄时有效。直接调用类厂时，必须保留 `factory` 直到所有裸接口释放。日常 C++ 代码用 `CreateInstance` 即可自动管理这些生命周期。

`Load` 先验证新库，成功后一次替换。失败时原插件仍可用，成功时清空旧诊断。多线程下每次查询都持有一次完整的加载结果。可重复调用 `Unload()` 停止新查询，析构也会释放加载器持有的引用。正在执行的调用、已取得的入口、类厂和 `XComPtr` 都会延长动态库的寿命，最后一个引用释放后才交还系统。

如果替换插件前还要验证业务接口，可先用另一个 `Loader` 打开候选文件并调用 `CreateInstance`，成功后再将新对象发布给调用线程。`Load` 成功只说明模块能够注册。不同的 `GetModuleEntry`、`GetFactory` 和 `CreateInstance` 调用之间可能发生替换，需保持同一份插件时应在应用层协调切换。

## 错误处理

需要诊断时，使用带输出参数的重载并检查 `status == XCOM_OK`。`StatusName(status)` 提供稳定的错误名称。只有加载操作额外接收 `std::string* diagnostic`，它可能包含路径、依赖库或系统加载器的详细错误。创建对象、获取服务和查询接口失败时，输出指针会被清空。若要保留旧对象，先用临时指针接收结果。

| `Loader::Load` 返回值 | 处理方式 |
| --- | --- |
| `XCOM_LOAD_FAILED` | 检查路径、架构、依赖和系统诊断 |
| `XCOM_ENTRY_NOT_FOUND` | 找不到可调用的 `XComGetModule`，可跳过该库 |
| `XCOM_ABI_MISMATCH` | 检查入口返回的描述符是否为空，`size_` 是否等于 `sizeof(XComModule)` |
| `XCOM_INVALID_COMPONENT` | 检查模块和类 UUID、类厂、契约名及重复项 |
| `XCOM_UNSUPPORTED` | 当前构建无法动态加载，可使用静态注册 |
| `XCOM_OUT_OF_MEMORY` | 内存不足，诊断字符串可能为空 |

| 创建、查询或注册时的返回值 | 排查方法 |
| --- | --- |
| `XCOM_NOT_FOUND` | 用 `GetClasses` 或 `GetModuleClasses` 核对 CID 和区分大小写的契约名，并确认模块还在注册表中 |
| `XCOM_AMBIGUOUS_CLASS` | 插件提供多个类。向 `Load`、`CreateInstance` 或 `GetService` 传入 CID 或契约名 |
| `XCOM_NO_INTERFACE` | 目标类没有该 IID。检查 `MakeClass` 的接口列表。可选功能可以跳过 |
| `XCOM_ABI_MISMATCH` | 已取得该 IID，但缺少所需方法或签名不符。核对双方的 `.xcom` 和生成文件，重新构建 |
| `XCOM_FACTORY_FAILED` | 检查组件构造过程和自定义类厂的错误处理 |
| `XCOM_INVALID_COMPONENT` | 类厂或接口查询声称成功却返回了不完整的句柄。检查对象、函数表与基础操作 |
| `XCOM_INVALID_ARGUMENT` | 检查传入的入口、类描述和句柄。对空指针执行 `QueryInterface` 也会返回此状态 |
| `XCOM_ALREADY_REGISTERED` | 同一注册表中的模块 UUID、CID 或契约名发生冲突。整次注册失败 |
| `XCOM_SERVICE_CYCLE` | 检查服务构造函数中的依赖链，推迟其中一次服务获取 |
| `XCOM_SHUTDOWN` | 注册表已关闭。需要继续提供服务时创建新的 `Registry` |

只加载可信的原生库。系统可能在查找入口前执行库的初始化代码。进程内的检查无法隔离错误的函数签名、无效内存访问或插件崩溃。

## 目标平台和插件模式

同一份 `XCOM_EXPORT_MODULE` 源码可以编译为动态库或链接进宿主。两种形式共享描述符检查、工厂、`XComPtr`、接口查询、服务缓存和注销语义。生成的工程按目标平台选择默认模式。

| 目标系统 | 默认模式 | 构建和加载方式 |
| --- | --- | --- |
| Windows | 动态 | MSVC 或 MinGW，导出 `XComGetModule` |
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
| `XCOM_LOAD_FAILED` | 文件或库依赖有问题。查看可选的 `diagnostic` |
| `XCOM_ENTRY_NOT_FOUND` | 缺少可调用的 `XComGetModule` |
| `XCOM_ABI_MISMATCH` | 缺少模块描述符或其结构大小不兼容 |
| `XCOM_SHUTDOWN` | 注册表已关闭，优先返回此状态 |

失败时 `moduleId` 归零，之前的诊断会清空。支持导出表检查的后端会核对入口，其他后端按名称查找。具体文件能否加载还受架构、签名和系统策略限制。Apple 移动平台的动态代码遵守[应用嵌入和签名规则](https://support.apple.com/guide/security-pdf/app-code-signing-process-sec7c917bf14/web)。

在生成的项目中可以显式选择静态插件。

```sh
xmake f -P counter-demo --xcom_static_plugin=y
xmake run -P counter-demo host
# 或使用 CMake
cmake -S counter-demo -B counter-demo/linked -DXCOM_STATIC_PLUGIN=ON
cmake --build counter-demo/linked --config Release
ctest --test-dir counter-demo/linked -C Release --output-on-failure
```

要让 xmake 重新按平台选择默认模式，运行 `xmake f -P counter-demo --xcom_static_plugin=auto`。CMake 可切回原来的 `counter-demo/cmake-build` 构建目录。需要显式选择动态库时分别用 `--xcom_static_plugin=n` 和 `-DXCOM_STATIC_PLUGIN=OFF`，前提是目标构建具有原生加载能力。

自己管理目标时，只为插件的入口源文件定义 `XCOM_STATIC_MODULE=CounterEntry`。为每个静态插件选一个独立的 C 标识符，在宿主声明并传入对应入口。静态模式注销后停止新建实例，代码留在宿主中。

```cpp
#include "components/xcom/xcom.h"

XCOM_DECLARE_MODULE(CounterEntry);

XComStatus InstallCounter(XOS::Xcom::Registry& registry, XOS::Xcom::Id& module) {
    return registry.RegisterModule(CounterEntry, module);
}
```

`Generic` 需要具备 C++20 标准库、内存分配、原子操作和 `std::filesystem::path` 的运行环境。无工作线程的 WebAssembly 构建自动选择单线程实现。其他确实没有线程的目标应为运行时、宿主和插件统一定义 `XCOM_SINGLE_THREADED=1`。多线程程序保留默认同步配置。

## 接入目标程序

仓库内的宿主目标添加 `add_deps("xcom")`，插件目标只需添加 `add_deps("xcom_sdk")`。源码通过 `#include "components/xcom/xcom.h"` 使用 C++ 接口。插件 SDK 是纯头文件，生成后的接口也可随源码提交。

安装版 SDK 提供 `share/xcom/sdk-import.lua`。外部 xmake 工程用 `includes("/path/to/xcom-sdk/share/xcom/sdk-import.lua")` 导入同名目标。预编译宿主库需匹配目标平台、架构和 C++ 工具链的构建配置。插件通过统一的 C ABI 与宿主通信。

下面两个例子适用于已有的动态插件项目，假设 `host.cc`、`plugin.cc` 和生成好的接口头文件在同一个目录，且 `XCOM_SDK` 已指向安装目录。Windows 工程还应提供模板中的 [plugin.def](starter/plugin.def)。如果采用模板的 Windows `wmain` 入口，MinGW 宿主需加 `-municode`。

### xmake

```lua
set_languages("cxx20")
includes(path.join(os.getenv("XCOM_SDK"), "share/xcom/sdk-import.lua"))

target("plugin")
    set_kind("shared")
    set_symbols("hidden")
    add_deps("xcom_sdk")
    add_files("plugin.cc")
    if is_plat("windows", "mingw") then
        add_files("plugin.def")
    end
target_end()

target("host")
    set_kind("binary")
    add_deps("xcom")
    add_deps("plugin", {inherit = false})
    add_files("host.cc")
    if is_plat("mingw") then
        add_ldflags("-municode")
    end
target_end()
```

`xmake build host` 会同时构建插件。`inherit = false` 只建立构建顺序，宿主在运行时通过路径打开插件。

### CMake

将以下内容写入 `CMakeLists.txt`，从项目目录执行 `cmake -S . -B out -DCMAKE_PREFIX_PATH="$XCOM_SDK"` 和 `cmake --build out --config Release`。用 `ctest --test-dir out -C Release --output-on-failure` 把实际的动态库路径传给宿主。

```cmake
cmake_minimum_required(VERSION 3.16)
project(counter_demo LANGUAGES CXX)
find_package(XCOM CONFIG REQUIRED)
add_library(plugin SHARED plugin.cc)
target_link_libraries(plugin PRIVATE XCOM::sdk)
set_target_properties(plugin PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
if(WIN32 AND NOT CYGWIN)
    target_sources(plugin PRIVATE plugin.def)
endif()
add_executable(host host.cc)
target_link_libraries(host PRIVATE XCOM::runtime)
add_dependencies(host plugin)
if(MINGW)
    target_link_options(host PRIVATE -municode)
endif()
enable_testing()
add_test(NAME counter_demo COMMAND host "$<TARGET_FILE:plugin>")
```

需要自动生成头文件时，在上面两项定义之后添加下列依赖。生成器每次检查输入，只写入内容发生变化的文件。宿主和插件等待同一个生成任务，避免并行编译读到半套头文件。

```cmake
if(TARGET XCOM::idl)
    add_custom_target(interfaces
        COMMAND XCOM::idl generate "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM)
    add_dependencies(plugin interfaces)
    add_dependencies(host interfaces)
endif()
```

也可以直接使用 `add_subdirectory(/path/to/xos/components/xcom xcom-build)` 替换 `find_package`。源码构建和安装包使用相同的 `XCOM::runtime` 和 `XCOM::sdk` 目标。

外部 xmake 工程可在定义宿主目标前加入 `includes("/path/to/xos/components/xcom/xmake.lua")`，再使用 `add_deps("xcom")`。只构建插件的工程加入 `includes("/path/to/xos/components/xcom/sdk.lua")`，使用 C++20 的 `shared` 目标并依赖 `xcom_sdk`。

### 从源码打包 SDK

```sh
xmake f --xcom_only=y -m release
xmake build xcom_idl
xmake build xcom_inspect
xmake install -o ./dist/xcom-sdk xcom
xmake install -o ./dist/xcom-sdk xcom_sdk
xmake install -o ./dist/xcom-sdk dll
xmake install -o ./dist/xcom-sdk xcom_idl
xmake install -o ./dist/xcom-sdk xcom_inspect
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
xmake install -o ./dist/xcom-android-arm64 xcom
xmake install -o ./dist/xcom-android-arm64 xcom_sdk
xmake install -o ./dist/xcom-android-arm64 dll
./dist/xcom-sdk/bin/xcom_idl init android-demo --sdk ./dist/xcom-android-arm64
xmake f -P android-demo -p android -a arm64-v8a --ndk="$ANDROID_NDK_HOME" --ndk_sdkver=21
xmake build -P android-demo host
```

CMake 交叉构建传入 `-DCMAKE_TOOLCHAIN_FILE=...`，保留 `XCOM_BUILD_TOOLS=OFF`。`xcom_inspect` 只能检查当前进程可加载的动态库。Emscripten 和 WASI 测试使用 Node 执行。可用 `cmake -S benchmark/xcom -B out/xcom-tests` 生成独立的 C 和 C++ ABI 测试工程。

## 声明接口和 UUID

先区分四种标识。以 `registry.CreateInstance<Counter>(kCounterClassId)` 为例，注册表先用 CID 找到类厂，再把 `Counter::id_` 作为 IID 传给类厂。

| 标识 | 生成项目中的位置 | 用途 |
| --- | --- | --- |
| 模块 UUID | `component-ids.h` 的 `kModuleId` | 标识整组类厂，供 `UnregisterModule` 一次撤下 |
| 类 UUID（CID） | `kCounterClassId` | 选择要实例化的类。同一类可实现多个接口 |
| 接口 UUID（IID） | `counter.xcom` 的 `iid`，自动写入 `Counter::id_` | 选择要调用的方法集合。多个类可以实现同一接口 |
| 契约名 | `kCounterContract` | 用可读字符串查找类。一个类可有多个区分大小写的别名 |

新建项目时 `init` 会分配这些 UUID。为已有项目增加接口或类时，用 `uuid` 生成一次并保存结果。后续构建沿用原值，宿主和插件应共享同一份标识定义。

```sh
xcom_idl uuid
xcom_idl iid counter-demo/counter.xcom
xcom_idl generate counter-demo/counter.xcom
xcom_idl generate counter-demo/counter.xcom --check
xcom_idl generate counter-demo
xcom_idl generate counter-demo --check
```

传入目录时，命令只处理该目录第一层的 `.xcom` 文件，按文件名排序。文件名使用小写字母开头，可包含数字和单个连字符，例如 `audio-reader.xcom`。生成器先校验整批输入，发现输出文件名冲突、重复的头文件保护宏或可能覆盖手写头文件时会报告错误。空目录也会报告错误。删除接口后请一并处理已无对应声明的生成头文件。

`iid` 读取声明中的 UUID。`generate` 在输入文件旁写入 `counter-abi.h` 和 `counter.h`。使用 `--out-dir generated` 时，把输出目录加入宿主和插件的头文件搜索路径。CI 可加 `--check` 检查文件是否缺失或过期，失败时返回非零退出码。生成和检查应使用相同的输出目录。

在仓库内也可直接使用 xmake 目标。

```sh
xmake f --xcom_only=y -m release
xmake build xcom_idl
xmake run xcom_idl uuid
xmake run xcom_idl iid benchmark/xcom/counter.xcom
xmake run xcom_idl generate benchmark/xcom/counter.xcom
xmake run xcom_idl generate benchmark/xcom/counter.xcom --check
```

### 在 C++ 中读取和转换 UUID

下面的代码在已加载计数器的 `Registry registry` 所在函数中使用。函数返回 `XComStatus`，并已引入 `XOS::Xcom` 和项目命名空间。

```cpp
constexpr Id iid = GetIid<Counter>();
static_assert(iid == Counter::id_);

Id cid{};
const auto lookup = registry.GetClassId(kCounterContract, cid);
if (lookup != XCOM_OK) {
    return lookup;
}
const auto text = FormatId(cid);
std::printf("CID = %s\n", text.data());
const auto parsed = ParseId(text.data());
if (!parsed || *parsed != kCounterClassId) {
    return XCOM_INVALID_ARGUMENT;
}
```

`MakeId("36cd1802-57e0-45dd-a05d-da7f1e2a46b4")` 在编译期校验字面量。`FormatId` 返回包含结尾空字符的 `std::array<char, 37>`。`ParseId` 接受大小写十六进制的 `8-4-4-4-12` 格式，失败时返回空的 `std::optional<Id>`。只有声明了 `static constexpr Id cid_` 的类型才能使用 `GetCid<T>()`。生成项目将类 ID 单独放在 `kCounterClassId` 中，单凭接口无法确定具体的类。

### 编写接口声明

每个 `.xcom` 文件是一份 JSON 接口声明。下面的例子可以单独保存为 `counter.xcom`。已运行 `init` 的项目请保留原有的命名空间和 IID。

```json
{
  "namespace": "Demo",
  "name": "Counter",
  "iid": "9fcc2d0e-22a6-49fb-b85d-2af78e549829",
  "methods": [
    {
      "name": "Add",
      "returns": "u32",
      "params": [{"name": "amount", "type": "u32"}]
    }
  ]
}
```

命名空间可以按 `Demo::Media` 分层。每段命名空间、接口名和方法名以大写字母开头，参数名以小写字母开头，其余字符使用英文字母和数字。同一接口内的方法名必须唯一。没有参数也要写 `"params": []`。IID 需使用非零 UUID，保留的 `Supports` 标识不能用作业务接口的 IID。

| 声明中的类型 | C / C++ 边界类型与用途 |
| --- | --- |
| `i8`、`i16`、`i32`、`i64` 及对应的 `u8` 到 `u64` | 固定宽度有符号或无符号整数 |
| `f32`、`f64` | `float`、`double` |
| `status` | `XComStatus`，适合可能失败的操作 |
| `void` | 无返回值。普通参数不能是裸 `void` |
| `u32*`、`const u8*`、`void*` 等 | 单层指针，可借用输入或写回结果 |
| `char*`、`id*`、`interface*` 及其 `const` 形式 | 文本、`XComId` 和 `XComInterface` 以指针传递 |

建议把缓冲区声明为 `const u8*` 与 `u32` 长度的组合，同时约定字节数、空指针含义和有效期。写回结果可用 `status` 返回错误并通过 `u32*` 等参数输出数据。业务方法应捕获内部异常并转换成状态码。跨库避免传递 `std::string`、容器、C++ 对象和分配器。需要保留输入时由接收方复制，跨调用返回内存时明确由哪个模块释放。

## 实现和注册组件

如果只想验证接口或在本进程创建对象，生成 `counter.h` 后就能直接用 `Make<实现类, 接口>`。下面是配合上一节 `Demo::Counter` 的完整 `local.cc`，只需要 SDK 头文件和目标系统的 C++20 运行环境。

```cpp
#include "counter.h"
#include "components/xcom/factory.h"
#include <cstdint>
#include <cstdio>

class CounterImpl final {
public:
    explicit CounterImpl(std::uint32_t initial = 0) noexcept : value_(initial) {}
    std::uint32_t Add(std::uint32_t amount) noexcept { return value_ += amount; }

private:
    std::uint32_t value_;
};

int main() {
    auto counter = XOS::Xcom::Make<CounterImpl, Demo::Counter>(40u);
    if (!counter) {
        return 1;
    }
    std::printf("%u\n", static_cast<unsigned>(counter->Add(2)));
    return 0;
}
```

在 macOS 或 Linux 上，从 `local.cc` 和 `counter.xcom` 所在的目录执行下列命令，预期输出 `42`。

```sh
xcom_idl generate counter.xcom
c++ -std=c++20 -O2 -pthread -I"$XCOM_SDK/include" local.cc -o local
./local
```

### 自动生成类厂

回到 `init` 创建的计数器项目。在 `plugin.cc` 中包含 `component-ids.h`、`counter.h`、`counter-impl.h` 和 `components/xcom/factory.h`，然后在项目命名空间内写一次导出宏。

```cpp
constexpr const char* kAliases[]{kCounterContract};
XCOM_EXPORT_MODULE(kModuleId, XOS::Xcom::MakeClass<CounterImpl, Counter>(kCounterClassId, kAliases))
```

`MakeClass` 为普通实现类生成默认构造的类厂，别名数组可省略。`XCOM_EXPORT_MODULE` 生成模块描述符和统一入口。类厂按传入的 IID 返回指定接口，运行时负责检查注册信息。一个模块内只定义一次入口。契约数组及字符串应具有静态存储期。

一个插件可注册多个类，下面用同一实现注册两个独立的 CID。用这段代码替换上面的导出代码后，按 `kSecondClassId` 也能创建计数器，两个 CID 在注册表中各有独立的服务实例。

```cpp
constexpr auto kSecondClassId = XOS::Xcom::MakeId("574f2dbe-9a29-49e8-8597-a37e1eac8409");
constexpr const char* kAliases[]{kCounterContract, "@demo/counter"};
XCOM_EXPORT_MODULE(
    kModuleId,
    XOS::Xcom::MakeClass<CounterImpl, Counter>(kCounterClassId, kAliases),
    XOS::Xcom::MakeClass<CounterImpl, Counter>(kSecondClassId))
```

实现类可使用标准库类型、重载和 `const` 方法。生成的绑定按接口参数调用相应的 C++ 重载。公开方法的返回类型须符合接口声明，并标记 `noexcept`。启用异常时，本地 `Make` 会传播构造异常，自动生成的插件类厂会将构造异常转换成状态码。禁用异常时，组件构造函数应为 `noexcept`。

需要在本地暴露多个接口时，可用 `using Object = XOS::Xcom::Component<Impl, First, Second>;`。这个类型和已有的 `Implements` 组件都支持 `Make<Object>(args...)`、`Make<Object, Second>(args...)` 和 `MakeClass<Object>(cid, aliases)`。类型声明了 `static constexpr Id cid_` 时，可用 `MakeClass<Object>(aliases)` 读取 CID。需要自定义插件构造参数时，可提供符合 `XComFactory` 契约的类厂。

静态模块用 `registry.RegisterModule(MakeModule(moduleId, classes))` 注册。需要自定义入口时，可用 `XCOM_MODULE_ENTRY(void) XCOM_NOEXCEPT` 实现底层入口。宿主通过 `Registry::LoadModule` 加载插件，组件复用仓库的 `dll` 加载器。生成项目附带 Win32 的 `.def` 文件，用于固定导出名称。

### 给计数器增加只读接口

从 `init` 创建的单类工程开始。目标是让同一对象通过 `Counter` 修改数值，通过 `Demo::Reader` 读取数值。原有 `Counter` 的声明和 IID 保持不变。

**第一步**，新建 `counter-demo/reader.xcom`。这个接口可以使用独立命名空间。

```json
{
  "namespace": "Demo",
  "name": "Reader",
  "iid": "d25f546a-b22c-4433-9578-9a3dc6e2c1b4",
  "methods": [
    {"name": "Read", "returns": "u32", "params": []}
  ]
}
```

新生成的项目会自动发现同目录下的 `reader.xcom`，xmake 和 CMake 都无需改动。需要在编译前手动生成全部接口时，执行 `xcom_idl generate counter-demo`。已有工程可以把原先生成命令中的 `counter.xcom` 路径改为所在目录。

**第二步**，在 `counter-impl.h` 的 `CounterImpl` 公共区添加一个方法。

```cpp
[[nodiscard]] std::uint32_t Read() const noexcept {
    return value_;
}
```

**第三步**，在 `plugin.cc` 和 `host.cc` 的头文件区加入 `#include "reader.h"`。在 `plugin.cc` 保留原有的 `kAliases`，将原来的导出宏替换为下列代码。接口在模板参数中只需列出一次。

```cpp
XCOM_EXPORT_MODULE(
    kModuleId,
    XOS::Xcom::MakeClass<CounterImpl, Counter, Demo::Reader>(kCounterClassId, kAliases))
```

**第四步**，在 `host.cc` 的 `const auto initial = counter->Add(1);` 之后、注销模块之前插入以下代码。

```cpp
XComPtr<Demo::Reader> reader;
status = counter.QueryInterface(reader);
if (status != XCOM_OK) {
    std::fprintf(stderr, "Reader %s\n", StatusName(status));
    return 1;
}
if (reader->Read() != initial) {
    return 1;
}
std::printf("Reader = %u\n", static_cast<unsigned>(reader->Read()));
```

重新执行 `xmake run -P counter-demo host`。应先输出 `Reader = 1`，再输出 `XCOM counter value: 3`。`QueryInterface` 返回同一对象的另一个拥有型引用，计数器没有重新构造。如果只想尝试可选功能，可以把上面的查询代码换成下列简写。

```cpp
if (auto reader = counter.As<Demo::Reader>()) {
    std::printf("Reader = %u\n", static_cast<unsigned>(reader->Read()));
}
```

## 使用注册表和共享服务

需要同时注册多个模块或接入静态插件时，使用 `Registry`。每个独立的 `Registry` 拥有自己的类和服务。需要共用同一份注册信息时，可把注册表引用传给各使用方，或在同一运行时中使用 `Registry::Global()`。

下面的代码适用于原始计数器项目。在返回 `XComStatus` 的函数里执行，`pluginPath` 为动态库路径。引入 `XOS::Xcom` 和 `component-ids.h` 中的项目命名空间。

```cpp
Registry registry;
Id moduleId{};
std::string diagnostic;
auto status = registry.LoadModule(pluginPath, moduleId, &diagnostic);
if (status != XCOM_OK) {
    std::fprintf(stderr, "%s  %s\n", StatusName(status), diagnostic.c_str());
    return status;
}

XComPtr<Counter> first;
XComPtr<Counter> second;
XComPtr<Counter> separate;
if ((status = registry.GetService(kCounterContract, first)) != XCOM_OK ||
    (status = registry.GetService(kCounterClassId, second)) != XCOM_OK ||
    (status = registry.CreateInstance(kCounterClassId, separate)) != XCOM_OK) {
    return status;
}
const auto a = first->Add(1);
const auto b = second->Add(2);
const auto c = separate->Add(2);
std::printf("%u %u %u\n", static_cast<unsigned>(a),
            static_cast<unsigned>(b), static_cast<unsigned>(c));
return registry.UnregisterModule(moduleId);
```

预期输出 `1 3 2`。前两次 `GetService` 按别名和 CID 命中同一个延迟创建的实例。`CreateInstance` 每次都通过类厂构造新对象。两个方法都有直接返回指针的重载，例如 `auto p = registry.GetService<Counter>(kCounterClassId);`，失败时得到空指针。

| 操作 | 生效范围 |
| --- | --- |
| `GetModuleClasses(moduleId, classes)` | 将该模块的类和契约名复制到 `std::vector<ClassInfo>` |
| `GetClassId(contract, cid)` | 按契约名查找 CID，适合读取配置后缓存 |
| `UnregisterModule(moduleId)` | 停止该模块的新查询并移除注册表中的服务引用。已取得的对象仍能使用 |
| `Shutdown()` | 关闭整个注册表，停止新注册和查询。析构时也会清理注册表 |

构造函数可以请求同一注册表中的其他服务。发生循环依赖时，`GetService` 返回 `XCOM_SERVICE_CYCLE`。应用应先停止发起新任务，再关闭注册表，最后等待各线程退出并销毁它们共享的对象。

## 管理接口的生命周期

`XComPtr<T>` 持有一个接口引用。以成功加载计数器的 `Loader loader` 为例，下面的代码展示了拷贝、移动和接口查询。使用 `std::move` 时包含 `<utility>`。

```cpp
XComPtr<Counter> a = loader.CreateInstance<Counter>(kCounterClassId);
if (!a) {
    return XCOM_FACTORY_FAILED;
}
XComPtr<Counter> b = a;           // 拷贝构造
XComPtr<Counter> c;
c = b;                            // 拷贝赋值
auto d = std::move(c);            // c 变空
b = std::move(d);                 // d 变空，b 接管引用
auto identity = a.As<Supports>();
a.Reset();
b = nullptr;
auto again = identity.As<Counter>();
if (again) {
    static_cast<void>(again->Add(1));
}
```

拷贝增加对象引用。移动转移对象引用和动态库的持有权。自拷贝和自移动保留原值。使用 `if (p)` 或 `p != nullptr` 判断是否可调用。`Reset()`、赋空和析构都会释放当前引用。最后一个引用释放时，创建对象的模块执行析构和内存回收，无需用户代码调用 `delete` 或手动减少引用。

`Supports` 是同一个对象各接口共享的基础身份。即使其他接口已释放，仍可从它再次查询业务接口。调用 `QueryInterface(out)` 可以区分接口缺失和接口签名错误，`As<T>()` 适合只关心能否取得接口的场景。

### 处理原生接口句柄

- `p.Borrow()` 返回借用的 `const XComInterface&`，不会增加引用。只在 `p` 保持有效且未被重新赋值时使用。借用者无需释放它。
- 若某个方法通过 `interface*` 输出一个已拥有的同模块句柄 `raw`，成功后用 `auto child = p.AdoptRelated<Child>(raw);` 接管一次。接管后将 `raw = {};`，只通过 `child` 使用该引用。接管的句柄须与 `p` 来自同一模块，或其代码在进程内始终有效。
- 若直接调用 `XComFactory`，由调用者保留对应的工厂句柄并负责配对释放。不要把 `Borrow()` 的结果交给 `AdoptRelated`，否则同一引用会被释放两次。

## 接口兼容性

插件只需用 `XCOM_EXPORT_MODULE` 导出一个无参数的 C 入口。宿主按 `XComGetModule` 查找它。

```cpp
extern "C" const XComModule* XCOM_CALL XComGetModule() noexcept;
```

生成的绑定在插件内部调用普通 C++ 成员函数。跨模块只传递不透明对象地址、函数表和声明过的 C 类型。编译器可以采用不同的 C++ 名字改编、类布局、虚表和标准库。两端的 XCOM 入口和函数指针必须遵守同一机器架构的边界调用约定。x86-64 上使用 Windows x64 或 System V 调用约定，具体取决于目标平台。实现方法本身可以采用编译器能转换的其他调用约定。对无法共享原生调用约定的二进制，需要单独编译桥接模块或采用进程间通信。

`xcom_idl` 为每个方法计算包含 IID、方法名、返回类型和有序参数类型的标识，同时为整个函数表计算布局签名。参数名、实现类名、命名空间和编译器符号名不参与计算。C++ 调用方式始终为 `counter->Add(1)`。

| 取得接口时的情况 | 运行时处理 |
| --- | --- |
| IID 和布局一致 | 直接使用插件的函数表，无额外接口查询 |
| 方法顺序不同，或插件多提供了方法 | 按方法标识构造本地函数表。动态库每次加载独立缓存，后续方法直接调用函数指针 |
| 同一 IID 下缺少必需方法、方法名或类型不匹配 | 返回 `XCOM_ABI_MISMATCH`，简写返回空指针 |
| 插件没有所请求的 IID | 返回 `XCOM_NO_INTERFACE` |

自动适配覆盖生成的 C++ 接口、服务和接口查询。手写接口必须自行约定布局。直接调用 C 类厂后，应先核对 `ops_->layout_` 中的 IID 与签名，再把函数表解释为本地类型。布局不同时可通过 `find_` 按生成的方法标识取得函数指针字段的地址。动态库被卸载前应释放所有裸接口。

例如，宿主只声明了 `Add(u32) -> u32`，插件在它前面增加 `Read() -> u32`，宿主仍可调用 `Add`。如果插件改成 `Add(u16) -> u32`，获取接口会失败。反过来，如果宿主需要 `Read`，但插件只有 `Add`，也会失败。可选能力适合单独分配 IID，并用 `As<T>()` 探测。改变单位、所有权、编码或其他业务语义时，应分配新的 IID，签名检查无法判断这些变化。

宿主与其链接的 `XCOM::runtime` 之间使用 C++ 接口，需采用兼容的 C++ 工具链和运行库。插件只需 `XCOM::sdk`。请分别构建各端，将 `XComPtr`、`Registry`、C++ 异常和标准库对象留在各自模块内。保持 SDK 头文件的默认对齐和 `XCOM_CALL`，不要在外层设置非默认的结构体打包。

## 跨线程使用

每个对象只有一个原子引用计数，各接口共享 `Supports` 身份。不同线程可持有各自的 `XComPtr`，最后一次 `Release` 在对象所属模块销毁对象。若要让多个线程替换同一个指针槽，用 `AtomicXComPtr`。读取一次快照后就能检查和使用它，快照会持有对象和动态库，即使其他线程替换或清空了槽。

```cpp
XOS::Xcom::AtomicXComPtr<Counter> current{registry.GetService<Counter>(kCounterClassId)};

// 任意读取线程
if (auto counter = current.Load()) {
    static_cast<void>(counter->Add(1));
}

// 更新线程
if (auto replacement = registry.CreateInstance<Counter>(kCounterClassId)) {
    current.Store(std::move(replacement));
}
```

`Exchange(newValue)` 发布新值并返回旧值，`Reset()` 清空槽。写入非空值可能需要分配内存，不能假定所有操作都无锁。读线程应在每批操作前取一次 `Load()` 快照。销毁槽前先结束对它的并发访问。同一个普通 `XComPtr` 上的赋值、移动、清空和析构都需要与其他线程的访问同步。

普通类经 `Make<Impl, Interface>` 或 `MakeClass<Impl, Interface>` 适配时，`Component` 默认串行执行同一对象上的接口调用，并支持同线程重入。两个独立方法之间仍可能插入其他线程的调用。需要原子完成的多步业务操作应封装为一个方法。

自行实现组件时，可继承 `SynchronizedImplements<MyObject, Interface...>` 获得同样的串行调用行为。已自行同步的对象可以继承 `Implements<MyObject, Interface...>`，直接调用函数表。直接访问实现类和后台任务仍需组件自行同步。可参考使用原子计数的 [CounterObject](../../benchmark/xcom/counter-object.h)。

同一个运行时内，服务构造可以依赖其他注册表。跨线程的循环依赖同样返回 `XCOM_SERVICE_CYCLE`。已初始化的服务跳过构造锁。

卸载带有后台任务的插件时，先停止接收新任务并结束回调，确保所有工作线程退出后再释放最后一个对象或工厂。运行时只跟踪持有的引用，无法发现插件自行保存的裸地址或仍在运行的后台线程。

## 检查与基准

### 查看插件导出信息

`xcom_inspect` 打开可信的动态库并调用模块入口。传入供当前系统和架构加载的 `.dll`、`.dylib` 或 `.so` 文件。下面以 macOS 的单配置 CMake 构建为例。

```sh
xcom_inspect counter-demo/cmake-build/libplugin.dylib
xcom_inspect --json counter-demo/cmake-build/libplugin.dylib
```

输出示例中的 UUID 由创建项目时随机生成。

```json
{
  "module_id": "6deb3320-1dce-468c-9f74-c3bcbc5b5c98",
  "classes": [
    {
      "cid": "d9cf9e31-dedf-4866-b8be-d0aef025dc91",
      "contracts": ["@xcom.starter/6deb3320-1dce-468c-9f74-c3bcbc5b5c98/counter;1"]
    }
  ]
}
```

`module_id` 对应 `kModuleId`。`classes` 数组列出每个类的 CID 与契约名。检查工具不会创建业务对象，具体接口是否可用还需调用 `CreateInstance` 或 `QueryInterface`。排查时先确认工具能加载文件，再检查 CID，最后校验接口声明和生成头文件。

### 运行仓库测试

在仓库根目录运行下面的命令。第一条验证运行时和动态加载，第二条验证 SDK 安装、迁移、接口生成、宿主与插件互调以及静态模式。

```sh
python3 benchmark/run-clean.py --xcom_only=y -m release -y -- xmake test -y 'xcom_*/*'
python3 benchmark/run-clean.py --xcom_only=y -m release -y -- python3 benchmark/xcom/sdk-smoke.py
```

### 测量调用开销

```sh
xmake f --xcom_only=y -m release
xmake build xcom_benchmark
xmake build xcom_fixture
xmake run xcom_benchmark
xmake run xcom_benchmark /path/to/libxcom_fixture.dylib
```

不传参数时注册静态测试模块。传入本次构建的 `xcom_fixture` 文件路径时测试动态插件。基准报告每次操作的纳秒数。`Reordered arrow call` 在计时前已完成布局适配，衡量的是后续方法调用。比较结果时保持设备、编译选项和加载模式一致。

高频调用时，先创建或查询接口，在循环外保留 `XComPtr`。如果服务会被替换，每批操作读取一次 `AtomicXComPtr`。按名称查找和类厂构造适合放在初始化阶段。完整测试实现见 [counter.xcom](../../benchmark/xcom/counter.xcom)、[reordered-counter.xcom](../../benchmark/xcom/reordered-counter.xcom)、[fixture.cc](../../benchmark/xcom/fixture.cc) 和 [performance.cc](../../benchmark/xcom/performance.cc)。
