# 曲面控制网

[读取和诊断接口](../../../components/turbo-shape/solid/net/control-nets.h)对应 `ControlNets.face_net` 和 `ControlNets.check_net`。本次核对固定在 NVIDIA USD BRep `3fd5b954` 和 SolidCraft `2e34587e`。两个入口均保留部分对齐状态。

## 如何核对

[驱动](../solid-net-compare.cc)用相同的完整节点向量和齐次控制点构造三个实现的样条面。原生 SMLib 直接调用 `SmBSplineSurface::GetControlPointNet`。本地张量的连续方向为 U，导出的控制网按 U 行、V 列存放。核对尺寸、有理标志、欧氏坐标和权重，并独立将每个齐次控制点除以权重。

[SolidCore 驱动](nets-reference.rs)在最小面记录上调用 `face_surface_net` 和 `face_net_check`。除控制点外，还比较两个方向的参数域、次数、节点、周期及夹持状态、接缝与极点分组、近邻列表、折痕异常点和删节点报告。按原始顺序比较输出，浮点数按双精度位模式比较，区分正负零。任意字段不一致都会使[对照程序](nets.py)失败。

- 近邻搜索按控制网顺序检查相邻的 27 个空间格子，保留原版的 1,000 对上限。闭合接缝和塌缩边界通过绑定组识别。
- 折痕检查每次移除偏差最大的异常点。保留两侧邻接关系，只更新受影响的四个近邻，保留原版的同分选择顺序。
- 删节点检查对夹持的非有理样条尝试移除节点。按原版的逆序批量插回缺失节点，再按 U、V 顺序分解为 Bézier 片并计算偏差上界。每个允许移除的结果另行复算，核对节点数和 7 × 7 个参数位置的距离。距离限值为报告上界加上 `128 * epsilon * max(1, |P|)` 的舍入余量。

## 数据和结果

16 类输入涵盖 1 至 16 次样条、非单位权重、非均匀和重复节点、非夹持端点、周期、闭合接缝、塌缩边界、折痕错位、间距渐变、密集重合点和平移后的平面。

| 数据 | 种子 | 曲面 | 控制点 | 可删节点的曲面 | 独立位置检查 | 逐位差异 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [主集](results/release/nets.json) | 671627 | 8,192 | 643,710 | 2,837 | 139,013 | 0 |
| [独立种子](results/release/nets-holdout.json) | 623319 | 2,048 | 159,866 | 715 | 35,035 | 0 |
| [压力集](results/release/nets-stress.json) | 800541 | 100,000 | 7,857,202 | 34,668 | 1,698,732 | 0 |

压力集对照了串行和 TBB 两种构建，输出逐字节一致。前两批的串行、TBB 开关开启和 ASan + UBSan 构建输出逐字节一致。检测时关闭了泄漏检查，不能据此判断是否有内存泄漏。另测了 256 × 256 控制网、超预算、零权重、无记录、无此面、非样条面和无效容差。

本地实体检查使用五个平面和一个双二次样条顶面。通过 `Body::WithSurface` 移动中心控制点，前后两份实体均通过闭合流形检查。移动共享边控制点导致开缝时替换被拒绝，原实体保持有效。历史记录连续撤销、重做 128 次，逐次核对中心和边界控制点。

SolidCore 的对照面使用空边环，没有覆盖真实裁剪环、方向和相邻面重建。当前张量按权重推断有理性，不能保留全为单位权重时额外指定的有理标志。零权重拒绝分支仅做本地测试。多面重建的 `edit_nets` 单独进行[整壳回放和连续性检查](refit.md)。

## 性能和复现

[内存计时](results/release/nets-timing.json)在 macOS arm64 的 Release 构建上用 512 张曲面，每张检查 8 次。预热一轮，交替执行顺序测 9 轮，核对返回数量。每轮 4,096 次检查的中位耗时为本地串行 73.97 ms、SolidCore 259.23 ms，耗时比为 3.50。C++ 端包含复制张量并构造曲面，Rust 端从已构造的面读取。两端都包含控制网转换和诊断，排除输入解析与结果格式化。该比值只适用于这组检查。

按[构建说明](README.md)生成本地和参考程序，设置 `SUITE` 和 `OUT`。若要同时复测ASan + UBSan 构建，给前两次调用各追加 `--repeat "$OUT/nets-san"` 并指定实际生成的程序路径。

```sh
python3 -B "$SUITE/nets.py" --native "$OUT/nets-serial" --rust "$OUT/nets-reference" --smlib "$OUT/smlib-nets" --repeat "$OUT/nets-tbb" --out "$OUT/nets.json"
python3 -B "$SUITE/nets.py" --native "$OUT/nets-serial" --rust "$OUT/nets-reference" --smlib "$OUT/smlib-nets" --repeat "$OUT/nets-tbb" --out "$OUT/nets-holdout.json" --count 2048 --seed 623319
python3 -B "$SUITE/nets.py" --native "$OUT/nets-serial" --rust "$OUT/nets-reference" --smlib "$OUT/smlib-nets" --repeat "$OUT/nets-tbb" --out "$OUT/nets-stress.json" --count 100000 --seed 800541
python3 -B "$SUITE/net-timing.py" --native "$OUT/nets-serial" --rust "$OUT/nets-reference" --out "$OUT/nets-timing.json"
```
