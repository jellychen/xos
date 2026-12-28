# 凹棱倒角的带面延拓

[入口](../../../components/turbo-shape/solid/held/carry-chamfer.cc) · [平面延拓](../../../components/turbo-shape/solid/held/carried-face.cc) · [浅槽封顶](../../../components/turbo-shape/solid/held/carry-rim.cc) · [逐件记录](carry-status.csv)

## 接口对应与限制

固定检出 [SolidCraft 2e34587](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend.rs#L1468-L1568)。[HeldKernel](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/held.rs#L1282-L1306) 的两项可选后端调用与 [Modelling](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/modelling.rs#L416-L437) 两项建模接口使用相同几何语义。本地以同一对接口处理。此处的“带面”指倒角越过已有支撑面的边界时延续该支撑面。

| 上游两层的同名方法 | C++20 入口 | 已确认范围 |
| --- | --- | --- |
| `chamfer_carrying_face` | `HeldKernel::ChamferCarryingFace(body, picks, distance)` | 等距，普通倒角、平面凹棱、矩形与圆形浅槽 |
| `chamfer_sides_carrying_face` | `HeldKernel::ChamferSidesCarryingFace(body, picks, first, kind, second, flip)` | 双距或弧度角，平面凹棱、矩形浅槽 |

- 两项先执行普通倒角。角度以第一面为基准，`flip` 交换面。在 +Z 扫掠的立壁测试中，两面向上的分量都等于零。独立驱动实际调用 `SmEdge::GetBlendEdgeuse` 核实原版先选墙面。本地按扫掠方向修正有向半边顺序，再按原始法向映射到临时延拓体。
- 单根平面凹棱参考 [carried_face](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-blend/src/blend/carried_face.rs) 及 [carry_on](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/blend/carry_on.rs)。两侧为四边形、外缘方正、端面可沿支撑面法向延伸且四个角均为三价时，直接求截面与外缘的交点，再沿原端面斜率确定接触线端点。这样保留原有角点关联，避免对重合线重复求交。其余可测平面优先构造原算法的延拓板，求倒角增加的材料，再裁切到原面轮廓与凹棱另一侧。
- 浅槽参考 [fill_past_rim](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-blend/src/blend/fill_past_rim.rs)。直壁且上下口是平行平面的凸多边形槽，分别求倒角平面与槽底、外平面的迹线并在两端求斜接。单个完整圆形盲孔在两个半圆柱面组成、其余面均为无曲边平面、槽底为整圆盘时，可将受限的法截面直接转为精确圆台并从填平后的原件中扣除。
- 扩展结果必须增加材料、保持一个有效闭壳并通过完整检查。取消、非法参数、无法验证的几何返回空值，输入保持不变。当前 C++ 的 `std::optional` 不区分 Rust 路由层的未实现、尺寸越界、内核失败或包装层错误，未移植其逐步历史归属和失败诊断。
- 本次没有覆盖圆弧与直线混合的跑道槽、圆柱外表面上的切槽、曲面凸台或多条相切链的首面传播。未验证任意曲面、复杂布尔、整个应用层或全部 Rust 用例。

## 本次结果

[SMLib 独立驱动](carry-smlib.cc)从折线直接执行 `CreateLinearSweep`。数据取自 [NVIDIA USD BRep 3fd5b95](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib)。原版 `SmFilletExecutive` 的线性截面、等半径求解器接收半径，对夹角 β 和等距 d 传入 `d × tan(β / 2)`。当原生操作拒绝，再独立重建延长的水平板，用同一求解器完成倒角，最后通过原版 `SmMerge::ManifoldBoolean` 与边界盒求交，保留 x ≤ 30 的部分。逐件记录中的 `direct_status` 始终为第一次调用的状态。

| 组别 | 输入 | 结果与依据 |
| --- | ---: | --- |
| SMLib 直接成功 1000 | 248 | 本地全部成功，核对原版顶点、边数、面数、面积和体积 |
| SMLib 直接拒绝 1001，延拓裁切成功 | 256 | 本地全部成功，核对原版延拓后再裁切的同一组几何量 |
| SMLib 两次都拒绝 | 8 | 侧距 21 超过两侧长度，本地也拒绝。CSV 几何误差留空 |
| 双距与距离加角度 | 10,000 | 全部通过独立解析多边形复算，含翻转。原版没有同形双距或角度入口，此组没有直接执行 Rust 或 NVIDIA 的同名调用 |

具体差异保留在 [CSV](carry-status.csv)。例如 90°、120° 壁面上 d 为 10.1 或 12，固定版本 Rust 的普通倒角测试预期成功，NVIDIA 原生倒角实测为 1001。这里单独记录后续扩面裁切的成功。没有将原生拒绝计为成功。

[比较脚本](carry-check.py)逐一检查拒绝、顶点数、边数、面数、欧拉关系及一一配对的顶点坐标，另由 [C++ 驱动](../solid-carry-compare.cc)检查有向闭壳与完整几何。面积绝对误差限为 1e-7，体积绝对误差限为 1e-7，单点欧氏距离限为 1e-8。记录的是容差内一致，未达到双精度逐位相同。未比较所有边的参数方向、支撑域或完整拓扑同构。

| 对照 | 面积最大绝对误差 | 体积最大绝对误差 | 最大顶点距离 |
| --- | ---: | ---: | ---: |
| SMLib 直接或延拓，504 个成功件 | 5.46e-12 | 3.46e-11 | 8.55e-14 |
| 解析双距与弧度角，10,000 件 | 2.73e-12 | 1.10e-11 | 3.78e-13 |

另测倾斜端面 5 组，矩形浅槽 15 种非空选边子集各 4 种尺寸与翻转组合，含分离选边，及固定 Rust 中半径 20、深 0.5、接缝旋转 45° 的圆形盲孔。矩形槽按剩余面积随高度变化的二次式积分，圆孔按旋转截面的体积复算。还检查空选择、远处拾取、非有限尺寸、越界角度和取消。

## 保留的失败证据

- 初版截面使用二维布尔合并重合边。512 例中的第 99 号及另 23 个双侧样本曾误拒绝。第 99 号为 128.9046974883109°、等距 13.632714188245957。改为复用原外缘角点后，同一批次全部复验。
- `--diagnose` 单独调用通用延拓板布尔路径。在 90° 立壁、d 为 12、沿 Z 施加 `z += slope * x` 的 5 组斜端试验中，仅 0.25 成功，0.01、0.125、0.5、1 仍拒绝。公开入口通过方形外缘的截面计算全部成功，体积 15400、所有顶点保持在两端平面。通用三维布尔分支仍有局限。

## 复测

从仓库根目录运行。设置 `GLM` 为包含 `glm/glm.hpp` 的目录，`KERNEL` 为当前 C++20 内核静态库，`SMLIB` 为上述 NVIDIA 提交的 `source/SMLib`，`SM_ARCHIVE` 为同一提交关闭浮点融合的原版静态库。Python 需 3.10 以上。

```sh
work=$(mktemp -d)
bench=benchmark/turbo-shape
kernel=components/turbo-shape
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
  -I "$kernel" -isystem "$GLM" "$bench/solid-carry-compare.cc" \
  "$kernel/solid/held/carried-face.cc" "$kernel/solid/held/carry-chamfer.cc" \
  "$kernel/solid/held/carry-rim.cc" "$KERNEL" -o "$work/carry"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$SMLIB/inc" \
  "$bench/solid/carry-smlib.cc" "$SM_ARCHIVE" -o "$work/reference"
"$work/carry" --diagnose
python3 -B "$bench/solid/carry-check.py" "$work/carry" "$work/reference" --csv "$work/status.csv"
```

本轮的等距输入 SHA-256 为 `fab32b206c90d404cbf7152185b4837fbc59b2913375c6788534007f3551230d`，双侧输入为 `872391de05bf1528c3335e8928a07a5c2892738128426529c8b58b789fc85791`。随机数种子及生成式保存在脚本中。
