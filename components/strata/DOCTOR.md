# Doctor 离线检查与恢复

[开发接口](fs/dev.doctor.h)与[任务实现](fs/dev.doctor.cc)使用 `XOS::Strata::Dev::Doctor`。包含 `dev-cxx.h` 也可直接使用。适用于 LOG 单工作区和多工作区卷。请先卸载并关闭同一文件的所有会话。检查期间沿用引擎的独占锁，主机文件需要读写权限。检查模式不会修改文件内容和长度。

## 选择操作

| 目的 | 提交调用 | 对源卷的影响 |
| --- | --- | --- |
| 单工作区检查 | `job.Start(path, callback, context)` | 默认 `CHECK`，在内存中恢复可验证的视图 |
| 整卷检查 | `job.StartVolume(path, callback, context)` | 检查外层目录，再逐个检查工作区 |
| 确认修复 | 给上面任一调用传入第四个参数 `DoctorMode::RECOVER` | 核验通过后才修复冗余根描述符，并封存通过校验的 WAL 连续前缀 |
| 导出当前文件 | `job.RecoverFile(path, "/docs/a", 0, output, callback, context)` | 导出当前视图，保留检出或回滚选择 |
| 导出历史文件 | `job.RecoverFile(path, "/docs/a", version, output, callback, context, "work")` | 按当时的路径和快照号读取工作区 `work`。独立卷省略最后一个参数 |

`path` 和 `output` 是宿主路径，`"/docs/a"` 是卷内绝对路径。可先用 `Workspace::GetVersions`、`Workspace::GetFileHistory` 或 `Workspace::GetPathHistory` 取得快照号和历史名称。同一路径删除重建后，指定快照和路径会选中当时的文件。分支与文件历史保持不变。

## 异步接入

```cpp
#include <components/strata/fs/dev.doctor.h>

#include <atomic>
#include <cstdio>

using namespace XOS::Strata::Dev;

/**
 * @brief Receive serialized notifications on the private worker.
 * @param report Borrowed event with phase and cumulative counters.
 * @param context Atomic cancellation flag owned by the submitting thread.
 * @return False to request cancellation.
 */
bool OnDoctor(const DoctorReport& report, void* context) {
    const auto& stop = *static_cast<const std::atomic<bool>*>(context);
    switch (report.event_) {
    case DoctorEvent::STARTED:
        std::puts("Doctor started");
        break;
    case DoctorEvent::PROGRESS:
        std::printf("%s  %lld / %lld bytes  %llu records\n",
                    report.workspace_.c_str(),
                    static_cast<long long>(report.completed_bytes_),
                    static_cast<long long>(report.total_bytes_),
                    static_cast<unsigned long long>(report.records_));
        break;
    case DoctorEvent::FINISHED:
        std::printf("Doctor finished  errno=%d\n", report.error_);
        break;
    }
    return !stop.load(std::memory_order_acquire);
}

/**
 * @brief Start a directory check and collect its result on a non-UI thread.
 * @param path Closed multi-workspace LOG file.
 * @param stop Flag that can be set from another thread.
 * @param result Receives the terminal report for an accepted job.
 * @return Submission error or final job status.
 */
Status CheckVolume(const std::filesystem::path& path, std::atomic<bool>& stop,
                   DoctorReport& result) {
    Doctor job;
    const auto status = job.StartVolume(path, OnDoctor, &stop);
    if (status != Status::SUCCESS) {
        return status;
    }
    return job.Wait(&result);
}
```

- 提交返回 `SUCCESS` 表示任务已接受。每次接受后，有订阅者时依次收到一次 `STARTED`、零到多次 `PROGRESS`、一次 `FINISHED`。提交失败没有回调。文件打不开、损坏、取消等执行结果见 `FINISHED` 的 `status_`、`error_` 或 `Wait`。
- 回调在同一工作线程串行执行，可能早于提交函数返回。上下文要活到 `Wait` 返回。回调内请尽快返回，更新界面时复制需要的字段并转发至界面线程。不要在回调中销毁任务或抛异常。回调内等待自身会得到 `BUSY`。
- 可从任意线程调用 `job.Cancel()`，也可从开始或进度回调返回 `false`。取消请求立即返回，工作线程在安全边界停止。已进入的系统调用、同步屏障和用户回调需要先返回。完成发布后才收到的请求可能赶不上这次任务。
- `IsRunning()` 包括结束回调的执行时间。`Wait(&result)` 等待所有回调返回。重用同一对象前先收取所需结果。任务仍在执行时重复提交会返回 `BUSY`。析构会请求取消并等待工作线程退出。

## 阅读报告

