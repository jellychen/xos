# 凹边焊缝实体

[FootBlendBody](../../../components/turbo-shape/solid/blend/foot-blend.h) 对一条直凹边生成独立的闭合焊缝体。脚长是从棱到对应支撑面的趾点、在垂直于棱的平面内量得的直线距离，直线线框拉伸保留缝合时的首支撑，其余实体按棱的两个有向使用记录确定顺序。矢高为零时截面为三角形，正值向外鼓起，负值向棱内凹。两端为垂直于棱的平面，输入实体保持原样。

```cpp
using namespace XOS::TS::Solid;
auto joint = Boolean(Box({20., 10., 2.}), Box({2., 10., 12.}), BoolOp::UNION);
if (joint && joint->size() == 1) {
    auto bead = FootBlendBody(joint->front(), {2., 5., 2.}, {3., 3.});
    // 成功时 bead.Volume() 约为 45，是否与工件合并由调用方决定。
}
```

## 对照范围

[SolidCraft 固定提交 2e34587 的接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/foot_blend.rs#L10-L19)按点选棱，随后调用 [solidcore_ops::foot_blend_body](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/foot_blend.rs#L29-L50)。[SolidCore 的实现](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/blend/foot_blend.rs#L1-L49)明确标注为独立扩展。未在 [NVIDIA USD BRep 3fd5b95](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 找到同义入口。下列统计仅对应 SolidCore 扩展，未计入 NVIDIA 验收。

[本地实现](../../../components/turbo-shape/solid/blend/foot-blend.cc)覆盖直棱、两个平面支撑、恒定脚长和弦或圆弧截面。拒绝外凸或近切的棱、非正脚长、非有限值、开界外矢高、过远的拾取、未获支撑的脚条与取消请求。当前只接受直线修剪，支撑面含曲线修剪时也保守拒绝。管道交线、曲面支撑、多段闭环和原版程序化重建记录尚未实现。

1. 沿[原版平面分支](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/blend/foot_blend.rs#L404-L520)由两面法向、棱的切向和各自的有向使用记录确定朝面内的单位方向，再判断第二支撑面是否上升到第一面的外侧。直平面上的脚点随棱平移，直接求其偏移量。用支撑面的全部直线修剪环检查整条矩形脚条，防止跨过边界或内孔。此处比仅检查延拓支撑域更保守。
2. 正负矢高各自采用 [BeadDefinition 的趾角开界](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/surface/procedural_blend/bead.rs#L97-L122)，平面外凸弧可以超过半圆。按[原版两段有理二次行](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/blend/foot_blend.rs#L10465-L10512)构造外表面，沿直棱只需两个端站。两端盖和曲面共用实际空间圆弧。成品重新检查全部拓扑和几何。
3. 样本 154 的夹角 150°、脚长 3 和 3、矢高 21.98879439766504。原积分只用两个弧端与扇心估计力臂，近整圆长弧在端点之外，二阶矩的消减误差导致原积分到达深度上限。[平面质量积分](../../../components/turbo-shape/solid/topo/patch-mass.cc)保留首次求积。首次失败后，正权有理样条是反齐次控制点的凸组合，扇心和全部控制点到积分原点的最大距离给出整个扇形的力臂上界。按此界重试前恢复原累加和，继续消耗原工作预算，拒绝非正权重与非有限上界。相同编译参数下前后仅 154 一件从拒绝变为成功。窄弧、普通弧和其余拒绝的逐行输出不变。

## 拉伸时保留首支撑

[原版 bead_pair](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/blend/foot_blend/bead_end.rs#L541) 按棱上已有的使用记录遍历，保留无限区域侧的两个面。改变两者次序就会调换不等的脚长。原对照夹具直接用 `FromFaces` 逆序装配侧墙，丢失了缝合时留下哪一条候选棱的信息。此前的 13 件差异均发生在这一步。

[本地有向线框拉伸](../../../components/turbo-shape/solid/construct/sweep-order.cc) 在投影到二维产生的舍入误差影响选择之前，使用原始直线和给定拉伸方向独立计算支撑次序。

1. [原版平面侧墙](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/primitive/primitive_creation/p1/primitives.rs#L1607) 从线端点恢复切向及长度。线段构造先单位化方向，再由有界直线构造函数归一化。保留此顺序，禁用收缩乘加，以免相邻投影距离的微小差异被消掉。
2. [原版缝合选择](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/heal/stitch/p1.rs#L424) 分别将两条候选棱投向对侧支撑面。按[直线对平面特例](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/curve/curve/p2.rs#L2750) 比较两个端点到有限平面矩形的最大投影距离，保留距离较小者。比如原组第 34 例，两个值约为 1.78e−15 和 3.34e−15 mm。这里仅决定脚长所属支撑，几何验收容差不变。
3. 距离相等时按[顶点投影](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/heal/stitch/p2.rs#L809) 和[插入次序](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/heal/stitch/p1.rs#L2559) 保留优先墙。投影到单位对角向量，等于当前最大值的键从末尾加入，其他同值键从前方插入。对于同一条直棱的相邻两面，保存遍历中的最大键即可比较该顺序。
4. 以每个剖面顶点一个比特记录是否需调换两个支撑，只有存在调换时才分配位图。原棱号、半边方向以及其他拾取查询保持不变。相同剖面的高度编辑共享首支撑记录。没有原始三维直线的 `FromFaces`、二维 `Region`、布尔结果仍沿用各自存储的棱使用次序。对这些输入无法仅凭合并后的空间坐标恢复上游缝合时的舍入差异。

## 逐件验证

[原版驱动](foot-reference.rs)开启固定版全部 `UpstreamFixes`，以布尔合并底板与立墙或拉伸六边形构造源实体，找最近物理棱，调用原版运算。未经过应用界面的拾取隐藏项和序列化往返。[本地驱动](../solid-foot-compare.cc)对线框使用公开的 `Extrude(profile, axis, distance)`，然后按点调用 `FootBlendBody`。两边分别从同一份几何输入计算，方向输出只用于事后核对。原有读入原版方向并重排侧面的对照方式已移除。

| 独立构造输入 | 组数 | 容差内 | 数值不同 | 拓扑不同 | 双拒绝 | 单侧拒绝 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 原夹具复跑，逆序装配侧面 | 156 | 104 | 13 | 1 | 38 | 0 |
| [有向线框拉伸和布尔源](foot-status.csv) | 156 | 117 | 0 | 1 | 38 | 0 |
| [改变起点、绕向、坐标系和夹角](foot-extra.csv) | 144 | 144 | 0 | 0 | 0 | 0 |

原组覆盖 25° 至 165°、轴向与倾斜放置、不等脚长、正负矢高、超过半圆的弧、两侧极限及非法选取。原有 13 件误配均消除。新增组使用四套坐标系、45°、90°、135°、两种绕向和全部六个起点，脚长 4 和 2、矢高 0.25。在 299 件原版有首支撑的输入上，首方向的最大距离为 4.01e−16。原组第 18 件选中凸边，双方均拒绝，原版未返回首方向。

- 顶点、边和面计数一致后，顶点一一匹配，每条边将 1/4、1/2、3/4 三个参数点作为一个整体，允许一次反向再与另一条尚未使用的边匹配。点距阈值 1e−8，面积和体积绝对误差阈值各 1e−7。261 件同拓扑结果的顶点、边采样、面积和体积最大误差分别小于 5.89e−12、4.89e−12、1.46e−11、5.01e−12。有限采样不能证明完整曲面逐点一致。
- [样本 14 的原始输出](foot-thin.txt)使用 0.001 和 5 的脚长、零矢高。原版检查返回有效，却只有 4 顶点、4 边和 2 面，所有输出顶点共面。面积 99.999999，体积 0.024999999。本地保持三角柱的 6 顶点、9 边、5 面，面积 100.015001，体积 0.025。此项保留为拓扑差异。
- 所有本地成功件另以三角形加有向弓形面积独立积分，最大面积或体积误差为 3.06e−11。驱动检查原体未变、闭流形、全量实体检查、三角化后每条有向边恰有一个反向邻边、历史提交与撤销重做后的壳身份，拒绝时检查不发布失败结果。本地另用含 72 个顶点的轮廓检查第 66 个顶点的两条等投影支撑、位图跨字存取、高度编辑后首支撑与等截面体积，以及不带原始三维线框的二维草图仍保持原顺序。表内数据来自 xmake Release 构建。串行和 TBB 的 300 项输出表逐字节相同。另用 ASan 和 UBSan 重放，最大误差仍在上述范围内，支撑次序和分类一致。单独编译驱动时，浮点收缩设置可能影响末位。

## 复测

从项目根执行。设置 `GLM` 指向 glm 的包含目录，`KERNEL` 为串行内核静态库，`SOLIDCRAFT` 为固定版完整检出。使用支持 Rust 2024 的工具链和 Python 3.10 或更高版本。Rust 只用于独立对照。

```sh
work=$(mktemp -d)
bench="$PWD/benchmark/turbo-shape"
kernel="$PWD/components/turbo-shape"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
  -I "$kernel" -isystem "$GLM" "$bench/solid-foot-compare.cc" \
  "$KERNEL" -o "$work/local"
(
  cd "$SOLIDCRAFT/solidcore" || exit 1
  CARGO_TARGET_DIR="$work/target" CARGO_PROFILE_DEV_DEBUG=0 CARGO_INCREMENTAL=0 \
    cargo build --locked -p solidcore-ops --lib -j 4
)
d="$work/target/debug"
rustc --edition=2024 -C debuginfo=0 -L dependency="$d/deps" \
  --extern solidcore_ops="$d/libsolidcore_ops.rlib" \
  --extern solidcore="$(find "$d/deps" -name 'libsolidcore-*.rlib' | head -1)" \
  "$bench/solid/foot-reference.rs" -o "$work/reference"
python3 -B "$bench/solid/foot-check.py" "$work/local" --solidcore "$work/reference" \
  --save "$work/foot" --csv "$work/status.csv"
python3 -B "$bench/solid/foot-check.py" "$work/local" --solidcore "$work/reference" \
  --extra --strict --save "$work/foot-extra" --csv "$work/extra.csv"
```

`--reuse "$work/foot"` 可以替代 `--solidcore` 复用独立参考流，先逐字校验同名前缀的 `.in`，再读取 `.sides` 与 `.ref`。本次输入的 SHA-256 为 `ccb3553b717817ebd87f70b4672d4bd5d5437e21ab0478753e03ba48eeaf7591`。新增组 SHA-256 为 `e3fc40833b128625639e300fb360c072c6951257c3b6b0f5ced4daa6ac93e022`。默认模式校验流、首支撑方向、实体和解析量测并列出分歧。追加 `--strict` 时任何一轮出现单侧拒绝、拓扑不符或量测越界都会返回非零。原组第 14 件仍会触发严格模式失败，新增组通过严格模式。
