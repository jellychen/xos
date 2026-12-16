# Strata

Strata 将目录、文件数据、索引和工作区历史保存在一个主文件中。引擎位于 [fs](fs/)，操作系统适配位于 [platform](platform/)。当前版本见 [默认配置与开发示例](OPTIONS.md)。此前的 [39 项 LayerFS 性能对比](../../benchmark/strata/DEFAULTS.md) 和 [强杀与恢复对照](../../benchmark/strata/RECOVERY-COMPARISON.md) 保留为历史基线。大规模测试见 [千万文件合并与缓存耗尽延迟](../../benchmark/strata/LATENCY.md)。此前的 [强杀恢复、全版本校验、千万文件与写回停顿实测](../../benchmark/strata/FAULTS.md) 和 [多文件交替读写、重开与页大小实测](../../benchmark/strata/THROUGHPUT.md) 保留了旧版数据。其他场景见 [Strata、LayerFS 和 APFS 三方性能测试](../../benchmark/strata/COMPARISON.md)、[大文件分段校验、预读与恢复测试](../../benchmark/strata/SLICES.md) 和 [LayerFS 功能对照](../../benchmark/strata/CAPABILITIES.md)。以往记录见 [恢复、缓存与三方实测](../../benchmark/strata/RELIABILITY.md)、[分页元数据、千万文件恢复和四方对照](../../benchmark/strata/METADATA.md)、[前台延迟和三方基线](../../benchmark/strata/OPTIMIZATION.md) 与 [上一轮基线](../../benchmark/strata/PERFORMANCE.md)。

本轮新增[分支、检出与冲突处理](BRANCHES.md)及[真实文件占用、故障与吞吐量报告](../../benchmark/strata/SPACE.md)。早期报告的卷布局、编译开关和测试设置可能不同。

