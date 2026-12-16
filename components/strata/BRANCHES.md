# 全卷版本与分支

应用通过 [Workspace](fs/dev-cxx.h) 管理工作区。每个版本保存整棵目录树的可读视图。分支名引用一个保留版本，检出后新版本会推进当前分支。同一物理卷可同时打开多个工作区。每个工作区独立保存分支、版本号和保留策略，可以按版本号直接读取历史。

## 最小流程

下例在已经打开、没有未提交修改的工作区执行。初始主分支应有一个版本，`draft` 尚未使用。

```cpp
#include <components/strata/fs/dev-cxx.h>

/**
 * @brief Edit a draft and publish only when both heads still match.
 * @param work Open, clean workspace.
 * @return First failed operation or the result of the final durability barrier.
 */
XOS::Strata::Dev::Status PublishDraft(XOS::Strata::Dev::Workspace& work) {
    using namespace XOS::Strata;
    using Dev::Status;

    Branch main;
    auto status = work.GetBranch("main", main);
    if (status != Status::SUCCESS) {
        return status;
    }
    status = work.ForkBranch("draft", "main", main.node_);
    if (status != Status::SUCCESS) {
        return status;
    }
    status = work.CheckoutBranch("draft");
    if (status != Status::SUCCESS) {
        return status;
    }
    status = work.WriteFile("/notes.txt", "Draft for review\n");
    if (status != Status::SUCCESS) {
        return status;
    }
    std::int64_t revision = 0;
    status = work.CreateVersion(revision, "draft", "Update notes");
    if (status != Status::SUCCESS) {
        return status;
    }
    BranchResult result;
    status = work.PublishBranch(
        "draft", result, {.expected_node_ = main.node_, .expected_source_node_ = revision});
    if (status != Status::SUCCESS) {
        return status;
    }
    status = work.CheckoutBranch("main");
    return status == Status::SUCCESS ? work.Flush() : status;
}
```

每次操作都有独立返回值。上例中途退出时，之前成功的操作可能已生效，应用应重新查询分支头再重试。普通写入的成功只保证当前工作区可见。需要确认持久化时检查 `Flush()`、`File::Sync()` 或 `Shutdown()`，见[默认配置](OPTIONS.md)。

## 操作与边界

| 操作 | 语义 |
| --- | --- |
| `CreateVersion(id, label, message)` | 版本号在工作区内单调增长，允许不连续。标签至多 255 字节，说明至多 4,096 字节。无改动返回 `NO_CHANGES` |
| `GetVersions`、`GetFileHistory`、`At(id)` | 枚举保留版本、按文件身份查历史，或在版本内按当时路径读取、列目录和导出。单文件历史读取不会改变工作区 |
| `ListBranches`、`GetBranch` | [查询条件](fs/branch-query.h)支持包含前缀、排除前缀、上页最后名称和 1 至 1,000 条上限。翻页期间没有固定快照 |
| `ForkBranch(name, from, at)` | 默认从 main 的当前头创建。非零 at 必须是来源中仍保留的祖先或当前头。第一次分支化会建立显式 main 引用 |
| `CheckoutBranch(name)` | 切换工作区。切换前关闭文件句柄，提交或显式放弃本地改动。检出后首次写入可能需要恢复写索引 |
| `MergeBranch(destination, source, result, options)` | 计算共同祖先，按路径做三方合并。可用 `into_` 指定新分支。普通合并不能直接改写 main，使用发布接口更新 main |
| `PublishBranch(source, result, options)` | 推进 main。指定 `at_` 可选来源祖先。主线分叉后，即使预期头匹配也要显式允许覆盖。已发布的同一提交可安全重试 |
| `RemoveBranch(name, expected)` | 拒绝删除 main 或活动分支。删除后名字被保留到成功执行 `Compact()`。删除引用不会立即清除历史内容 |
| `Rollback(id)` | 整个工作区切换到保留版本。回到分支头以外的历史时可能处于分离状态。继续开发前可从对应祖先创建新分支并检出 |
| `SetRetention(n)` | 当前工作区统一限制，默认 64。缩小时先删最早可过期版本。增加上限不会复活已删除的版本。保护当前基线、最新版本、分支头及必要的合并基线。无法满足时返回 `BUSY`，保留原状态 |

