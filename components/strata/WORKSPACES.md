# 单文件多工作区

一个 `Dev::WorkspaceVolume` 独占一个物理文件。里面的每个 `Dev::Workspace` 都有自己的根目录、文件句柄、快照、保留上限、分支、合并和冲突处理。两个工作区的路径和版本号可以完全一样，内容和历史分别寻址。工作区之间没有硬链接、跨区合并或跨区原子改名。

## 创建和使用

使用 C++20，链接 `strata`，包含 [dev-cxx.h](fs/dev-cxx.h)。以下示例在一个新卷创建工作区，并检查异步任务和关卷结果。

```cpp
#include <components/strata/fs/dev-cxx.h>

using namespace XOS::Strata;

/**
 * @brief Initialize an empty multi-workspace file and publish the first revision.
 * @param path Fresh physical volume path.
 * @return First operation that failed, or the checked shutdown result.
 */
Dev::Status Initialize(const std::filesystem::path& path) {
    Dev::WorkspaceVolume volume;
    Dev::Workspace docs;
    auto status = volume.Open(path);
    if (status == Dev::Status::SUCCESS) {
        status = volume.CreateWorkspace("docs", docs);
    }
    if (status == Dev::Status::SUCCESS) {
        status = volume.CreateWorkspace("media");
    }
    if (status == Dev::Status::SUCCESS) {
        status = docs.WriteFile("/hello.txt", "hello");
    }
    std::int64_t version = 0;
    if (status == Dev::Status::SUCCESS) {
        status = docs.CreateVersion(version, "initial");
    }
    if (status == Dev::Status::SUCCESS) {
        status = volume.TriggerMaintenance();
    }
    if (status == Dev::Status::SUCCESS) {
        status = volume.WaitForMaintenance();
    }
    if (status == Dev::Status::SUCCESS) {
        status = docs.Shutdown();
    }
    return status == Dev::Status::SUCCESS ? volume.Shutdown() : status;
}
```

再次使用时创建新的 `Workspace`，调用 `volume.OpenWorkspace("docs", docs)`。同时打开 `media` 时使用另一个对象。工作区内部沿用 [历史与配置](OPTIONS.md) 和 [分支、合并与冲突](BRANCHES.md)。函数式入口在 [dev.h](fs/dev.h)，工作区的底层 `Volume&` 也可直接传给 POSIX 适配层。

| 接口 | 约定 |
| --- | --- |
| `Open(path, cache, pages, interval)` | 新建或重开多工作区 LOG 文件。后三个参数可省略，`interval` 是物理整理周期，单位毫秒。普通单工作区文件继续用原入口，互不自动转换 |
| `ListWorkspaces(names)` | 返回当前目录，区分大小写，按名字节排序。名字为 1 到 255 字节，禁止路径分隔符、空字符、单点和双点 |
| `CreateWorkspace(name, options)` | 持久化新工作区后关闭，可改用带输出对象的重载保持打开 |
| `OpenWorkspace(name, output, options)` | 不会创建缺失工作区。重复独立打开同一工作区返回 `BUSY`。一个打开的对象可以供多个线程调用 |
| `RenameWorkspace(from, to)` | 不覆盖现有名称。工作区编号保持不变，已打开句柄继续指向原对象 |
| `DeleteWorkspace(name)` | 只删除已关闭的工作区，永久移除名字及其全部版本。重建同名工作区获得新编号，普通删除不承诺物理擦除 |
| `TriggerMaintenance()`、`TriggerGc()` | 同时请求已打开工作区的逻辑维护和物理卷的区段整理，返回提交状态。兼容入口 `TriggerGc()` 的语义相同 |
| `WaitForMaintenance(&more)` | 等待已请求的卷和工作区维护，返回执行状态。`more` 表示检查时可能还有工作，可省略。并发关闭时可能返回 `BUSY`。`WaitForGc()` 保留无输出参数的形式 |
| `Compact(more)` | 调用线程同步执行一片物理整理，可在工作区仍打开时使用。版本和工作区内容保持不变 |
| `CacheBudget()`、`workspace.GetCacheBudget(bytes)` | 查询整卷和单个工作区当前的内容缓存上限 |
| `CacheReserved()`、`MetadataCacheReserved()` | 分别查看卷内当前已授予的内容额度和已分配的元数据页缓存字节 |
| `Shutdown()` | 存在打开的工作区或整卷挂载时返回 `BUSY`。先停止挂载，关闭工作区，再关闭目录 |

## 共用缓存和后台服务

