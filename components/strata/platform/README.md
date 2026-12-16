# Strata 挂载接口

[MountSession](mount.h) 绑定一个 `Volume`、`Dev::Workspace` 或 `Dev::WorkspaceVolume` 和一个固定的宿主目标。它独占一次挂载，持有驱动登记、目标路径和卸载互斥锁。只做卷内读写的应用使用 [fs/dev-cxx.h](../fs/dev-cxx.h)，无需创建会话或引入平台头文件。

## 整卷挂载

传入已打开的 [WorkspaceVolume](../WORKSPACES.md) 即可构造 `Platform::MountSession session(volume, target)`。单独挂载时传入该卷已打开的 `Dev::Workspace`。两种方式使用相同的 `Mount()`、`Unmount()` 和 `State()`。macOS 的命令行示例支持 `strata_mount_folder /absolute/all.strata /absolute/empty-folder --workspaces`。

卷根目录权限为 `0555`，只显示工作区名称。进入任一工作区后正常读写、保存和改名。系统软件直接修改根目录会收到错误，驱动不弹额外提示。以下是本机 macOS 的 NFSv3 实测，访达和编辑器可以自行翻译错误、隐藏不可用的操作，也可能在跨区移动时改用复制后删除。

| 操作 | 返回结果 |
| --- | --- |
| 根目录新建文件、文件夹，改工作区名 | `EACCES` 13，Permission denied |
| 删除空工作区目录 | `EROFS` 30，Read-only file system |
| 直接跨区改名 | `EXDEV` 18，Cross-device link |

[MountTree](mount-tree.h) 只对整卷视图翻译路径、描述符和文件标识。仅列出根目录不会打开全部工作区。第一次进入工作区时复用已打开的引擎，或按需打开。整卷视图使用过的子工作区在卸载前保持打开，防止宿主的旧句柄指向另一个同名工作区。删除这些工作区前先卸载再关闭应用持有的工作区。挂载期间通过开发接口改名时，已有描述符仍指向原工作区。宿主可能缓存目录项。

## 从旧接口迁移

| 原调用 | 现在的调用 |
| --- | --- |
| `volume.Mount(target)` | 创建 `Platform::MountSession session(volume, target)`，在服务线程调用 `session.Mount()` |
| `workspace.Mount(target)` | 构造时直接传入 `workspace`，无需取出底层卷 |
| `volume.Unmount(target)` 或 `workspace.Unmount(target)` | 在控制线程调用同一个对象的 `session.Unmount()` |
| 检查 `-1` 和 `errno` | 先检查 `Dev::Status`。需要诊断时，在调用线程立即读取 `errno` |
| 通过文件系统头文件访问 `Platform::Capabilities()` | 显式包含 [platform/features.h](features.h) 或 [platform/mount.h](mount.h) |

以下代码在卷已打开的情况下创建会话。服务线程可以在启动后不久返回错误。控制线程收到系统或应用的退出事件时才请求卸载。

```cpp
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/platform/mount.h>

#include <thread>

using namespace XOS::Strata;

Platform::MountSession session(workspace, target);
Dev::Status outcome = Dev::Status::NOT_OPEN;
std::thread server([&] { outcome = session.Mount(); });
```

- `Mount()` 阻塞到宿主弹出、驱动退出或启动失败。一个卷只允许一个会话持有生命周期保护。挂载期间再次挂载和请求关闭都会返回 `BUSY`。卷的其他线程仍可读写。
- `session.Unmount()` 只请求当前会话卸载。返回 `SUCCESS` 后调用 `server.join()`，检查 `outcome`，然后检查 `workspace.Shutdown()`。会话和卷都必须活到线程结束。外部已经弹出卷时也要等待服务线程退出。
- `session.State()` 返回 `IDLE`、`STARTING`、`MOUNTED` 或 `STOPPING`。状态只代表读取的瞬间。若控制线程在服务线程进入 `Mount()` 前调用 `Unmount()`，空闲会话返回 `NOT_FOUND`。应用应区分尚未启动和线程已经结束。
- 从 `STARTING` 开始即可调用 `Unmount()`。它会请求取消，必要时等待本次启动登记驱动再卸载，或等到本次启动结束。等待期间不会占用卷的读写锁。宿主拒绝卸载时保留会话，解除占用后重试。
- `Capabilities()` 只描述编译能力。缺少平台驱动或构建时关闭 `--strata_mount=n` 会返回 `UNSUPPORTED`。挂载失败、正常退出和外部弹出都会释放生命周期保护。
- 卷内操作的持久化语义见[配置说明](../OPTIONS.md)。普通写入成功后可立即读到修改。需要持久化确认时检查 `Flush`、`Fsync` 或正常关闭结果。

## 平台选择

| 系统 | 目标与条件 |
| --- | --- |
| macOS | 使用已存在的空目录。编译时包含 Apple 原生 FSKit 和本机 NFSv3。默认优先使用应用内已启用的 [StrataFS 扩展](macos/README.md)，缺少能力时回退到本机 NFSv3。可用 `MountPolicy::FSKIT_ONLY` 禁止回退。权限、目录或 I/O 错误直接返回。[示例](../../../benchmark/strata/mount-folder.cc)对应 `strata_mount_folder` |
| Linux | 安装 FUSE 3 开发包并提供可用的运行环境。目标为挂载目录 |
| Windows | 默认编译 Dokany 2 适配，目标为盘符或空目录。明确提供 `--strata_fuse_root` 可选择 WinFsp。Windows 驱动、安装和真实挂载仍待实机验证 |
| 移动端和其他未适配环境 | 通过相同接口返回 `UNSUPPORTED` |

## 存储与平台的边界

驱动选择和宿主调用均位于 `platform/`。[storage.h](storage.h) 提供宿主容量查询和历史导出所需的文件创建能力。文件映射、后台工作线程和容器读写继续走各自的平台抽象。

[Lease](../fs/lease.h) 仅在取得和释放时使用卷已有的互斥锁。它和 `RequestShutdown` 共享同一个准入条件，防止关闭抢在服务登记前完成。[生命周期测试](../../../benchmark/strata/lifecycle.cc) 覆盖启动失败、重复占用、关闭竞争与未开启挂载的构建。
