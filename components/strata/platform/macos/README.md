# Strata 在 macOS 上的挂载与导入

## 选择访问方式

| 用法 | 路径 | 使用条件 |
| --- | --- | --- |
| 批量导入本地文件 | 从访达拖进 PocketFolder 当前工作区的文件列表，调用 [ImportFinderItems](../../../../app/pocket-folder/platform/macos/desktop-import.mm) | 无需挂载。复制普通文件的内容和目录结构，保留源文件，不能保留资源分支、ACL 和 Finder 标签 |
| 第三方应用访问真实目录 | [MountSession::Mount()](../mount.h) 优先原生 FSKit，缺少能力时使用本机 NFSv3 | 已存在的可写空目录。FSKit 需要匹配宿主的已启用扩展 |
| 只允许原生扩展 | `session.Mount(Platform::MountPolicy::FSKIT_ONLY)` | 不支持时返回 `Dev::Status::UNSUPPORTED`，不启动 NFS |

`Mount` 在服务线程运行到卸载结束。另一线程可以在 `State() == Platform::MountState::MOUNTED` 时查询 `Backend()`。已登记的后端包括 `FSKIT`、`NFS_V3`、`FUSE`、`WINFSP`、`DOKANY`。没有活动驱动时返回 `NONE`。PocketFolder 的 `Mount::Backend()` 转发该查询。结束时调用 `Unmount()` 并等待服务线程返回，最后关闭卷。切换扩展只影响下一次挂载。自动模式下，目标目录无效、驱动启动后发生的 I/O 错误和明确的访问拒绝都会返回给调用者。

## 原生扩展

- Strata 使用 [FSGenericURLResource](https://developer.apple.com/documentation/fskit/fsgenericurlresource)，该 API 从 macOS 26 起可用。构建扩展需要 macOS 26 或更新的 SDK。较早的系统只能走本机 NFSv3，应用与所有依赖也必须支持目标系统。
- macOS 打开 `strata_mount` 时包含两套驱动。构建 `pocket_folder` 会依赖 `strata_fskit`。可以单独构建后者，产物是 `StrataFS`。旧 SDK 构建应使用全新输出目录，避免混入之前的扩展。
- [bundle.py](../../../../app/pocket-folder/platform/macos/bundle.py) 把扩展放在 `Contents/Extensions/StrataFS.appex`，登记宿主标识对应的 `.strata` 模块。两者使用同一个团队签名和 [App Group](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.application-groups)。通过 `POCKET_SIGN_IDENTITY` 和 `POCKET_TEAM_ID` 设置本机签名身份及团队。按签名配置为宿主和扩展分别提供 `POCKET_APP_PROFILE`、`POCKET_FSKIT_PROFILE`，检查扩展的 [FSKit entitlement](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.fskit.fsmodule)。默认临时签名只用于编译和包结构检查，不能据此判断系统允许加载。
- 启动应用后，在「系统设置 → 通用 → 登录项与扩展」找到对应应用的文件系统扩展，启用 FSKit Modules。参见 [Apple 的扩展启用步骤](https://developer.apple.com/documentation/fskit/building-a-passthrough-file-system)。无需安装 macFUSE。普通命令行程序没有配套扩展，自动选择本机 NFSv3。
- 驱动通过 `FSClient` 核对匹配的扩展标识和启用状态，随后用 `/sbin/mount -F -t strata` 发起挂载。资源 URL 只有随机会话 UUID。扩展通过共享组内的 Unix 域套接字与宿主交互，校验本地用户身份。宿主持有唯一的挂载树，扩展不重新打开卷文件。系统助手成功、扩展已连接且挂载表中有目标后才发布 `FSKIT`。
- 当前实现支持普通文件、目录、打开句柄、读写、截断、枚举、替换、重命名、删除和同步。未实现硬链接、符号链接、完整的时间戳设置和扩展属性。整卷根目录只读，跨工作区改名返回 `EXDEV`。
- 两套 macOS 驱动对整卷挂载时新打开的工作区启用分组 WAL。共享已打开的工作区沿用原设置。写入返回后可读，要求持久化应检查同步或关闭结果。FSKit 的同步请求会调用卷的 Flush。NFSv3 的稳定写入、COMMIT 和目录变更需要等待相应的持久化操作。

## 验证与性能

在仓库根目录以 `--strata_only=y -m release --strata_unsafe_bench=n` 配置独立构建。各目标放在 [benchmark/strata](../../../../benchmark/strata) 中。

| 入口 | 验证范围 |
| --- | --- |
| `strata_fskit_callbacks` | 调用真实扩展方法，覆盖工作区隔离、只读拒绝、跨帧读写、替换后旧句柄、游标分页和重开 |
| `strata_fskit_callbacks --small-files` | 进程内调用扩展回调，经套接字连接宿主，交替测试逐文件和整批同步。排除内核、扩展调度及访达 |
| `strata_mount_copy --folder` | 默认策略挂载。每行记录实际后端，普通命令行环境通常是 NFSv3 |
| 打包后的 `StrataProbe --fskit` | 只允许 FSKit 实挂。先运行挂载试验，成功后才测 APFS 对照，重开卷核对文件 |
| `pocket_folder_import` | 在 `--pocket_folder_only=y` 构建中测应用导入函数，含源文件读取与最终 Flush，不含 UI 刷新 |

严格实挂测试先构建 `strata_mount_copy`、`strata_fskit`，为测试宿主 `com.xos.strataprobe` 及扩展 `com.xos.strataprobe.strata` 配好相应签名。下方的 `build_dir` 指两个产物所在目录，`output` 指不含同名应用的持久目录。

```sh
python3 -B benchmark/strata/fskit-probe.py "$build_dir" "$output"
open -gjW "$output/StrataProbe.app"
# 在系统设置中启用 StrataProbe 对应的 FSKit Modules 后执行
"$output/StrataProbe.app/Contents/MacOS/StrataProbe" --fskit
```

测试应用无参数启动只登记扩展。若系统拒绝启用，先检查签名、团队、描述文件和扩展授权。运行结果只有表头且进程失败表示未得到挂载数据。详见[本次验证记录](../../../../benchmark/strata/results/20261216-native-mount/README.md)。