## 发布和重试

`Branch.head_` 表示文件版本。读取内容和回滚时使用这个编号。一次有变化的发布把旧主线和来源提交记录成两个父节点，复用来源的文件内容。发布节点本身不出现在 `GetVersions()` 中，也不占用保留数量。`Branch.node_` 用于辨认祖先关系和核对并发更新，不能把发布节点直接传给 `At()`。`generation_` 在分支首次实际发布时分配，名字删除并重用后不会继承原来的发布记录。

- 从主线新建且没有提交的分支直接发布会返回 `NOT_FOUND`。可以用 `at_` 指定仍可见且属于来源历史的文件版本，用 `expected_source_` 核对当前来源头。
- 如果主线前进过，单独指定匹配的 `expected_` 不能覆盖已分叉的主线。先合并主线，或由调用方显式选择 `force_ = true`。强制覆盖仍会拒绝过期的 `expected_`。同一分支可以继续发布包含自己上次发布内容的后继提交。
- 已经发布过的提交允许重复请求，即使主线后来又前进了，也不会倒退。返回的 `unchanged_` 为真，`head_` 表示当前主线文件版本。与 LayerFS 的原始发布编号对应的字段是 `publication_`。
- 对新提交先核对覆盖权限。允许发布时，如果路径、文件类型和内容均无变化，就保持原主线，返回 `unchanged_`。检查沿变更索引进行，遇到第一处差异就停止。全部改回原样时可能需要检查整个区间。

首次产生新发布层时，工作区将格式标记从 1 升为 2。两个父链接、发布索引、分支头和格式标记在同一事务内更新。升级前应保留原卷副本，旧程序无法打开已升级的工作区。新程序可以读取旧卷，但无法补出旧程序已覆盖且没有记录的发布关系。需要在重启后保留已确认结果时，等待 `Flush()` 成功。

## 用发布编号保护并发更新

同一个提交可以先后由不同分支发布。主线可能从文件版本 A 变到 B，再从另一条分支变回 A。两次 A 的文件字节和 `head_` 完全一样，但 `node_` 不同。按工作区保存这些编号，不能跨工作区复用。

| 需要做的事 | 使用的字段或调用 |
| --- | --- |
| 查看当前文件或回滚 | `work.At(branch.head_)`、`work.Rollback(branch.head_)` |
| 从主线的一次特定发布拉分支 | `work.ForkBranch("review", "main", saved.node_)`，发布仍须在来源历史内，且对应文件版本仍需可读 |
| 为合并或发布同时锁定两边看到的状态 | 取两次 `GetBranch` 结果，调用 `auto options = BranchOptions::AtHeads(target, source)`。发布时 `target` 必须是主线。核对和提交在同一把工作区锁内完成 |
| 手动设置严格条件 | `expected_node_` 指定目标节点，`expected_source_node_` 指定来源的当前节点。零表示不加该条件 |
| 沿用文件版本条件 | `expected_` 和 `expected_source_` 接受可读版本号或节点号。只传文件版本号不能识别 A → B → A，建议并发写入时使用严格条件 |
| 查询合并选中的祖先 | `result.base_node_` 是图节点，`result.base_` 可以传给 `At()`。不同节点可能引用同一文件版本 |
| 核实发布回执 | `result.publication_` 为本次对应的发布节点。重试旧请求时返回原始发布节点，`result.node_` 和 `result.head_` 仍反映当前主线。授权通过后遇到相同内容时返回当前节点，没有新建发布层 |

严格条件在新提交上始终有效，包括 `force_ = true`。若同一分支的同一提交早已发布，则先核对来源条件，再返回原回执，即使目标已经前进也不会重新覆盖。通过 `at_` 发布较早提交时，`source_` 表示选中的文件版本，`source_node_` 表示检查时来源分支的当前节点。发布层本身不能作为 `PublishBranch` 的 `at_` 参数。

合并同一分支名或把 `into_` 指定成 `main` 会返回 `INVALID_ARGUMENT`。当目标已包含来源时，直接合并返回 `unchanged_`。如果还指定了新分支名，引擎将创建新引用，返回 `fast_forward_`，保持原目标不变。

