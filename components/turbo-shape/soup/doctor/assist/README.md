# Soup 人工辅助修复

已有程序继续用 `SoupDoctor::Repair(soup)` 或 `pipeline.Run(soup)`。只有需要人为指定处理方式时才创建 `Session`。会话独立保存选择、预览和历史，自动入口不会读取这些内容。

## 两行保住一个通孔

一个管口有内外两个边界环时，连接两环之间的管壁，让中间继续贯通。

```cpp
#include <soup/doctor/assist/session.h>

XOS::TS::SoupDoctor::Session edit(soup);
const bool ok = edit.BridgeBoundaries() && edit.Repair();
```

只有两个简单开口且面积能区分时，才会自动选择外环和内环。提交前仍会检查包含关系、方向、流形、水密、自交和保形条件。返回 `false` 时原模型保持不变。模型只有一个开口时，用 `edit.CapBoundary()` 单独封口，或用 `edit.SetPeak({x, y, z})` 指定缺失的尖顶。

## 先看效果，再决定是否接受

```cpp
XOS::TS::SoupDoctor::Session edit(soup);
if (edit.BridgeBoundaries()) {
    auto preview = edit.Preview();
    if (preview.IsValid()) {
        // Pass *preview.Mesh() to the viewer before deciding.
        const bool applied = edit.Commit(preview);
    }
}
```

交互程序可以把 `preview` 留到用户按下确认时再调用 `Commit(preview)`。在预览对象存活期间可读取 `Mesh()`。失败时查看 `preview.Audit().repair_error_`，一步修复后可用 `edit.LastPreview().Audit()`。报告里的 `details_.committed_` 描述内部候选网格的变化，是否写回以 `Commit()` 或 `Repair()` 的返回值为准。

| 目的 | 调用 |
| --- | --- |
| 看问题在哪里 | `edit.Analyze().regions_` 提供每组缺陷的原始面、边或顶点编号，`boundaries_` 提供简单开口环 |
| 连接指定的内外环 | `BridgeBoundaries(outer, inner)`，同一外环可重复指定不同内环 |
| 分别封口 | 依次调用 `CapBoundary(i)`，不与邻近的环配对 |
| 暂不决定某个孔 | `DeferBoundary(i)` 会阻止提交，`ResetBoundary(i)` 恢复该环的自动处理 |
| 给指定环补尖顶 | `SetPeak(i, point)`，尖顶投影须能连接整个环，仍受误差预算限制 |
| 锁定面、边或区域 | `ProtectFace(f)`、`ProtectFaces({f, g})`、`ProtectEdge(a, b)` 或 `ProtectRegion(i)` |
| 区分同一外壳内相交的子壳 | `MarkSolid(f)` 或 `MarkCavity(f)`，选子壳上的任意原始面 |
| 确认某点应在材料中或空腔内 | `KeepSolid(point)` 或 `KeepVoid(point)`，取远离表面的点作为验收条件 |
| 取消预览或清除选择 | `Cancel()` 保留选择，`Clear()` 同时清除选择，两者均保留已提交的历史 |
| 撤销或重做 | `Undo()`、`Redo()` 同时恢复该版本的网格、属性和选择 |

选择函数返回 `false` 时应停止本次操作，纠正选择或调用 `Clear()` 后再试。建议用 `&&` 串联操作。一个约束无法满足时，候选会被拒绝。保护边要求原位置的整条边保留，拆成两段也会被拒绝。选区编号从 0 开始，提交、撤销或重做后应重新分析并获取视图。

## 接入现有程序

- `Preview(pipeline, options)` 和 `Repair(pipeline, options)` 沿用原有策略与容差。可对同一组选项分别预览多边面和三角面结果，再用 `Commit(preview)` 选定一个。改变选择、取消、提交或切换版本会使之前的候选失去提交资格。
- 每个会话绑定一个由调用者持有的 `Soup`，在同一线程中操作。模型须比会话存活更久。若外部修改了模型，旧会话会拒绝覆盖，使用新会话重新分析。历史保存完整快照，结束会话即可释放会话持有的历史。
- 默认构建提供 `TS_HAS_SOUP_ASSIST=1`。设置 `--turbo_shape_soup_assist=n` 可排除辅助模块源文件，保留自动修复。辅助回归目标为 `ts-soup-doctor-assist`，传入参数 `10000` 可在两条策略上分别验证一万个不同的管口模型。

## 怎样判断是否需要人工提示

