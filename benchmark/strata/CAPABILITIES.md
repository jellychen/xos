# Strata 与 LayerFS 的能力对照

2026-12-15，参照本机 LayerFS 源码 [4ae22f3 的 2.0.0 调用表](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/docs/versioned/2.0.0/calls.md)。下面按调用表的十个分组覆盖 93 个调用条目。对照的是可观察行为。Strata 提供本地 C++ 卷接口，缺少同名 CLI、Node 和 Python 绑定。一个底层接口能支持部分操作，并不表示已经兼容对应调用的全部参数、权限、持久化、并发和错误语义。

## 本地文件与版本

| 组 | LayerFS 调用 | 目前能做什么 | 缺口 |
|---|---|---|---|
| file | `read` `stat` `list` | 当前工作区与指定快照均可按路径读取、查询、列目录 | 大目录分页与一致性游标 |
| file | `write` `edit` `rm` `mkdir` `mv` | `Write`、`Pwrite`、`Edit`、`Unlink`、`Rmdir`、`Mkdir`、`Rename` | 分支条件更新、文本精确替换和完整递归操作 |
| file | `cp` | `CloneFile` 从当前或指定版本新建普通文件。按段共享，修改后各自独立 | 目录树复制、受保护文件重加密 |
| file | `apply` | `Batch` 中一组卷操作可原子提交或撤销 | 统一补丁解析、按预期分支头做条件提交 |
| file | `history` `blame` | `GetFileHistory` 追踪保留快照中的文件身份和改名 | 无逐行归属与多父历史遍历 |
| file | `glob` `grep` | `Search` 用文件名三元组索引在当前工作区做子串检索 | 通配、按历史版本搜索正文、正则与上下文 |
| commit | `list` `get` | `GetVersions` 返回保留的工作区版本、时间、标签和说明，可按 ID 查文件 | 完整的提交对象、父提交图与分页 |
| commit | `diff` | `DiffVersions` 比较两端的路径、权限、保护标识和内容，输出变化路径 | 文本补丁、路径过滤和游标 |
| branch | `list` `get` `fork` `merge` `publish` `remove` | [分支接口](../../components/strata/BRANCHES.md)支持枚举、查询、指定祖先创建、检出、三方合并、条件发布和删除 | 单卷单个活动写工作区，缺多客户端权限策略及完整的远程调用协议 |
| workspace | `mount` `unmount` `commit` | [Platform::MountSession](../../components/strata/platform/mount.h) 负责挂载和卸载，`CreateVersion` 生成全卷快照 | 隔离的多个可写工作区、预期分支头校验 |
| workspace | `list` `exec` `cancel` `status` `changes` `doctor` | 有待写字节数、退出状态、历史版本间比较 | 缺工作区注册管理、命令执行取消、未提交差异和工作区诊断 |

## 存储、管理与运行环境

| 组 | LayerFS 调用 | 目前能做什么 | 缺口 |
|---|---|---|---|
| store | `create` `get` `compact` `verify` | `Attach` 创建或打开单卷，`Settings`、`Usage` 查询配置与空间，`Compact` 整理，`VerifyStorage` 检查空间、页映射和普通正文 | 完整物理及历史可达性审计、加密负载鉴定、进度及取消 |
| store | `list` `connect` `disconnect` `attach` `detach` `move` `remove` `upgrade` `repair_mount_holders` `doctor` `tree` | 卷生命周期由应用直接管理 | 缺存储目录服务、远程连接管理、格式升级、挂载持有者修复和系统诊断 |
| project | `init` `list` `get` `stats` `export` `delete` `prune` `hide_path` `doctor` `verify` | 可将一个卷用于一个项目，查询空间、导出历史单文件、做卷校验 | 多项目注册、目录树导入导出、项目删除和清理、项目级验证与路径策略 |
| backup | `connect` `disconnect` `list` `create` `restore` `doctor` `test_write` | 正常关闭后可复制单个主文件，外部密钥单独保管 | 缺在线一致性备份、目标管理、备份校验与恢复演练 |
| home | `init` `get` `log` `clear_log` `doctor` `move` | 可由应用显式指定卷路径 | 缺全局配置目录、调用审计日志、迁移和诊断 |
| sandbox | `create` `list` `get` `remove` `files` `log` `doctor` `tree` | 尚未提供 | 隔离运行环境及其管理接口 |
| machine | `list` `get` `images` `load_image` `prune` `stats` `files` `log` `start` `stop` `create` `remove` `update` `doctor` `tree` | 尚未提供 | 计算节点、镜像和运行时管理 |

手册 `project` 标题标注 8 项，实际表格有 10 行。`store` 标题标注 14 项，实际有 15 行。按表格逐行核对分组和调用名，共 93 项。

## 影响数据正确性的区别

- 固定段默认 16 MiB，写时复制页默认 64 KiB。按页计算候选指纹后还会逐字节确认去重。小改动可记录有界增量。新 M4 卷可在页内查找偏移变化的相同字节段。固定页边界仍然存在，缺少跨库同步的 Merkle 根。
- 命名分支头与分支间必要合并基线参与保留检查。缩小保留数可能返回 BUSY，避免提前删除仍有引用的历史。读历史使用版本号与当时路径。
- 当前检查不校验全部引用计数和加密明文。回滚测试独立记录每个版本的预期内容，并检查历史路径和缺失路径。两类检查相互补充。
- [当前可靠性与性能结果](SPACE.md) 单独报告各个操作的目标和结果。每一项都达到三倍并且补齐调用缺口后，才具备全面领先的依据。