[压缩页局部读取与兼容性复测](../../benchmark/strata/results/20261216-seekable/README.md)包含同机五轮读写对比、重开后的长轨迹和新旧卷双向校验。默认对适合的 64 KiB 页尝试独立压缩帧。频繁顺序写入的业务可评估[关闭分帧试压](OPTIONS.md#压缩页的局部读取)的效果。

## 多工作区

[单文件多工作区](WORKSPACES.md)支持同时打开和挂载多个独立文件系统。物理卷统一调度缓存、写回和 GC，每个工作区单独管理版本和分支。整卷挂载时根目录只列出工作区，增删改名通过开发接口完成。[性能与恢复实测](../../benchmark/strata/WORKSPACES.md)对比单工作区、共享卷、并发和缓存受限的结果。

## 开发接口

[Doctor 离线检查与恢复](DOCTOR.md)通过 [dev.doctor.h](fs/dev.doctor.h) 提供异步开发接口，支持检查 LOG 卷、修复可信元数据副本、恢复已验证的 WAL、核对垃圾引用及导出当前或历史文件。默认只检查，可通过回调或 `Cancel()` 请求取消。

C++20 项目依赖 xmake 目标 `strata`。建议包含 [dev-cxx.h](fs/dev-cxx.h)，使用 `XOS::Strata::Dev::Workspace` 管理卷和版本、`Dev::File` 进行缓冲读写、`workspace.At(id)` 查看只读历史。对象接口的使用和生命周期见 [配置与示例](OPTIONS.md)。

底层接口仍可包含 [dev.h](fs/dev.h)。创建 `Volume volume`，检查 `volume.Attach("example.strata", options)` 的返回值。同一主文件一次由一个卷实例独占。共享同一个实例时，调用方应确保所有线程、会话和挂载都先于卷退出，每个线程使用独立的输出对象。

[Volume](fs/volume.h) 接受卷内 UTF-8 绝对路径，沿用 POSIX 的负返回值和 `errno`。描述符只在所属卷内有效。[Posix](fs/posix.h) 提供相对路径、目录描述符、`OpenAt`、`RenameAt`、`UnlinkAt`、`Dup`、`Dup2`、`Umask`、读写和截断。尚无符号链接、硬链接和完整用户权限模型，未通过完整 POSIX 一致性认证。

[可运行示例](../../benchmark/strata/create.cc) 对应目标 `strata_create`，在私有临时目录建卷、写文件、保存两个版本、按版本读取、回滚和重新打开。macOS 挂载示例可单独构建 `xmake build strata_mount_folder`。用法为 `strata_mount_folder /absolute/work.strata /absolute/empty-folder [--log|--sqlite|--workspaces]`。使用已有卷时必须选对后端，目标必须是空目录。

`Dev` 的版本、回收和粉碎操作返回 `enum class Status`。下例给发生过变化的工作区打版本。标签和说明都可省略。

```cpp
#include <components/strata/fs/dev.h>

using namespace XOS::Strata;

/**
 * @brief Save a labeled version of the entire workspace.
 * @param volume Attached source volume.
 * @param id Receives the new identifier on success.
 * @return SUCCESS, NO_CHANGES or a storage error.
 */
Dev::Status Save(Volume& volume, std::int64_t& id) {
    return Dev::CreateVersion(volume, id, "v1.2", "更新封面和目录\n保留原图");
}

/**
 * @brief Export a retained file at its historical name, even after a rename.
 * @param volume Attached source volume.
 * @param id Workspace version identifier.
 * @param destination New file on the host filesystem.
 * @return SUCCESS after close, or the lookup or copy failure.
 */
Dev::Status Copy(Volume& volume, std::int64_t id, const std::filesystem::path& destination) {
    std::vector<FileVersion> history;
    auto result = Dev::GetFileHistory(volume, "/book/cover.png", history);
    if (result != Dev::Status::SUCCESS) {
        return result;
    }
    for (const auto& item : history) {
        if (item.info_.snapshot_ == id) {
            return Dev::ExportFileVersion(volume, item, destination);
        }
    }
    return Dev::Status::NOT_FOUND;
}
```

## 选择元数据后端

新卷默认使用 [LOG 分页元数据](fs/metadata/README.md)，合并普通写入并分组同步。每次打开已有卷时选择原来的后端。默认只编译 LOG。下面的旧卷示例需要 `--strata_sqlite=y`，可以在不同实例里打开不同后端的卷。

```cpp
XOS::Strata::Volume volume;
auto status = volume.Attach("sample-log.strata");

XOS::Strata::Volume oldVolume;
XOS::Strata::Options sqlite{.metadata_backend_ = XOS::Strata::MetadataBackend::SQLITE};
auto oldStatus = oldVolume.Attach("existing-sqlite.strata", sqlite);
```

- `LOG` 默认新建 `STRATAM4`，仍能识别旧 `STRATAM3`，重放日志最多 4 MiB，元数据按 32 KiB 页读取。每次打开可用 `metadata_memory_bytes_` 指定 64 到 128 MiB 的元数据预算，默认上限 128 MiB，按需分配。内容缓存按整卷已提交长度在 128、256、512 MiB 之间调整，待写入缓冲另有 128 MiB 默认限额，映射、业务输出及进程总内存单独计算。`Usage` 中的 `metadata_memory_`、`metadata_pages_`、`metadata_log_` 分别为存储对象及已分配页区、有效树页和有效日志字节数。
- SQLite 和 LOG 都使用单个卷主文件。SQLite 可能暂时有相邻 `-journal`，异常退出后要连同主文件保留至恢复成功。LOG 直接把日志、树、正文和快照放在卷内。正常关闭后可复制主文件，外部保护密钥另行保存。
- 后端没有自动迁移。传错格式会拒绝打开。编译时可用 `--strata_metadata=n --strata_sqlite=y` 只构建 SQLite，此时默认改用 SQLite，显式选择 LOG 返回 `ENOTSUP`。
- `mapped_read_bytes_` 默认零。可选上限 2 MiB，仅用于正文与 LOG 页的只读窗口。映射失败会退回原生读，写入和缩容前解除映射。仅建议在受控的本地存储上测试。映射建立后的缺页 I/O 错误可能使进程退出。
- 新卷默认最多容纳 1,000 万个活动普通文件。已有卷的持久化限额不变。日志阈值和映射窗口均按本次打开设置。

### LOG 逐笔写日志，分组同步

对需要在进程被杀后找回普通写入的工作区，可传入 `XOS::Strata::Options{.log_wal_ = true}`。此选项默认关闭，只适用于 `LOG`、`workspace_ = true`、正数 `writeback_bytes_` 和启用同步的构建配置。现有 SQLite 卷不能直接切换后端。

| 操作 | 成功返回时的含义 |
| --- | --- |
| 默认工作区普通写入 | 可能仍在进程缓冲中。进程退出可能丢失这部分写入。 |
| 开启 `log_wal_` 的普通 `Write`、`Pwrite`、名称和长度变更 | 操作提交时正文和元数据已交给宿主系统，正常读可见。进程被杀后可重放完整事务。整机掉电可能丢掉尚未同步的尾部。 |
| `Flush`、`Fsync`、成功的快照、回滚或 `Shutdown` | 等待此前的变更完成持久化。检查返回结果。关闭一个描述符不会同步整个 WAL 组。 |

LOG 的默认缓冲模式下，多个文件共用的写回额度耗尽时，可以把连续的写回事务合并同步。第一组先同步发布允许恢复的根，后续完整事务才可以使用卷内 WAL。尚在内存中的写入仍可能丢失。对持久化有要求时，请检查显式同步的结果。

逐笔 WAL 跳过进程内写合并和名称批处理。`PendingBytes` 只计算进程内的待写缓冲，使用 `volume.Usage(space)` 的 `space.wal_transactions_` 观察尚未同步的事务数。计时器从第一笔开始计时，默认 1 秒。检查点、正文用量超过预算、回收尾部和要求同步的操作可能让前台提前等待。单文件覆盖和多文件交替写入都可使用默认缓冲模式。需要逐笔把事务交给宿主时，可对照 [WAL 故障注入](../../benchmark/strata/WAL.md) 和 [新写回模式实测](../../benchmark/strata/WRITE-GROUP.md)。

异常退出后用本版本按原后端打开。即使本次关闭了 `log_wal_` 和 `spill_wal_bytes_`，也会先处理上次的 WAL。旧版无法重放未同步的 WAL，切勿用旧版接管异常退出的卷。恢复如何同时验证元数据和正文见 [单文件提交与恢复](fs/metadata/README.md)。

## 版本和回滚

`workspace.GetFileHistory(path, history)` 按文件身份跨改名查找，`workspace.GetPathHistory(path, entries)` 按名称查找。同名文件被重建后，用 `workspace.At(id).GetFileHistory(oldPath, history)` 从指定快照中的旧身份追踪历史。用 `workspace.At(id).ReadFile(oldPath, bytes)` 直接读取该快照，或用 `Read` 分段读取。保留数量对全卷生效，默认 64 个，可用 `GetRetention` 和 `SetRetention` 查看和修改。示例见 [C++ 接口测试](../../benchmark/strata/dev-cxx.cc)。

- `CreateVersion(volume, id, label, message)` 保存整个工作区。标签上限 255 字节，说明上限 8192 字节（超过 4096 字节的说明需要支持新上限的客户端读取），可有换行，均不可含 NUL。空卷、同一文件内容改回原样、只改说明或时间戳均返回 `NO_CHANGES` 并保留调用方原有的 id。文件内容、路径、保护密钥或权限的变化可以生成版本。删除目录并在原路径重新创建会产生新目录身份，即使所有子项和字节都恢复原样，也可生成版本。
- `GetVersions(volume, snapshots)` 按新到旧返回 `version_`、微秒时间戳 `time_`、`label_` 和 `message_`。`Rollback(volume, id)` 切换整个工作区，当前没有打版本的路径和内容会从活动视图消失。可切回仍保留的更新版本。没有单文件打版本和回滚接口。
- `Dev::DiffVersions(volume, from, to, paths)` 比较两个仍保留的版本，返回排序后的变化路径。按存在性、目录身份、类型、权限、保护标识和内容比较，忽略仅时间戳变化。改名可同时列出新旧路径，不切换当前视图。
- `Dev::CloneFile(volume, source, destination, version)` 在同一卷的新路径创建有独立身份的普通文件。版本号为零表示当前文件。初始共享段，修改时写时复制。拒绝覆盖、目录和受保护的源文件。
- `GetFileHistory` 根据文件身份跟踪改名和移动。已删除文件可用最后的路径查询。同名新建的文件拥有独立身份。每个 `FileVersion` 含历史路径 `path_`、文件元数据 `info_` 和工作区描述 `snapshot_`。不同工作区版本可以共享同一个文件修订。`info_.snapshot_` 是历史读取选择器，`info_.version_` 是内部修订号。
- `ReadFileVersion(volume, item, buffer, count, offset, copied)` 按范围读取，成功抵达 EOF 时 `copied` 为零。`ExportFileVersion` 以最大 1 MiB 的缓冲区分段复制到宿主机新文件，拒绝覆盖。过期的记录返回 `NOT_FOUND`，中途失败时尝试清理未完成副本。副本为明文，源卷之后的粉碎无法撤销该副本。
- `Volume::StatVersion`、`PreadVersion`、`ReaddirVersion` 按历史路径查询。`Blocks` 和 `BlockHistory` 显示共享逻辑段的出生版本。`Volume::History` 保留按路径查找的能力。
- 变更时按受影响的路径更新净差异计数，比较稀疏映射和不同叶节点的可见字节。发布快照只写标记和配置，达到保留上限时移除一个旧标记。回滚持久化视图选择器。两者的逻辑索引操作次数不随变更路径数增长。B-tree 查找、写回未提交内容和磁盘同步仍有成本，不保证端到端严格 O(1)。
- 切换后 `Stat`、`ReadFile` 和历史接口可直接查选中版本。首次需要可写索引或描述符绑定的操作（包括 `Open`、`Readdir`、`Search`）会按变更记录重建当前索引，成本与涉及的路径、段和打开的描述符有关。连续回滚只为最后一次选择重建。已打开且被替换的文件转为独立的匿名对象，直到最后一个句柄关闭。

### 删除、清空或截断之后恢复

先保存工作区快照，保留返回的版本号。只要这个版本仍在保留范围内，普通 `Unlink`、`Ftruncate(fd, 0)`、`O_TRUNC` 和缩短文件都不会释放旧版本仍在引用的数据。GC 和整理只能回收没有保留引用的内容。用 `Dev::Rollback(volume, id)` 切回该版本，按原路径重新打开文件，再读取恢复后的完整内容。回滚作用于整个工作区。若还要返回修改后的视图，回滚前也要把该视图打成版本。

- 删除版本中路径不存在，清空版本中路径存在、长度为零。删除后以同名新建的文件有新的身份。
- 部分截断后重新扩展，新增范围读取为零。切回截断前的快照时，原后缀仍应逐字节可读。
- 已过期或被主动裁掉的版本无法用于回滚。粉碎和清除历史的接口与普通删除有不同语义。需要恢复的文件只能使用普通操作。
- 如果只想取回一个文件，使用 `Dev::ExportFileVersion` 导出到卷外，或 `Dev::CloneFile` 克隆到卷内新路径。两者都保持当前工作区选择不变。

[跨段回滚测试](../../benchmark/strata/restore.cc) 分别覆盖默认段边界、同名重建、缓存关闭时重启和多次版本切换。[中断测试](../../benchmark/strata/recovery.cc) 会在删除、清空和截断的卷写入与同步边界打断进程，再从保留版本恢复。

## 保留数量与回收

`Dev::SetRetention(volume, 64)` 立即将历史裁到最近 64 个并持久化此限制，当前工作区另计。显式调低上限会同步释放过期引用。新快照触发的自动淘汰先使旧 ID 失效，后续由 GC 释放引用。计数必须为正，默认保留 64 个版本。

每次截断立即改变可见长度。对未被版本保留的旧映射，回收标记随新文件头一起写入元数据事务。回收时再次检查旧修订已经不可达，在同一事务里移除链接、调整引用计数、更新空闲区间和标记。剩余链接就是下次继续处理的位置。重启后可以继续，旧版本引用的块仍会保留。清空、删除和回收都不提供粉碎保证。

### 存储校验

`Dev::VerifyStorage(volume)` 在卷锁内处理进程缓冲，按偏移检查内容区和空闲区的连续覆盖、双向索引、段到页的映射及普通页的解压、增量重放与校验和。历史版本持有的页也会检查。它绕过文件读缓存，额外空间以页为单位。此检查不强制同步 WAL，需要确认持久化时先检查 `Flush` 的结果。只建议在退出批次后空闲时运行。遇到加密内容会返回 `UNSUPPORTED`，不能据此断言密文已验证。该检查不重建数据，不会重算全部引用计数，也没有逐一鉴定命名空间历史。

### 后台维护

`Dev::TriggerMaintenance(volume)` 请求后台提交待写数据和名称变更，处理过期快照、截断留下的段、尾部搬移和元数据回收。请求可以合并。`Dev::WaitForMaintenance(volume, &more)` 等待进入函数前已发出的请求，返回最近一轮的状态，`more` 表示检查时能否继续处理。这个值会随并发写入改变。已有的 `TriggerGc` 和 `WaitForGc` 接口保留。单独确认持久化时调用 `Dev::Flush` 即可。

```cpp
using namespace XOS::Strata;

auto queued = Dev::TriggerMaintenance(volume);
if (queued != Dev::Status::SUCCESS) {
    return queued;
}

/*
 * Wait on a non-interactive thread while the volume is still alive.
 */
bool more = false;
auto result = Dev::WaitForMaintenance(volume, &more);
if (result != Dev::Status::SUCCESS) {
    return result;
}

/*
 * Schedule another pass at the next idle opportunity if more is true.
 */
return Dev::Status::SUCCESS;
```

- 打开时若发现有待处理的过期版本、退役段，或者 LOG 卷物理尾部超出已提交范围，启用自动 GC 时会提前安排一轮检查。关闭定时器后可手动触发。
- `gc_interval_ms_` 默认 60,000 毫秒，`writeback_interval_ms_` 默认 1,000 毫秒，设为零分别关闭相应定时器。两个都设为零时可由外部在空闲时触发。写回预算、批次和显式同步边界仍然有效。
- 一轮逻辑回收选择一个阶段推进。最多处理 64 条过期路径，或 8 个退役段及 64 组叶子，或在 256 次候选探查内搬移最多 16 个区间且通常不超过 1 MiB，允许单个超大页单独搬移。元数据整理默认预算 128 页。`reclaim_segments_` 设为零时新截断直接释放，旧标记仍可处理。原子提交、强制的元数据合并和宿主同步仍可能影响尾延迟。
- `Reclaim` 主动处理剩余截断标记并回收空闲元数据页。`Dev::Compact(volume, more)` 同步推进一片，`more` 为真时可在下一次空闲时继续。工作区无参 `Compact()` 在片间释放锁，调用方持续等待。整卷 `TriggerMaintenance()` 一并处理[跨工作区的物理空洞](WORKSPACES.md#如何逐步返还空间)。物理文件长度受存活数据和元数据的最末位置约束。`Space::payload_` 包含历史和等待回收的内容。

### 关机和安全退出

停止接收业务请求，结束活动的批次和编辑，卸载并等待挂载线程退出。允许阻塞时在工作线程调用 `Dev::Shutdown(volume)` 并检查返回值。应用需要异步处理系统退出事件时，使用以下接口。

| 接口 | 行为 |
| --- | --- |
| `Dev::RequestShutdown(volume)` | 等待已进入卷锁的操作后关闭请求入口，由写回线程完成最后的提交和同步。成功只表示请求已接受。活动挂载、批次或编辑可能返回 `BUSY`。 |
| `volume.GetExitState()` | 无需获取卷锁，返回 `RUNNING`、`CLOSING`、`FAILED` 或 `CLOSED`。 |
| `Dev::CanExit(volume)` | 只有已完成持久化、释放底层连接的 `CLOSED` 状态返回真。遇到失败时应检查错误，避免无限轮询。 |
| `Dev::WaitForShutdown(volume)` | 等待结果并在成功时回收工作线程。同步失败返回具体错误，修复可重试的空间问题后可再次调用 `Dev::Shutdown`。 |

退出不会强制清空全部 GC 队列。未完成的回收标记保留在卷中，重开后可继续。成功后原实例上的句柄失效，重新打开需要新建 `Volume`。销毁原实例前等待所有访问方退出。关闭同步的专用性能模式不支持安全退出。实现及测试见 [shutdown.cc](fs/shutdown.cc) 和 [grouped.cc](../../benchmark/strata/grouped.cc)。

## 缓存、同步与崩溃恢复

- [Options](fs/options.h) 的块、页、版本上限、压缩、读缓存、元数据回收和容量设置随卷保存。内容缓存默认 128 MiB，整卷超过 10 GiB 升到 256 MiB，超过 50 GiB 升到 512 MiB，`writeback_bytes_` 另有 128 MiB 的会话预算。两者按需使用，进程另有各后端的元数据缓存、索引和临时缓冲。
- 默认 `workspace_ = true`。写入成功表示已接受返回值指定的字节。同一卷的 `Read`、`Pread`、`ReadFile` 和 `SEEK_END` 可直接观察待写结果。稀疏写按页和输入顺序合并，重叠部分以后写为准。连续缩短只保留最后的长度，再扩展时新增部分全零。已保存的快照继续读取原内容。
- 创建、空文件删除和符合条件的重命名最多合并 `metadata_batch_size_` 次，默认 2,048。空文件的独立操作先验证路径和配额，后续访问相关名称时按顺序更新索引。其余可批处理的操作使用保存点。排队后执行期间若发生无法安全继续的存储错误，卷会停止接收请求，需要重新打开。值为 0 或 1 时逐次提交。仅创建空文件后关闭，目录项仍可能等待写回。`PendingBytes` 只统计数据和截断，不计名称操作。
- `writeback_files_` 每次打开时配置，默认 65,536，范围 1 至 65,536。大写入组可压缩同长度的小文件整页覆盖，详见[写回预算](OPTIONS.md)。写文件槽位按需增长，单页记录与两个写句柄直接保存在槽位里。跨页、零散写入或额外句柄按需分配辅助空间。槽位超过 64 个时通过路径哈希查找，命中后仍核对完整路径。不同普通文件的写入共享 `writeback_bytes_` 预算，沿用第一笔写入的定时截止时间。写回额度不足时，多文件缓冲会先按已覆盖的实际文件长度调低整文件缓存的计费，并整理对齐的重复小写入。排序过的记录、非对齐覆盖和无法确认可替换的内容继续走常规提交。合并提交时每个文件有独立修订号，整组共用一次事务。这个选项不改变磁盘格式。
- `writeback_slice_files_` 决定写回压力或定时器触发时一次优先处理的文件数，默认 4,096。先写最早一批，跨批覆盖会连同相关写入一起提交。定时器每批释放一次卷锁，剩余写入沿用原截止时间。设为 0 可关闭分批。显式同步和创建版本会处理全部待写数据。具体边界和兼容配置见 [写回参数](OPTIONS.md)。
- `spill_wal_bytes_` 控制 LOG 多文件缓冲达到文件数上限或字节上限后，允许合并同步的正文量。默认上限 256 MiB，取该值与四倍写回预算中的较小值，最大配置值 1 GiB。它不额外预留正文内存。设为零或小于一个写回预算时沿用每组有序提交。启用物理容量限制、逐笔 WAL 或关闭同步时不使用这条路径。等待同步时会占用更多卷空间，容量紧张时可设为零。调用 `Flush` 或 `Fsync` 会等待此前的组一起完成。
- 多个文件共享按路径、修订号和页号查找的缓存。重开后按需读取和校验。连续的 4 KiB 对齐小写入可按需建立偏移索引，跨边界或遇到非对齐覆盖时按顺序回放。新卷若以频繁重开后的小随机读为主，可以测试 `options.page_size_ = 4096`。小页增加了索引条数，长批次提交的代价可能更高。已有卷继续使用创建时的页大小。
- 多文件写回预算将满时，已缓存的完整文件按脏页范围和覆盖单元估算仍需写入的字节数。符合条件的稀疏写入会合并同一 4 KiB 单元的完整覆盖。部分重叠、非对齐写入和已排序的片段仍按原顺序回放。回收额度不延长首笔写入的等待期限。
- 下一笔写入放不下、需要新增超出数量上限的文件、切换同一路径的写句柄、同步写、部分元数据查询、截断和版本操作都可能提前提交。`Close` 只要求排出对应写句柄的缓冲，其他文件可继续暂存。如业务要求多个操作整体成功或整体撤销，使用显式 `Batch`。
- 新文件按整页连续追加、首段恰好用满写回预算且能装入内容缓存时，可以先把首段写入私有事务。下一段使用写回缓冲，两段一起提交，截止时间仍从第一笔开始计算。默认最多有 128 MiB 的已暂存首段和 128 MiB 的后续写入等待提交。`PendingBytes` 只计尚未交给事务的写回额度，不能用来判断持久化。两段在提交后可以继续服务读取，其他写事务可收回这部分空间。
- 在需要确认持久化的位置检查 `Dev::Flush(volume) == Dev::Status::SUCCESS`、`Volume::Flush() == 0` 或 `Volume::Fsync(fd) == 0`。普通写入、排队成功和析构都不能代替检查结果。`workspace_ = false` 或 `writeback_bytes_ = 0` 可关闭自动合并。`Batch` 和 `Edit` 仍提供显式事务。
- `Fsync` 和 `Shutdown` 可以使用本次调用中已经成功完成、覆盖最后一次主文件改动的完整同步。后续写入、截短或同步失败均使这次同步失效。独立的 `Fsync` 仍请求新的同步，LOG 的数据和根记录仍分两步持久化。
- SQLite 后端默认使用磁盘回滚日志、EXTRA 同步和完整主文件同步。内容先写入新位置，元数据提交后才允许重新分配退役空间和缩短容器。中断后用 `Attach` 打开原路径，保留主文件及其相邻的 `-journal` 供 SQLite 恢复。不要在卷打开或非正常退出之后只移动主文件。旧写入程序无法消费新增的段回收标记，降级前应先用本版本运行 `Reclaim` 并正常关闭。
- 断电可能丢失未提交的数据。默认策略依赖主机文件系统与设备正确执行同步和锁。可重试的数据写回遇到 `ENOSPC` 时保留缓冲，释放空间或调整 `SetCapacity` 后重试 `Flush`。若事务最终提交结果不确定，引擎会停止使用该连接，须重新创建实例并恢复。不能假定失败的提交一定未生效。
- 普通构建拒绝 `unsafe_no_sync_ = true`。专用压测构建同时开启 `--strata_unsafe_bench=y` 和 `strata_perf` 后才允许显式关闭同步，SQLite 此时使用内存日志。此模式下 `Flush` 仅完成逻辑提交，崩溃可能损坏整个卷，限用可丢弃的测试数据。

## 受保护文件

创建 `Volume` 时传入外部 [KeyStore](fs/key-store.h)，通过 `CreateProtected` 从首次写入启用逐文件独立密钥与 AES-256-GCM。受保护内容绕过明文去重、压缩和内容缓存。macOS 可用 `Platform::OpenKeyStore` 接入钥匙串，调用方须在卷关闭后释放提供者。

`Dev::ShredFile` 和 `Dev::ShredDirectory` 会检查保留历史、打开句柄和活动别名。普通明文或混合目录返回 `UNSUPPORTED`，有冲突返回 `BUSY`。先在同一事务中清除历史引用和登记待撤销密钥，再通过外部密钥库逐一销毁。出现 `REVOCATION_PENDING` 或断电后，应使用原密钥库和原路径调用 `Dev::ResumeShred`。重新使用同名路径不会删除新文件。

密码学粉碎的效果取决于密钥是否真正销毁。它无法清除卷外明文、导出副本、密钥备份和所有介质残留，也不承诺抹去文件名。普通文件的 `Purge` 只清除逻辑引用。

## 存储和恢复

- SQLite 后端的主文件标识为 `STRATA02`。旧 `STRATA01` 卷会被拒绝，尚无自动迁移。早期 `STRATA02` 的单路径记录作为只读历史保留。打开旧卷可能更新配置记录，旧写入器无法识别扩展字段，升级前请备份干净关闭的主文件。当前引擎没有 RocksDB 依赖，不创建、不读取也不删除旧 `.nodes` 目录。
- M4 的两个根槽各自记录元数据区位置，元数据区按需增长。旧 M3 和 SQLite 沿用固定条带布局。元数据和内容分别自动增长，允许稀疏间隙。SQLite 回滚日志可能暂时出现在卷旁。正常关闭后可单独复制主文件。异常中断后应保留日志直至恢复，受保护文件还需要独立密钥。
- 可选 SQLite [数据库层](fs/database/) 用 [sqlite3-dev.c](fs/database/sqlite/sqlite3-dev.c) 和 [sqlite3-dev.h](fs/database/sqlite/sqlite3-dev.h) 包装 SQLite 3.55.0 内部 B-tree 和 Pager 函数。上游合并源码未改动。路径关系、历史、引用和分配索引通过二进制键读写，不拼接 SQL，也不使用虚表。私有接口没有 ABI 稳定承诺，升级须复核并重跑差分测试。卷不能用通用 SQLite 工具直接打开。
- 默认逻辑段 16 MiB，页 64 KiB，每 16 页组成一个叶节点。每个段的长度是页大小的整数倍。版本不变时复用私有映射，跨版本共享未变节点。新 M4 卷默认使用 Zstandard 级别 3，旧 M3 和 SQLite 使用 DEFLATE。整页去重和 M4 的偏移片段复用都会核对实际字节。已有普通页上不超过页长 1/8 的局部修改可只追加变更字节。增量最多 8 层，超过时合成整页。读取时校验各层，父页由引用计数保护。
- 普通文件超过可用正文缓存时，描述符读取可在首次整页校验后保留每 4 KiB 的哈希中间值。再次小范围读取只需验证覆盖请求的片段。顺序读取会尝试预读同一叶节点内四个物理连续的基础页，全部校验并按顺序重放增量后才能返回。索引和预读窗口共用正文缓存，合计最多占用 1 MiB。只保留当前文件修订的信息，物理偏移还受写事务代次约束。关闭卷后丢弃全部记录，不改变磁盘格式。历史读取、加密页和完整性检查继续走原来的校验流程。
- 原长度恰好按页对齐、仅截去普通文件末页内最多 4 KiB 且不超过页长 1/8 时，可复用已有增量链将尾部覆盖为零。扩展后可见区域保持为零，回滚到先前快照仍可读取原内容。基础页在增量引用期间不会释放。其他截断按有效前缀存储并解除后续整页的引用。
- 热文件的 `Edit` 原地修改私有缓存，按页记录脏区。冷文件和大文件使用 `edit_bytes_` 限制暂存的输入与记录，默认 8 MiB。达到限制、读取或结束时按页号和到达顺序合并。预算不足一页及一条记录时使用单页工作区。相邻内容分配可合并成最多 `flush_bytes_` 的写入，默认 1 MiB。底层按平台限制和条带边界分拆。所有内容写入在元数据发布之前完成。
- 段和页的尾部按实际有效字节分配，连续的零后缀可以省略。不同文件可以紧邻存放，跨条带不会丢弃尾部空间。分配器按所需长度寻找最小合适空洞，剩余部分继续可用。最后一个引用释放后才合并相邻空洞并收回内容尾部。`Usage` 的 `content_end_`、`holes_`、`largest_hole_` 和 `fragments_` 分别给出内容流长度、空洞总字节、最大空洞和空洞数。它们不含元数据、宿主文件系统的分配粒度。
- 默认单文件上限 16 TiB，活动文件逻辑容量 1 PiB，活动普通文件上限 1,000 万。历史版本另占存储空间。内容流使用 64 位偏移，设计寻址上限 2 PiB，元数据流寻址上限 32 TiB。宿主文件大小限制、SQLite 页数和元数据密度会先限制可用容量。测试覆盖了 1 PiB 稀疏偏移，尚未写满 PB 级真实数据。
- 删除后，仍被历史版本引用的内容继续保留。最后一个引用消失后，空闲区间合并并优先复用。`Usage` 统计空间，`Reclaim` 释放尾部空间，`Compact` 搬移有效内容并整理索引。`SetCapacity` 设置本次打开的物理长度上限，零表示取消限制。空间不足时检查 `ENOSPC`。
- `Search` 按文件名子串检索，使用 UTF-8 字节三元组索引并对 ASCII 字母折叠大小写。短于三个字节的搜索按目录范围扫描。

## 构建和平台

根目录 [xmake.config.lua](../../xmake.config.lua) 和 [模块开关](xmake.config.lua) 控制功能。默认构建 LOG，SQLite 后端需要显式启用。其他功能可在命令行使用 `--strata_search=n` 等覆盖。编译加密和挂载功能还需相应 SDK。主项目启用 Common mimalloc 时，Strata 会复用该分配器。

只使用文件、版本和分支接口时，包含 [fs/dev-cxx.h](fs/dev-cxx.h) 即可。宿主挂载单独包含 [platform/mount.h](platform/mount.h)。旧的 `Volume::Mount`、`Volume::Unmount` 和 `Dev::Workspace` 上的同名入口已移除。调用方用一个 [Platform::MountSession](platform/README.md) 绑定卷和目标，两个线程共用这个对象。关闭 `--strata_mount=n` 后仍可调用接口，返回 `Dev::Status::UNSUPPORTED`。

[平台能力和迁移示例](platform/README.md) 说明了目录、盘符、驱动、卸载顺序和运行时限制。[写回测试](../../benchmark/strata/WRITERS.md) 分开记录前台返回和最终同步耗时。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release -- sh -ec 'xmake build && xmake test -v'
```
