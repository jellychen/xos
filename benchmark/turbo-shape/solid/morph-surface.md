# 双参考面变形的原生对照

[HeldKernel::Morph](../../../components/turbo-shape/solid/held/morph.cc) 将目标实体按基面与控制面之间的 UV 对应关系变形。[HeldMorph](../../../components/turbo-shape/solid/held/morph.h) 的默认模式为法向投影、传递有符号法高、位移倍率 1、拟合容差 0.01 mm、选中全部面。传入实体或面片视图时，面号按各自视图编号。失败返回空值，输入始终保留。

```cpp
using namespace XOS::TS::Solid;

HeldMorph options;
options.scale_ = .5;
options.tolerance_ = .01;
auto result = HeldKernel::Morph(target, base, baseFace, control, controlFace, options);
```

## 本轮支持范围

- 支持平面基面。控制面可以是平面或两个方向各 1 至 5 次、单位权、夹紧、单跨的张量面。支持方向投影、保留世界偏移、转置 UV、独立翻转两个参数、位移缩放、局部选面。
- 通过检查的零倍率与恒等变换共享不可变实体。整件刚体平移或旋转沿用原解析几何。其他情况要求原实体由单环直边平面构成，待拟合面须为原生参数轴上的矩形。非平面基面、多跨及有理控制面、复杂修剪源面和一般跨越投影夹取边界的情况仍有缺口。没有足够证据保证正确的输入返回空值。
- [NVIDIA 的 SmVolume](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/inc/SmVolume.h#L110) 使用三维体参数映射。固定版 SMLib 中未找到与双参考面投影、法高传递和局部选面重拟合对应的完整操作。本轮使用 SolidCraft 固定提交内的 SolidCore 作为直接基准。

## 算法核对

1. [Held 入口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/loopback.rs#L573) 将选项传入 [morph_surface](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/surfaces.rs#L334)。原生驱动直接调用相同的 [morph_by_surface_with](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/morph.rs#L119)，选择 `Contract::Closed`。先检查参考面、方向、容差和选面，之后才允许恒等与刚体捷径。
2. [平面投影与法高传递](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-deform/src/deform/surface_map.rs#L1222) 先解二维线性系统，再将 UV 限制在基面的有效范围。方向投影偏离投影线超过容差时拒绝。先交换归一化 UV，再分别反向。保留切向残量，将有符号法高转向控制面的外法向。`translate_` 为真时保留完整世界偏移。最后对位移乘倍率。
3. [实体变形与重拟合](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-deform/src/deform/brep.rs#L208) 固定未选面上的顶点，对共边的整段位移做检查。曲面由 5 × 5 点起步，空间曲线由 9 点起步，端点固定。以平均结点作三次插值，拟合容差取用户容差的四分之一。未通过时把采样间隔数加倍，每轴最多 65 点。面与边的检查预算分别为 65,536 与 4,096，递归深度上限 10。
4. [本地拟合](../../../components/turbo-shape/solid/held/morph-fit.cc) 沿用中点二阶 Taylor 估计，用导数控制网的凸包界与浮点余量估计整段偏差。原版另外使用逐项向外舍入的区间导数，并可按轴单独细化。本地同时细化两轴。两种判定在临界容差附近可能不同，尚未证明算法逐位相同。
5. [接缝检查](../../../components/turbo-shape/solid/topo/seam-separation.cc) 保留原有空间边拟合检查、容差和双侧切锥分离。当两侧分别对空间边的误差上界相加过松时，对完整的自然边直接求上界。要求全网单位权、横向夹紧、纵向同次数、方向服从已有参数映射、各结点间隔成比例。用差值和乘积的舍入余项核对比例，利用非负基函数的单位分解对整段使用成对控制点距离的最大值。最终只返回通过完整实体检查、闭合流形和正体积要求的结果。

## 103 组同输入测试

[生成与比较程序](morph-compare.py) 中的模型为 2 × 4 × 2 长方体，基面为 10 × 12 水平矩形。控制面覆盖水平、竖直和二次曲面。原版与本地按几何方向配对物理面。二次曲面的 UV 范围通过归一化对应。凹控制面的中间极点下降 1 mm 时，为避免本地构造参考体时极点落在底面，参考体底面额外下移 1 mm。这个差异不改变被选中的控制面、映射与待变形实体。

| 输入组 | 双方成功 | 共同拒绝 |
| --- | ---: | ---: |
| 平面方向、UV 翻转和偏移模式 | 24 | 8 |
| 尺寸、倍率和翻转组合 | 19 | 2 |
| 定向投影，包括平行、零和极端大小的方向 | 10 | 6 |
| 五种曲面高度与三种映射 | 15 | 0 |
| 局部、重复、全量与越界选择 | 5 | 5 |
| 无效参数、越域、边界接触与跨界 | 3 | 6 |
| 合计 | 76 | 27 |

103 组均取得原版返回值，无超时。接受与拒绝的决定全部一致。未比较拒绝原因的文本。76 个成功实体均有 8 个顶点、12 条边和 6 个面。本地逐一执行 `Check(ALL)`、`IsClosedManifold` 和正体积检查。57 例含重拟合面。按空间位置一一配对顶点、曲线和曲面，对有序控制网允许反向与交换 UV。控制网数量、尺寸和次数必须一致。19 例在所比较的数值上完全相同。

| 最大偏差 | 数值 |
| --- | ---: |
| 体积相对误差 | 1.289341e-15 |
| 顶点距离，mm | 1.844442e-15 |
| 曲线控制点距离，mm | 1.082397e-14 |
| 曲面控制点距离，mm | 2.531516e-14 |

这些结果只覆盖上述输入。没有核对原版全套参数映射、结点及误差证书，无法据此推断所有实体均能同等变形。[本地驱动](../solid-morph-compare.cc) 无参时另测显示三角化、原体不变、无效输入、取消、自然边、错向参数、控制点超差、有理权、单个浮点间距的结点偏移和工作预算耗尽。

对本轮变更和本地驱动启用 UBSan、链接普通的内核静态库后，无参冒烟与 103 组对照均通过。ASan 在本机初始化阶段超时，最小输出程序也复现。尚无本轮独立 ASan 或泄漏检查通过的证据。

本机串行 C++20 `-O3 -DNDEBUG` 完成 103 组的九次耗时中位数为 183 ms，包括进程启动、参考体构造、完整复验及控制点文本输出。原版使用调试构建，当前数据不能确定发布版本相对加速比。

## 复测

从本仓库根目录运行。环境变量 `SC` 指向 SolidCraft 固定提交 `2e34587e1c246dbce92b509ae07a7022344798c8`，`LOCAL` 指向 `ts-solid-morph-compare` 可执行文件。使用独立 Cargo 目标目录时需保留足够磁盘空间。[Rust 驱动](morph-reference.rs) 只用于对照。

```sh
B=benchmark/turbo-shape/solid
D="$TMPDIR/morph-native"
CARGO_INCREMENTAL=0 CARGO_PROFILE_DEV_DEBUG=0 cargo build --locked \
  --manifest-path "$SC/solidcore/Cargo.toml" --target-dir "$D" -p solidcore-ops
rustc --edition=2024 "$B/morph-reference.rs" -L dependency="$D/debug/deps" \
  --extern solidcore_ops="$D/debug/libsolidcore_ops.rlib" \
  --extern solidcore_record="$(find "$D/debug/deps" -name 'libsolidcore_record-*.rlib' | head -1)" \
  -o "$D/morph-reference"
"$LOCAL"
python3 "$B/morph-compare.py" "$LOCAL" --native "$D/morph-reference" --save "$D/reference.txt"
python3 "$B/morph-compare.py" "$LOCAL" --reference "$D/reference.txt"
```