[对照和并发测试](../../benchmark/strata/results/20261216-references/README.md)记录了同一提交反复发布、过期条件、重开和版本收缩时的行为。现有卷无需再次转换格式。新增公开字段改变了 C++ 结构体大小，应用和库要一起重新编译。

## 交叉合并时怎样选基线

两条分支可能各自合并了对方的旧版本，再各自修改。这时双方可能有多个共同祖先。Strata 沿两个父节点查找，剔除已被其他共同祖先包含的候选。剩余候选依次比较最新可达发布层、从该层起算的第一父链深度、当前存储内的节点编号。前两项取大，最后一项取小。选定发布层时读取它对应的文件版本。反向合并使用相同的基线，双方在目录重建等操作中的角色仍会互换。

[LayerFS 的祖先排序](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/engine/crates/layerfs-persistence/src/history/lineage/ancestry.rs)和[发布规则](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/engine/crates/layerfs-store-service/src/history/branch.rs)是本实现的对照。两边的节点编号不同，前两项完全相同时仍可能选到不同文件内容。详见[跨发布层实测](../../benchmark/strata/results/20261216-publication/README.md)和[等深样本](../../benchmark/strata/results/20261216-lineage/README.md)。

缩短保留期会隐藏过期版本。已分支工作区保留计算祖先关系所需的父链接。通过 `At(id)` 读取过期版本仍返回 `NOT_FOUND`。若最佳基线已不可读，普通合并会返回冲突并保留原目标。每个启用缓存的工作区最多记住 64 对已验证的祖先关系，每次命中仍核查版本可见性，事务撤销或重开后重新计算。

## 冲突处理

默认行为以 [LayerFS 合并策略](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/docs/architecture/core/compare-and-merge/merge.md) 为对照。[同操作差分报告](../../benchmark/strata/results/20261216-merge/README.md)记录了基线、左右分支、合并结果、冲突路径及恢复验证。样本相同不代表任意输入都完全等价。

