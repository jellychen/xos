# 圆角消边对照

[直接入口](../../../components/turbo-shape/solid/blend/removing.h)与[持有体入口](../../../components/turbo-shape/solid/held/removing-fillet.cc)共用一次实体求解。当前完成轴向长方体的一种跨面消边。**原版 NVIDIA 标准圆角的 5 个成功样本中有 3 个数值差异。SolidCore 扩展的 303 个实际消边样本都通过当前几何量测。** 两者分开登记。尚不能据此判定完整的 SolidCraft 算子已对齐。

例如 40 × 15 × 25 的箱体按下列顺序拾取，取 R17。中间的长边圆角跨过 15 宽的底面，两端原有横边消失。返回的两个点依然是第一个和第三个输入点，顺序保持不变。

```cpp
using namespace XOS::TS::Solid;
using P = glm::dvec3;
const auto stock = Box({40., 15., 25.});
const std::array picks{P(40., 7.5, 0.), P(20., 0., 0.), P(0., 7.5, 0.)};
auto result = FilletRemoving(stock, picks, 17.);
```

## 参考与边界

- 标准几何采用固定 [NVIDIA USD BRep 3fd5b95](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 的 `SmFilletExecutive`。独立[原库驱动](removing-smlib.cc)一次提交所有选边，记录返回码、拓扑、顶点和质量量测。原库没有这个版本的 `SetOverflowFirst`、删除标志和四种转角偏好接口，删除标志记作 `unknown`。此项未将 Rust 输出替代 NVIDIA 的验收值。
- [SolidCraft 的 HeldKernel](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/held.rs#L989-L1001) 与 [Modelling](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/modelling.rs#L409) 都返回实体和被完全吞掉的拾取点。其 [WR-634 源码说明](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-blend/src/blend/fillet_executive/session/overflow_first.rs#L1-L23) 指向 tangency-labs/smlib 的 241f7ba 扩展。[独立 Rust 驱动](removing-reference.rs)实际跑固定提交的 `solidcore_ops::blend::blend_ordered`，打开 `UpstreamFixes::NAMES`，按初始实体边序拾取。测试范围到该运算层，未跑应用层失败重试或完整编辑历史。
- 原版 [overflow_first](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/blend.rs#L2270-L2450) 标记原边，在回滚探针中分类，合并互相约束的端部与斜接组，先构造越界圆角，再按仍存活的带标记片段重建下一批。只将没有剩余片段的原拾取报告为消失。[原拾取映射](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend_smlib.rs#L34-L36) 保留用户传入的位置。

## 本地实现

[消边构造](../../../components/turbo-shape/solid/blend/removing.cc)先识别完整轴向长方体，将拾取解析为互异的原始物理边。对互相垂直的两支撑面，用半径与支撑宽度直接判断哪条接触线越界。多选时只接受一条越界长边，余下拾取必须都沿被吞掉底面的宽度方向，且两个端点都在该面上。这样的横边没有任何需要二次加工的残段。全部未越界的常规选边仍交给原有圆角构造。

设支撑宽度为 w，圆角半径为 R，越界量 Δ = R − w，d = √((R − Δ)(R + Δ))。多边操作使用 RollPast，第一条接触线高度为 R，另一条与远墙的交线高度用 Δ² / (R + d) 计算。单边 KeepEdges 另按 [fillet_outline::decide](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-blend/src/blend/fillet_outline.rs#L329-L396) 检查球面离旧边是否超过 1e−5。需要保边时，第一条接触线改到 d，截面通过旧边。多选接触线越界使用默认区域公差和四倍拟合公差之和，边界样本见 405 至 424。以圆柱截面实际构造两条共用圆弧、侧面和端面，接触线落在顶端时省去零宽侧面。

复杂实体、多个相互耦合的越界边、残留片段需要第二轮加工、显式 Swept、未知规则、非有限参数和取消请求都可返回空值。当前未实现常规转角规则间的全部差异。空结果不发布半成品。原实体保持不变。

## 结果

[434 组逐件记录](removing-status.csv)覆盖 12 条长边方向与位置、两侧宽度关系、四种转角请求、拾取顺序、临界半径、保边与跨面切换。输入列依次是三边长、半径、转角枚举、拾取个数和各点坐标。删除列从左到右与原拾取顺序一致。

| 对照层 | 量测逐位一致 | 容差内 | 双成功有差异 | 双拒绝 | 仅对照拒绝 | 仅本地拒绝 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| NVIDIA 标准倒圆 | 0 | 2 | 3 | 113 | 316 | 0 |
| SolidCore WR-634 | 2 | 318 | 1 | 113 | 0 | 0 |

- 双方成功时要求有效闭壳、顶点边面计数一致，逐个消耗最近顶点完成一一配对，最大顶点距离 ≤ 1e−8，面积与体积绝对差各 ≤ 1e−7。扩展要求删除位串也一致。逐位只计配对后的顶点坐标和质量量测，不代表曲面控制网、全体法向或存档逐位一致。双拒绝单独列出。
- NVIDIA 的 429 次拒绝均为 1001。成功样本 384、387 在容差内。385 和 386 的最大顶点差低于 8e−15，面积差分别为 1.37e−5、2.90e−5，体积差分别为 1.51e−5、3.01e−5。390 在 R15.000001 时沿远墙端部差 1.00e−6，面积差 7.50e−6。以上标准几何仍有偏差。
- SolidCore 与本地共同成功 321 件，其中 303 件有真实删除，全部删除位串一致。实际删除子集的最大顶点距离 2.77e−11，最大面积差 7.21e−9，最大体积差 7.46e−9。单边 390 的远墙顶点差 1.00e−6，面积差 2.00e−5，已保留。样本 398 共删两条横边，8 顶点、12 边、6 面，体积 12522.3465695232。样本 431 与 432 覆盖 KeepEdges 切换。
- [本地驱动](../solid-removing-compare.cc)分别验证直接与持有体路径，检查原体不变、全量实体检查、闭流形、报告中的原边中点已离开实体边界线、三角化后焊接索引每条有向边只有一条反向边，每个成功件再经 BodyHistory 提交、撤销、错误提交、重做，检查原体与成品快照的底层壳身份。另测重复拾取、残段拒绝和取消。串行、TBB 发布版与全库 ASan 和 UBSan 插桩版重新运行 434 组，三个本地原始输出的 SHA-256 均为 `384e93baf41eff8be70d8e8d9c0113d5cdea00f274b0b5920ad24c39b1358e64`。macOS `leaks` 对两个发布版的消边自测均报告 0 泄漏。

## 复测

从仓库根执行。设置 `GLM` 为包含 glm 的目录、`KERNEL` 为本地串行静态库、`SMLIB` 为上述固定 NVIDIA 版的 source/SMLib、`SM_ARCHIVE` 为相同版本关闭浮点融合的原版静态库、`SOLIDCRAFT` 为上述固定提交的独立检出。Rust 只用于测试，产品无需外部 CAD 库。

```sh
work=$(mktemp -d)
bench="$PWD/benchmark/turbo-shape"
kernel="$PWD/components/turbo-shape"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
  -I "$kernel" -isystem "$GLM" "$bench/solid-removing-compare.cc" \
  "$kernel/solid/blend/removing.cc" "$kernel/solid/held/removing-fillet.cc" \
  "$KERNEL" -o "$work/local"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$SMLIB/inc" \
  "$bench/solid/removing-smlib.cc" "$SM_ARCHIVE" -o "$work/native"
(
  cd "$SOLIDCRAFT/solidcore" || exit 1
  CARGO_TARGET_DIR="$work/target" CARGO_PROFILE_DEV_DEBUG=0 CARGO_INCREMENTAL=0 \
    cargo build --locked -p solidcore-ops --lib -j 4
)
d="$work/target/debug"
rustc --edition=2024 -C debuginfo=0 -L dependency="$d/deps" \
  --extern solidcore_ops="$d/libsolidcore_ops.rlib" \
  --extern solidcore="$(find "$d/deps" -name 'libsolidcore-*.rlib' | head -1)" \
  "$bench/solid/removing-reference.rs" -o "$work/core"
python3 -B "$bench/solid/removing-check.py" "$work/local" \
  --smlib "$work/native" --solidcore "$work/core" --csv "$work/status.csv"
```

默认模式输出所有差异，驱动失败、输入流不完整、几何安全校验失败会返回非零。追加 `--strict` 后只要任一参考和本地接受状态不同或双成功量测超限就返回非零，当前预期失败。已有参考流时可用 `--reuse 文件前缀` 代替两个参考可执行程序选项，脚本校验同名前缀的 `.in` 逐字一致，然后读取 NVIDIA 的 `.nv` 与 SolidCore 的 `.ref`。本次 434 行输入的 SHA-256 为 `46f361cd733ae39596c3d09b3ae8ca97a83830310051ec04eb0c2d3bcb2763cf`。
