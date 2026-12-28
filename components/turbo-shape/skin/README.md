# 骨架蒙皮

`skin/skin.h` 提供 `XOS::TS::Skin`。骨架的边没有方向，复用节点编号就能形成分叉和闭环。两个坐标相同、编号不同的节点不会自动焊接。

```cpp
#include "skin/skin.h"

using namespace XOS::TS;

Skin::Graph graph;
auto a = graph.Add({0, 0, 0}, 0.25);
auto b = graph.Add({4, 0, 0}, 0.25);
auto c = graph.Add({4, 4, 0}, 0.25);
auto d = graph.Add({0, 4, 0}, 0.25);
auto e = graph.Add({0, 0, 3}, {0.20, 0.15});
graph.Connect(a, b);
graph.Connect(b, c);
graph.Connect(c, d);
graph.Connect(d, a);
graph.Connect(a, e);

auto mesh = Skin::Build(graph);
```

`mesh` 为独立持有数据的 `std::shared_ptr<Soup>`。空指针表示生成失败。编辑时先在临时变量中构建，成功后再替换当前模型。节点半径以模型单位表示，两个数分别控制矩形截面在局部 X、Y 方向上的半宽。第一个节点的第一条出边确定起始方向，后续截面沿骨架传递。

## 控制生成

默认优先用四边形连接截面，分叉处保留不能安全合并的三角形。若所有分支朝向同一侧，且截面的凸包未包住节点，生成器会在反侧补一个外壳顶点。单条边的纵向分段上限为 128。把 `max_bands_` 设为 1 可减少控制笼面数。默认最多输出 100 万个面。

```cpp
Skin::Options options;
options.max_samples_ = 0;
Skin::Status status;
auto candidate = Skin::Build(graph, options, &status);
if (candidate) {
    mesh = std::move(candidate);
}
```

| 返回状态 | 含义 |
| --- | --- |
| `CAGE` | 截面和分叉直接拼接，保留骨架连接关系 |
| `REBUILT` | 采用采样重建，外形和布线可能变化，相交的独立部件可能融合 |
| `INVALID_GRAPH` | 检查索引、孤立点、重复边、半径和坐标精度 |
| `LIMIT` | 超过面数或采样预算，或分段上限为零 |
| `UNSAFE` | 没有通过完整检查的候选网格 |

默认情况下，相撞、无法直接连接或单点超过 256 路的骨架可尝试整体采样重建。采样间距为最小半宽的三分之一。默认最多 400 万个采样点，另有网格和检查缓冲区。将 `max_samples_` 设为 0 可禁止重建。薄壁、过小的孔、过大的尺寸跨度可能导致失败。

返回前按 Soup 的单精度坐标检查闭合有向边、顶点扇区、面退化和接触。用欧拉示性数核对总孔数。总孔数相同不能证明每个孔的位置和形状完全相同。

## 构建与回归

`turbo_shape_skin` 默认随 Soup 启用。Skin 仅直接引用 Soup、GLM 和 C++ 标准库。Soup 的基础库和三角化依赖沿用项目配置。临时数组使用 Soup 的线程局部内存池，大块采样数据在本次调用结束前释放。

在仓库根目录运行以下命令。默认回归覆盖闭环、多路交汇、分叉、相撞、非法输入及预算限制。`--stress` 额外扩展到 10 万组三分叉，`--perf` 测量包含验证的生成耗时。

```sh
python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y -- bash -ec '
    xmake test ts-skin-test/skin-test
    xmake build ts-skin-stress
    xmake run ts-skin-test --stress
    xmake run ts-skin-test --perf
    xmake run ts-skin-stress
'
```

### 穷举和压力测试

`ts-skin-stress` 使用独立的半边配对、顶点扇区遍历和壳体遍历，检查零面积角点、开口、反向边、夹点、每个壳的有向体积、连通分量以及总孔数。发现意外输出时，程序打印可复现的输入编号并失败退出。串行和并行可用 `--turbo_shape_threads=n` 和 `--turbo_shape_threads=y` 分别构建，比较输出的校验值。校验值涵盖十类骨架、穷举生成的网格、碰撞重建和大网格的顶点、面大小与角点顺序。

| 场景 | 完整运行的检查范围 |
| --- | --- |
| 十类骨架 | 每类 10,000 组，关闭采样重建，覆盖空间环、多环共点、双节点多路径、网格、独立壳体和极短边 |
| 正八面体 | 枚举六个固定点之间 15 条候选边的全部 32,768 种子集。禁用重建并核对孤立点、穿越中心的交叉直径以及其余有效组合 |
| 碰撞重建 | 2,000 组交叉和锐角分支，要求各生成一个闭合壳 |
| 错误处理 | 1,000,000 次非法输入或预算不足调用，核对空结果和具体错误码 |
| 并发和生命周期 | 8 个调用线程各执行 250 次构建，对比保留的旧网格及新网格的校验值 |
| 大网格 | 160 × 160 个节点，25,281 个独立环。首次构建将面数上限提高到 150 万，再按实际面数和少一面的预算复测 |

`ts-skin-stress --quick` 保留全部连线穷举，缩小其余场景的运行规模。