| 阶段 | 校验内容 | 关键字段 |
| --- | --- | --- |
| `OPEN` | 宿主文件锁、两代根描述符、不可变元数据页、日志帧和 WAL 关联内容 | `pages_`、`damaged_roots_`、`wal_transactions_` |
| `METADATA` | 目录、子项、配额、文件身份、历史修订、快照、分支头和父提交 | `workspace_`、`files_`、`revisions_`、`snapshots_` |
| `CONTENT` | 遍历物理区间，核对偏移和长度、解压、校验指纹，重建增量链和共享片段 | `payloads_`、`verified_bytes_`、`payload_`、`offset_` |
| `GARBAGE` | 外层块归属、空闲记录、待回收修订，按物理边重新计算段、叶节点及数据块的引用数 | `free_blocks_`、`holes_`、`reusable_bytes_`、`discards_` |
| `REPAIR` | 当前存储层通过检查，允许在提交前最后一次取消 | `repaired_roots_` |
| `EXPORT` | 只读取所选文件所需的元数据与内容，将确认完整的文件发布到新路径 | `completed_bytes_`、`total_bytes_` |

`workspace_` 为空时表示独立卷或外层目录。`workspaces_` 是已完成的工作区数。`files_` 对应物化的名字索引，检出历史版本时这个索引可能尚未重建。`records_` 包括复检和重复扫描。进度在阶段切换时通知，阶段内一般每 256 个检查点或 1 MiB 通知。字节进度只针对当前内容区或导出文件，阶段切换会重置，记录扫描时没有全卷百分比。

`verified_bytes_` 累计校验通过的普通数据块的存储字节，不重复计算共享引用。`reusable_bytes_` 只计工作区内部空闲区间，不包含外层空闲块。`discards_` 是等待回收的修订数。空闲空间和待处理记录在结构正确时属于正常状态。Doctor 不删除它们，需要回收时重新打开卷使用 `TriggerMaintenance` 与 `WaitForMaintenance`。

Doctor 将可读快照和用于追溯合并的父链接分别检查。分支上的过期版本可以仅保留父链接，不计入 `snapshots_`。它检查父记录长度、版本号范围、逆序链接和重复父节点，并要求已记录区间内被引用的版本存在相应的父记录。旧格式或分支建立前已清理的前缀可能没有父记录，无法仅凭当前图推断此前丢失的链接。发现无效关系时返回元数据错误。恢复模式不会猜测或改写父版本。

外层物理块每次用至多 8 MiB 的位图核对。引用计数分批核对，每批最多 524,288 个对象，大卷会重复扫描相关边。元数据页缓存、文件解码缓冲和工作区目录另计。整卷检查遇到第一处错误即停止，部分报告不能说明后续数据健康。

## 恢复边界

检查分支工作区时，Doctor 会交叉核对分支头、普通提交和发布节点、发布来源与反向索引、可达的最新发布层以及分支首次发布的编号。已经过期的提交允许只保留父链接。发布节点共享来源树，不另算一个快照。发现关系矛盾时，检查和恢复都返回错误，避免自行选取分支头。

- `CHECK` 不执行升级、重建索引、清理、缩容或日志封存。单个根副本失效但另一份可信时，完整检查返回 `NEEDS_REPAIR`。存在可回放的 WAL 事务本身不代表损坏。
- `RECOVER` 先检查外层目录和物理归属，再逐个检查并提交工作区。独立卷只有一个提交单元。已经完成的单元不会因后续失败或取消而撤销。遇到不确定的提交错误，保留原卷、重新检查。建议在故障副本上先验证恢复结果。
- 恢复文件独立运行，跳过无关内容和无关元数据页的全面扫描。遇到不可信的必需记录或坏块即停。缺失可信副本时不会用零填充损坏数据、切换到别的快照或猜测文件内容。正常稀疏区间按文件语义读零。历史已清理或路径不存在会返回 `NOT_FOUND`。
- 导出分段写入目标目录的 `.strata-doctor-*.part`，同步文件后通过硬链接发布，要求目标文件系统支持硬链接。目标已存在返回 `ALREADY_EXISTS`。正常取消或失败时尝试清理临时文件。强杀或宿主清理失败可能留下临时文件，其中可能含明文。文件同步不包含目标目录项的断电持久性承诺。
- 本接口不接入外部密钥库，遇到受保护内容会返回 `UNSUPPORTED`，不报告完整通过。SQLite 卷和关闭 LOG 后端的构建也不支持 Doctor。常规引擎不会自动启动全盘扫描。

可执行示例与故障注入见 [doctor.cc](../../benchmark/strata/doctor.cc)，实测结果见 [Doctor 与 Compact 回归](../../benchmark/strata/results/20261216-doctor/README.md)。在仓库根目录用 `python3 benchmark/run-clean.py --strata_only=y -m release -- sh -ec 'xmake test -j 6'` 运行默认回归。
