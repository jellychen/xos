# 张量曲面移除节点的 SMLib 对照

[生产实现](../../../components/turbo-shape/solid/nurbs/tensor-removal.cc)对照 NVIDIA USD BRep v1.0.1 的 SMLib。16,128 张输入曲面发起 106,752 次调用。原版返回的 106,738 条记录逐位一致，另有 14 次联合移除在原版超时。**两端的原始结果均存在未移除节点却改变控制点的情况。** 建模时先在原曲面上调用 `IsKnotRemovalWithin` 验收，再验证裁剪和实体。见[调用示例](../../../components/turbo-shape/doc/solid/guide.md)。

## 计算顺序

- [N_SrfRemoveOneKnot](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L2859) 对指定方向的控制线执行逆插入，保留最大的齐次残差。公开查询检查整张网。更新全局排名时保留之前的最大值，交叉方向只更新受影响行。
- [N_SrfRemoveKnotConditional](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L2191) 每轮只计算一次左右逆插入系数，按原行序检查公差、合并中间控制点和检查权重。保留原节点向量长度直到最后压缩。峰值搜索失败回退到 1，最后一次搜索决定返回状态。若后续行未通过，已写入工作副本的控制点仍保留。调用方持有的原曲面不变。
- [N_SrfRemoveAllKnots](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L3114) 同轴取最靠左的最小残差，跨轴相同时选 V。先检查并累计非空区间的误差，再检查重建权重和合并中心。删除简单节点时合并相邻区间的误差上界，删除重复节点的一份时按原版丢弃该区间的旧误差。联合模式用稳定下标访问非空区间，单方向模式下另一轴各区间始终同值，只保存一份。
- [有理曲面公差](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfNurb.cpp#L2188) 取输入公差乘最小权重，再除以 1 加最大欧氏控制点长度。按原版先求权重倒数，再乘坐标。与曲线移除共享[齐次残差和分段误差系数](../../../components/turbo-shape/solid/nurbs/removal-error.h)，保留各自的公差算法。
- [原版联合选择](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L3392) 使用 1e25 标记拒绝的节点。当另一轴最小残差超过 1e25 时，已拒绝节点可能被反复选中。14 条超时输入在单独的诊断构建中均触发该选择。本地在已标记节点再次失败且无法推进时返回空句柄，不发布中间控制网。诊断构建的输出不参与逐位比较。

## 测试范围与数据

[生成和检查脚本](smlib-tensor-removal.py)向[独立链接的驱动](../solid-elevation-compare.cc)传入相同的二进制输入。常规样本每张曲面执行 U 和 V 残差查询、两个方向指定节点移除、两个方向各自全局移除和双向联合移除。部分写回组每张执行一次指定节点移除。测试含一至十六次夹紧曲面、单位和非单位权重、重复节点、无内节点、端点、常量控制网和极短区间。残差查询在端点或参数无对应节点时，两端驱动均返回缺失标记。多项式原版权重标记还原为 1。对比返回状态、残差或移除次数、两轴次数、全部节点及齐次控制点，未对比内部错误码。

| 输入集 | 完成对照 | 原版超时 | 逐位差异 | 零移除却改写 | 位移超限 | 非预期无结果 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [常用次数](results/release/smlib-tensor-removal-modeling.json) | 28,672 | 0 | 0 | 126 | 63 | 10 |
| [扩展常用次数](results/release/smlib-tensor-removal-extended.json) | 57,344 | 0 | 0 | 262 | 147 | 5 |
| [混合次数](results/release/smlib-tensor-removal-general.json) | 10,752 | 0 | 0 | 54 | 31 | 0 |
| [独立种子](results/release/smlib-tensor-removal-holdout.json) | 7,168 | 0 | 0 | 30 | 19 | 0 |
| [极短区间](results/release/smlib-tensor-removal-stress.json) | 1,778 | 14 | 0 | 7 | 5 | 36 |
| [部分写回](results/release/smlib-tensor-removal-partial.json) | 1,024 | 0 | 0 | 1,024 | 0 | 0 |
| 合计 | 106,738 | 14 | 0 | 1,503 | 265 | 51 |

异常列可以重叠。30,208 条残差查询中包含 6,930 条缺失标记。其余 76,530 次编辑有 1,347 次无结果，其中 1,296 次是端点拒绝。极短区间的双向移除先单条运行原版，每条超时上限为一秒。超时输入单独记录序号和 SHA-256，验证本地原始路径和检查路径均返回失败，不计入两端共同拒绝。

### 独立几何检查

- 检查节点子集、轴向、次数、权重、移除个数和四角控制点。在实际发生变化的曲面上，取原始 U 和 V 的不同节点与各区间中点的笛卡尔积，用独立的 Cox–de Boor 实现重新求值。共 1,253,876 个采样位置，不能排除未采样处存在峰值。
- [位移验收](../../../components/turbo-shape/solid/nurbs/elevation-check.cc)拒绝节点未变却改写控制点的候选。单方向复用公共区间的有理位移检查。双向同时变动时，在原始每个参数单元内分别提取两个方向的 Bézier 系数，用向外舍入的区间估计几何位移。无法证明合格时返回假。验收独立于 SMLib 的原始算法。
- 75,183 张返回曲面中，72,053 张通过验收，其中 20,454 张实际移除节点。3,130 张未通过，包含所有已知零移除改写和采样超限。不能据此认定其余未通过的曲面都存在错误。检查范围限于参数曲面，未验证壳体、自交或流形。
- [回归测试](../solid-patch-test.cc)另测两个方向的二次重复插入和移除、原曲面不变、非单位权重、错误参数、双向控制网扰动、后续行失败及空结果处理。

## 性能与构建

macOS arm64、Apple Clang 21、串行 Release。先预热一轮，交替运行各端，计时含各自的查询和编辑，排除输入准备、输出序列化、析构和额外验收。每轮复核输出摘要。以下为一批调用的耗时中位数，包含拒绝和未修改曲面的调用。

| 输入 | 计时轮数 | 本地 ms | SMLib ms | 耗时比 |
| --- | ---: | ---: | ---: | ---: |
| 常用一至五次 | 7 | 22.050 | 173.915 | 7.89× |
| 一至十六次混合 | 5 | 72.484 | 260.968 | 3.60× |

串行、oneTBB 和 ASan 加 UBSan 构建重放六组曲面、七组曲线移除、八组降阶的原始和附加验收输出，均与保存记录一致。曲面移除内部按原序执行。macOS leaks 在常用次数、极短区间、部分写回三次运行均报告零泄漏，受限进程的内存内容可见性有限。

## 复现

按[构建说明](README.md)生成独立测试程序。各命令单独执行。脚本在保存报告后对位型差异、超时、部分写回、位移超限或非预期状态返回 1。当前六组严格几何测试均有失败记录。

```sh
run_surface() {
    local name="$1"
    shift
    python3 -B "$SUITE/smlib-tensor-removal.py" "$OUT/elevation-serial" "$OUT/smlib-elevation" "$OUT/smlib-tensor-removal-$name.json" "$@"
}
run_surface modeling --modeling --seed 11541 --count 4096 --runs 8
run_surface general --count 1536 --runs 6
run_surface holdout --count 1024 --seed 71213
run_surface partial --partial --count 1024
run_surface stress --stress --count 256
run_surface extended --modeling --seed 98767 --count 8192
```
