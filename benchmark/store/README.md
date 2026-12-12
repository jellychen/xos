# 本地存储的平台支持

KV 和 [SQLite ORM](db/README.md) 独立选择后端。完整工程按需使用
`add_deps("local_store")` 和 `add_deps("store_db")`。单独配置时可选
`--local_store_only=y` 或 `--store_db_only=y`。

| 模块 | 入口头文件 | 编译开关 | 运行时查询 |
| --- | --- | --- | --- |
| KV | `components/store/kv.h` | `XOS_STORE_HAS_LEVELDB` | `XOS::Store::IsCurrentSystemSupported()` |
| ORM | `components/store/db/table.h` | `XOS_STORE_HAS_SQLITE` | `XOS::Db::IsCurrentSystemSupported()` |

后端可用时开关为 `1`，查询返回 `XOS::SystemSupport::SUPPORTED`。缺少后端时开关为
`0`，入口头文件只提供能力查询，返回 `XOS::SystemSupport::UNSUPPORTED`。用预处理条件
包住访问数据库的代码。查询不会打开文件，实际路径、权限和锁冲突由打开操作报告。

```cpp
#include <components/store/db/table.h>
#include <components/store/kv.h>

auto kvSupport = XOS::Store::IsCurrentSystemSupported();
auto dbSupport = XOS::Db::IsCurrentSystemSupported();

#if XOS_STORE_HAS_LEVELDB
XOS::LocalStore preferences("preferences");
#endif
#if XOS_STORE_HAS_SQLITE
auto db = XOS::Db::Database::OpenMemory();
#endif
```

## 选择目标

| 目标 | 构建方式 |
| --- | --- |
| Windows、macOS、Linux、Android、Wear OS、iOS、iPadOS、watchOS、tvOS、HarmonyOS/OpenHarmony | 对应的 Xmake 平台使用可选原生依赖。Wear OS 使用 Android NDK，iPadOS 使用 iOS SDK。Windows 使用 `windows` 或 `mingw`，以启用支持 Unicode 路径的 LevelDB 补丁。 |
| visionOS | LevelDB 使用原生包，SQLite 按真机或模拟器 SDK 分别检查链接。 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | 用 `bsd` 或 `cross` 的目标工具链检查 C++20、文件系统、互斥锁和目标库。KV 需要 LevelDB 和 Snappy，ORM 需要 SQLite 3.37 及所用接口。 |
| Emscripten、WASI、Generic 和未知目标 | 只编译能力查询，无需 SQLite、LevelDB 或 Snappy。 |

用 `-p cross` 时通过 `--target_os="DragonFly BSD"` 等参数指定目标系统，同时配置匹配的
工具链和 SDK。设置系统名不会切换编译器。构建只检查目标代码能否编译和链接，不运行
交叉编译产物。目标 ABI 不匹配、链接检查失败或可选依赖不可用时，对应模块只提供查询。
通用 `cross` 的 Windows 目标无法确认 LevelDB 补丁，也只提供 KV 查询。

## 验证

从仓库根检查 23 个目标的选择逻辑。用 `--store_stub=y` 可以在本机强制关闭两个原生后端。

```sh
xmake lua benchmark/store/platform-tests.lua
python3 benchmark/run-clean.py -y --local_store_only=y --store_stub=y -- xmake test local_store_unsupported_tests/unsupported
python3 benchmark/run-clean.py -y --store_db_only=y --store_stub=y -- xmake test store_db_unsupported_tests/unsupported
```

原生桌面回归在实际读写前检查后端是否可用。

```sh
python3 benchmark/run-clean.py -y --local_store_only=y -- xmake test local_store_tests/local_store
python3 benchmark/run-clean.py -y --store_db_only=y -- xmake test store_db_tests/store_db
```
