# 逐面拼装对照

`HeldKernel::Assemble` 部分实现 SolidCraft `Modelling.assemble`。这里的拼装是编辑一个实体的面和共用边后重建边界表示。多零件装配仍使用 `solid/asm`。原版基线为 `2e34587e1c246dbce92b509ae07a7022344798c8`，实际输出见[对照结果](results/release/assemble-checks.json)。

## 使用

在 `XOS::TS::Solid` 内，以下示例沿对角线切开方盒的第一个面。原面保持第一个三角形，另一个作为新面加入，公用对角线方向相反。两片的原始面号相同，因此历史将它们标为分裂。

```cpp
const auto source = HeldKernel::Hold(Box({4., 3., 2.}));
if (!source) {
    return false;
}
auto edit = BodyAssembly::FromRecord(source->Export());
if (!edit) {
    return false;
}

auto second = edit->faces_[0].value();
const auto ring = second.loops_[0];
const auto edge = edit->Line(edit->Ends(ring[0])->x, edit->Ends(ring[2])->x);
if (!edge) {
    return false;
}
edit->faces_[0]->loops_[0] = {ring[0], ring[1], {*edge, false}};
second.loops_[0] = {ring[2], ring[3], {*edge, true}};
edit->faces_.push_back(std::move(second));

using Change = AssemblyFaceHistory::Change;
std::vector<AssemblyFaceHistory> origins;
for (std::uint32_t i = 0; i < 6; ++i) {
    origins.push_back({{{AssemblyOrigin::Kind::FACE, i}}, Change::KEPT});
}
origins.push_back({{{AssemblyOrigin::Kind::FACE, 0}}, Change::MODIFIED});
const auto result = HeldKernel::Assemble(*edit, &*source, origins);
return result && result->history_ && result->body_.Native().Shell().IsClosedManifold();
```

- 无需历史时使用 `HeldKernel::Assemble(*edit)`。清空一个 `faces_[i]` 选项即删除该面，其他槽位继续有效。显式索引表 `faces_` 从编辑槽位指向输出面，`edges_` 和 `vertices_` 从输出实体指回编辑槽位。未引用的边和顶点不会进入结果。
- 传入源实体时，历史按编辑顺序提供，跳过已删除面。数量不足则拒绝拼装，多余条目忽略。按原版规则，来源索引越界时仍返回正确的实体并丢弃该次历史。保留边优先使用直接来源，`Piece` 传递替换边的根来源。完全新建的边仅在两侧均有来源且来源互不重叠时记录交会。分割一张面的内部分割线没有交会来源。
- 环从实体外侧观察，外环逆时针，内环顺时针。`given_` 保存按边正方向排列的两端参数。新边可不填，内核只为缺少参数的直边计算平面逆映射。主动移动顶点后，须同时更新或清除相关旧参数。新范围包含原有参数框与当前环。原支撑面自然法向向内时，本地外向支撑反转 V 轴和 V 坐标，`natural_out_` 及 `domains_` 保留原方向和参数范围。
- 只支持单一闭合平面壳、参数区间 [0, 1] 的线段、连续线性修剪和单输入来源。现有记录不传递独立曲线定义、逐边公差、放置公差标志、顶点环、线壳、缝合边、多区域或曲面拼装。采样盒体的顶点公差逐项比较。结果不承诺兼容任意未测试的公差或非规范记录。

## 实测

从固定版原始 `make_box` 创建 32 个位置和尺寸不同的盒体。原生驱动写出每个盒体的 `SCBREP05` 记录，C++ 使用同一输入。两边分别执行 16 种编辑。每条成功记录比较面槽映射、边来源编号、全部顶点坐标和顶点公差、边的正向端点、自然方向、UV 范围、环内边序与方向、每个线性修剪的起点、面历史、边的两侧面和来源。数值按 binary64 位模式比较，正负零等同。本地单独要求完整几何检查、闭合流形、体积符合编辑预期以及原始快照不变。体积误差上限为 `1e-11 * max(1, expected)`。

| 编辑 | 每个盒体的要求 |
|---|---|
| 不改动、清除全部修剪、移走首面后重加 | 保持形状，按首次出现重排编号 |
| 面沿对角线拆分、替换边、边中点拆分 | 保持形状，匹配分裂或传递的来源 |
| 翻转自然支撑、整体缩放两倍 | 匹配原始域和方向，放大后的体积为原来的八倍 |
| 交会来源、无效来源、冗余来源、混合来源、无历史 | 匹配来源列表、缺失历史或忽略多余条目 |
| 来源不足、删除面后留下开口、边越界 | 共同拒绝 |

三套程序各对照 512 组，其中 416 组成功，96 组共同拒绝。另由本地程序独立检查带两个贯穿孔的拉伸体积为 226，重算孔环参数后仍可通过，并检查编号映射、无效坐标、零长线、失效修剪、第三次使用同一条边、空环、退化支撑、曲面拒绝与取消。此批次验证了串行、oneTBB 构建以及全量 ASan 和 UBSan，未测量速度。内核没有引入新的并行依赖。

## 原版边界与复测

驱动校验固定版十个文件的 Git 对象 ID。直接使用原版的 `Assembly`、`Finish`、`body_with_history`、`Modelling.assemble`、`pieces_of`、`meeting`、`attach`、`from_record` 和历史检查，链接原版 SolidCore 的规范化、线性修剪和记录验证。外围 `Body` 只保留记录、来源和访问器，略去界面、后端调度、日志和延迟求值。此层没有对应的 SMLib 装配历史协议。没有在本测试中直接比较 SMLib 二进制结果。

将 `SC` 指向上述提交的完整源码，`SUITE` 指向本文档目录，`OUT` 指向独立的临时目录。将 `benchmark/turbo-shape/solid-assemble-compare.cc` 分别与三种配置的内核链接。

```bash
set -e
python3 -B "$SUITE/assemble-checks.py" prepare "$SC" "$OUT/native"
export CARGO_TARGET_DIR="$OUT/target" CARGO_PROFILE_DEV_DEBUG=0 CARGO_INCREMENTAL=0
cargo build --locked --manifest-path "$SC/solidcore/Cargo.toml" \
    -p solidcore-ops -p solidcore-record -p thiserror
D="$CARGO_TARGET_DIR/debug"
rustc --edition=2024 "$OUT/native/main.rs" -L dependency="$D/deps" \
    --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
    --extern solidcore_record="$D/libsolidcore_record.rlib" \
    --extern thiserror="$D/libthiserror.rlib" \
    --extern cad_geom="$(find "$D/deps" -name 'libcad_geom-*.rlib' | head -1)" \
    -o "$OUT/assemble-native"
python3 -B "$SUITE/assemble-checks.py" compare \
    --reference "$OUT/assemble-native" --serial "$OUT/assemble-compare-serial" \
    --tbb "$OUT/assemble-compare-tbb" --sanitized "$OUT/assemble-compare-sanitized" \
    --output "$OUT/assemble-checks.json"
```