- 内容缓存按整卷已提交长度分档，按需申请。至 10 GiB 为 128 MiB，超过 10 GiB 至 50 GiB 为 256 MiB，超过 50 GiB 为 512 MiB。所有工作区共用这一个额度。详见[内容缓存策略](OPTIONS.md#内容缓存随卷大小调整)。完整文件和已校验页在工作区内按路径、版本索引。工作区内的 `cache_bytes_` 另设单区上限。竞争时后台优先释放超过均分额度的干净内容，未提交的写入不能被驱逐。
- 目录与每个 LOG 元数据库共用 B+ 树页额度，默认 94 MiB，按 1 MiB 申请。一个工作区没有可用页额度时继续校验并按需读取。页缓存用完仍能读写。两个预算都可在打开物理卷时改为 0。
- 两个预算都不等于进程 RSS 上限。各工作区的事务内存、待写缓冲、编解码暂存、文件句柄、索引对象及调用者持有的数据单独计费。大批量打开时需要测量进程峰值。
- 按需启动一个卷级线程，统一处理定时写回、日志提交、到期历史、碎片回收和关闭请求。轮询时跳过被前台占用的工作区。回收边界以各自版本图为准，已关闭的工作区在下次打开时检查遗留任务。在没有打开的工作区时也可以移动已提交的物理区段。
- 物理目录不参与快照。任何工作区的回滚都不会重新创建已删除工作区，也不会改变其他工作区的文件或分支。应用需要跨区同步业务状态时应自行协调，两个工作区各自提交不构成原子事务。

## 如何逐步返还空间

删除文件后，快照或分支仍可引用旧内容。等最后一个引用过期，工作区先回收页和逻辑段。若删除的是整个工作区，已释放的物理区段可直接复用。中间有空洞时，外层整理会把较高位置的有效区段复制到较低的空槽，发布映射并确认同步，再截掉已无引用的尾部。旧映射在发布完成前一直有效。中断后重开使用已提交的映射和空闲表，扫描位置允许从头开始。

- 开发者通常调用一次 `volume.TriggerMaintenance()`，在工作线程检查 `volume.WaitForMaintenance(&more)`。若 `more` 为真，下次空闲时再提交。触发成功只确认请求已排队。待处理请求合并，已开始的一轮允许为新写入预留下一轮。定时任务、手工请求和同步整理共用同一份状态，同一对象上的搬移不会并行重复执行。
- 单独控制外层时使用 `volume.Compact(more)`，每次最多探查 256 个映射，最多移动 1 个 1 MiB 区段，最多移除 128 条连续尾部空闲记录。遇到正在使用原位置的读者或未提交的写入时会让出本轮，`more` 可能仍为真。避免在 UI 线程循环等待。
- `workspace.Compact(more)` 只整理该工作区，每片释放锁后返回。无参 `workspace.Compact()` 循环执行到完成，仍会阻塞调用方。显式逻辑整理也会逐批释放已退役的分支名，普通自动回收保留分支名。
- 物理整理周期默认 60,000 毫秒。若还有后续工作，定时器按配置周期和 25 毫秒中的较小值安排重试，实际完成时间受锁和 I/O 影响。仅手动整理时把 `Open` 的第四个参数和各工作区的 `Options::gc_interval_ms_` 都设为 0。定时写回由 `writeback_interval_ms_` 单独控制。
- 小型 LOG 元数据树有时会落到旧日志之后，导致没有数据空洞却无法缩尾。若新树能放进已经释放的日志前缀且不超过预算，下一片会把它移回前方并再次提交。已有前缀不足或树过大时保留现有位置。
- 每片限制的是工作量。单次同步、不可拆分的事务或必要的元数据合并仍可能阻塞，不能据此推导出锁的最长占用时间。`more == false` 也不承诺所有空间均已返还，历史引用、元数据和最后一个有效区段仍然占用空间。

## 格式和持久化

新目录格式为 `STRAWS03`。每个工作区使用独立的 LOG 引擎，外层将逻辑宿主文件按 1 MiB 区段映射到物理文件，与内部默认 16 MiB 逻辑块及 64 KiB 写时复制页分开。外层目录按 96 KiB 合并短期日志，子工作区的元数据合并阈值默认 4 MiB。持续写入超过 4 MiB 时可以提前申请最多 16 MiB 的流缓冲，受共享缓存、分块和写回预算限制。

`STRAWS03` 在同一事务中记录外层内容实际结束位置、区段归属及工作区逻辑长度。最后的物理映射按写入位置增长。跨过未写过的区域时，旧文件中可能残留的字节先清零，物理文件末尾之后的间隙读回零。恢复时检查物理文件长度是否足以容纳已发布的元数据与内容，再去掉未发布的尾部。已释放的内部区段仍可复用。

原来的 `STRAWS02` 仍按整段记录外层长度。旧实验格式 `STRAWS01` 保留分开提交的读写路径。重开旧卷不自动升级，旧程序无法读取 `STRAWS03`。普通单工作区的格式和入口保持兼容。多工作区要求编入 LOG 后端，不接受关闭同步的危险测试选项，子流不启用宿主内存映射。

`STRAWS02` 和 `STRAWS03` 把工作区双根槽、区段映射和逻辑长度放在一个外层事务里。第一次物理同步覆盖内容、映射和待发布根记录，第二次同步确认外层根。并发发布允许短时间合并等待，每个提交者检查自己的发布代数。单工作区独占时不等待其他提交者。缩容先确认目录，再截断已无引用的物理尾部，文件内部的空洞可复用，也可通过后续分片整理消除。重用旧区段前会清除残留字节。

普通写入成功后允许丢失尚未同步的修改。需要保存确认时检查 `Flush()`、`Fsync()` 或受检关闭的结果。发生存储错误时先检查返回状态，必要时重新打开并校验。强杀、半写测试不覆盖控制器谎报同步成功或所有物理断电情形。

挂载方式见[平台接口](platform/README.md)。[工作区实测](../../benchmark/strata/WORKSPACES.md)列出独立卷及共享卷的性能与故障记录。