管壁破了，断口两端还保留着棱线、台阶或凹槽的截面时，自动修复可以利用这些位置和方向。若整个尖顶连同四个斜面都已脱落，方形断口可能来自平盖或高度不同的尖顶。知道顶点位置时调用 `SetPeak(point)`。缺少测量数据且不允许推断新表面时，设置 `Options::require_measured_surface_` 对应的选项为 `true`，并检查返回值。该选项会拒绝需要推断的补面，包括有人工提示的补面。

[保形测试结果](../../../../../benchmark/turbo-shape/soup-doctor-assisted-fidelity.csv) 用相同种子分别运行多边面和三角面策略。下表为每条策略的单独结果。完整参考件只用于验收，人工提示组另取参考件中唯一丢失的顶点作为已知测量值。

| 测试条件 | 每条策略达标数 | 最大局部相对采样误差 |
| --- | ---: | ---: |
| 残存截面可供推断，自动修复 | 8,000 / 8,000 | 0.00546% |
| 斜壁或不等间隔采样，自动修复 | 10,000 / 10,000 | 0.000278% |
| 尖顶和斜面全部缺失，自动修复 | 0 / 2,000 | 约 100% |
| 同一批缺顶模型，明确提供准确顶点 | 2,000 / 2,000 | 小于 0.000000002% |

局部误差取修复件与完整参考件的最大双向采样距离，除以特征高度、槽深或壁厚。它有助于发现整模体积变化很小的局部损失，无法给出连续表面上的严格距离上界。每条策略有 1,000 个缺峰样本通过了整模距离和体积阈值，但局部误差超限。实测坐标有误差时，不能套用准确顶点组的数据。

运行下列命令可复测。两条 `--fidelity` 命令会因缺峰超差返回 1。其余组应返回 0。

```sh
for suffix in "" "-triangles"; do
    ./ts-soup-doctor-stress 10000 0 "--adaptive${suffix}" 1
    ./ts-soup-doctor-stress 1000 8 "--peaks${suffix}" 1 10
    ./ts-soup-doctor-stress 1000 9 "--peaks${suffix}" 1 10
    ./ts-soup-doctor-stress 10000 0 "--fidelity${suffix}" 1
done
```

## 会话性能

`ts-soup-doctor-assist --timing 1024` 构造一个 100,032 面的带 UV 空心管，含内外两个开口环和带填充的角点索引。测试先在单独副本上执行自动修复，再对原件选择 1,024 条竖边并连接内外环。验收检查两种结果的全部网格缓冲、通孔、体积、流形、撤销和重做。

[逐轮记录](../../../../../benchmark/turbo-shape/soup-doctor-assist-timing.csv) 为同机 Apple Clang 17、C++20、-O2 并行构建交替运行八轮的结果。下表取各列中位数。会话总耗时包含创建、分析、选边、预览和提交，不含自动修复和额外复检。峰值内存取整个测试进程的峰值驻留集，包含参考件及验证开销。

| 保护边数 | 自动修复 | 会话总耗时 | 进程峰值内存 |
| ---: | ---: | ---: | ---: |
| 1 | 87.61 → 77.65 ms | 140.60 → 111.68 ms | 105.9 → 97.6 MiB |
| 1,024 | 87.53 → 77.44 ms | 344.92 → 112.10 ms | 105.9 → 97.6 MiB |

每个版本保留一份按端点分组的原始边索引。预览从只读快照生成独立结果，提交前仍检查外部修改、几何有效性和保护条件。反复选边收益显著，只有一条边时整体收益较小。不同模型的面数、交错数及开口形状都会影响耗时。

同机 Release 构建自动入口另测 5,000 个小模型，六轮交替运行，每轮单次平均值的中位数从 55.17 降至 53.86 微秒。100,089 面、4,351 处交错的连续自交组交替测三轮，多边面路径从 1,653.41 降至 1,627.57 毫秒，三角面路径从 1,664.16 降至 1,611.00 毫秒。两版的输出面数及体积误差相同。该组不含交互选边，速度变化远小于批量选边场景。

在人工辅助、并行两个编译开关的四种组合下，对每条策略分别复测 10,000 个基础模型。与优化前同配置快照对比，全部模型缓冲、决策及快照记录的诊断字段逐字节一致，未比较耗时。Clang 21 对 Doctor 和辅助模块启用 AddressSanitizer 与 UBSan 后通过基础回归、每条策略 500 个管口和 100,032 面场景。系统 leaks 对该十万面单次测试报告 0 字节泄漏，检测工具提示进程内容读取受限。以上检查不覆盖所有输入。