- 仅一侧改动时采用该侧。两边内容完全相同可直接接受。改名后分别编辑同一文件时，用共同祖先的原路径和两边的实际路径读取内容，再做三方合并。
- 新建目录记录创建时的编号，移动、检出和更新子项保留该编号。另一边在原目录下增删或修改子项时，这些改动会随目录进入新位置。移动后在原路径新建目录时，两棵目录独立处理。旧卷中没有编号的目录沿用按路径判断的方式。复杂嵌套移位和跨组规则仍有边界，不能据此推断任意改名都能自动合并。
- 删除后新建同名目录会产生新的目录编号，合并方向会影响结果。假设 `/docs/draft` 原有三行 `a、b、c`。一边删掉整个 `/docs`，再建同名目录和同名文件，写入 `A、b、c`。另一边只把旧文件第三行改为 `C`。合入重建侧时保留 `A、b、c`。从重建侧合入旧目录时得到 `A、b、C`。如果另一边还直接增删了子项，则按名字逐项合并。删除与重建之间是否打版本不改变这个例子的结果。
- 删除文件或目录后，即使在一次提交内用原名和完全相同的内容重建，身份也已改变。`HasChanges`、`CreateVersion`、`DiffVersions` 和差异预览会识别这次重建。重建目录及其中的同名文件会分别列出两条路径。原地写回相同字节不会生成新版本。
- 如果目标分支重建了 `/docs`、`/docs/sub` 和 `/docs/sub/in`，来源分支把旧文件改写并移到 `/out`，且没有改变 `/docs` 的直接子项，则目标保留新文件并接收移出的 `/out`。交换方向时会报告 `/docs/sub/in` 和 `/out` 两个冲突。可以对前者选 `TAKE_SOURCE`，对后者选 `KEEP_DESTINATION` 来同时保留两份。若旧文件只移动而没有修改，不会因移出动作本身在新位置增加冲突。见[两种方向的逐项结果](../../benchmark/strata/results/20261216-writeback/mixed.csv)。
- 若一侧删除了原文件，另一侧修改后移动到新位置，默认对新位置报告冲突。只解决部分冲突时不修改目标。重试需要重新提供全部选择。
- 若目标分支删除了 `/docs`，来源分支保留 `/docs` 并将 `/docs/sub` 删除后重建，合入时保留原身份的空 `/docs`。原先的 `sub` 及已删除的兄弟文件都不恢复。交换来源和目标时，删除生效，`/docs` 也不存在。两种方向均有[对照样本](../../benchmark/strata/results/20261216-compact-writers/nested.csv)。
- 对方已删除或移走原目录时，不在失去父目录的原路径遗留新子项。双方均重建时按名称比较内容。若需要同时恢复缺失的父目录并改写同级条目，或无法安全判断同名替换的归属，默认返回 `CONFLICT`，目标分支不变。对照中 LayerFS 自身报错的情况单独列出，不能据此保证错误码相同。
- 同一目录被移到两个不同位置时报告目录冲突。普通文件被独立改成两个未占用的名字时，先合并内容，再给第二份分配独立的文件编号，底层共享可复用的数据块。合并时出现受保护的文件、已有同名项或互相重叠的改动时，可能需要调用方处理冲突。
- 一边删除目录而另一边新增子项时，只恢复新增项所需的祖先目录。一边把目录替换成普通文件时，合并目录树采用该文件，另一边在旧目录下新增的子项仍可在原分支版本中读取。
- 普通文件每侧不超过 1 MiB、UTF-8 有效且没有 NUL 才尝试按行合并。保留换行格式。相邻修改可能属于同一个冲突区。较大文本先裁掉相同首尾，再以唯一公共行对齐，每次比较的动态规划预算为 1,048,576 个单元。
- 图片、视频等二进制文件双方都改了且结果不同，按整个文件报告冲突。不会把双方修改的页拼成一个视频。可用 `binary_` 或 `binary_paths_` 让符合文本条件的数据也走整文件策略。
- 目标分支中的 `/.lww` 支持通配、排除、注释及 `%include`，最多读取 16 个规则文件。匹配路径按修改时间选择版本。调用者也可通过 `units_` 将多个子树作为一组按最后修改时间选择。
- [BranchResult](fs/branch-result.h) 提供基线、双方头、结果头、冲突与覆盖总数及各自前 20 个路径。若 `CONFLICT` 没有冲突文件，先检查双方头是否变化。重试时在 [BranchOptions](fs/branch-options.h) 里同时填入 `expected_node_ = result.previous_node_` 和 `expected_source_node_ = result.source_node_`。对两边都修改过的普通文件，按报告中的路径选择保留目标、采用来源，或用 `KEEP_BOTH` 将来源普通文件复制到未占用的新名字。目录、受保护文件或源端已删除时不能复制保留两份。

## 合并成功与持久化

默认 LOG 可将分支头、历史记录和新生成的文本页作为一笔带校验的事务追加到日志。合并成功后即可通过返回的版本号读取结果。需要在重启后保留该结果的应用必须检查 `Flush()`、`File::Sync()` 或 `Shutdown()`。断电时尚未同步的合并可能丢失。若其中一页不完整，恢复时会丢弃这笔合并及依赖它的后续未发布事务。超出预算、需要扩展元数据映射或新正文不连续时会提前执行有序同步。详见[恢复协议](fs/metadata/README.md)。

## 保留与回收

版本目录和内容回收分开进行。读不到已过期版本后，历史链或其他分支仍可能引用同一数据页。后台每批清理有限数量的历史条目。应用可用 `TriggerGc()` 和 `WaitForGc()` 驱动一次维护。若需完整整理则显式调用 `Compact()`。整理分批提交移动结果，旧位置在新位置提交前仍有效。每批提交后从可能出现新空洞的最早位置继续。扫描提示只保存在内存里，若有其他写入或进程重启，便从持久化的空闲区和数据块索引重新计算。需要逐批处理很多历史条目、共同祖先或大量碎片时，耗时与工作量有关，无法承诺全部操作恒定耗时。

[分支样例和回归测试](../../benchmark/strata/branches.cc)包含同时发布、条件冲突、改名与编辑、二进制保留双份、重开和历史校验。[压力测试报告](../../benchmark/strata/SPACE.md)列出数据规模、测试边界和未达标项。
