# 圆柱、通孔、混合轮廓和嵌套壳复核

[逐件结果](mesh-round-results.csv) · [原版驱动](mesh-fit-reference.rs) · [本地验证](mesh-round-verify.cc) · [几何核对](mesh-round-check.py)

## 结果

固定 SolidCraft `2e34587e1c246dbce92b509ae07a7022344798c8`，独立运行 SolidCore 的网格重建。串行和 TBB 各通过 538 项分组断言，两次 C++20 驱动的原始输出与逐件 CSV 均逐字节相同。**64 项同向嵌套故意保留差异**。本次只核对正确性，未比较运行速度，也未对照 SMLib 的独立距离或分类接口。

| 组别 | 件数 | 结果 |
| --- | ---: | --- |
| 原始圆柱和通孔 | 128 | 64 件保留多边形，64 件采用周期壁，原来的 64 处面拆分计数差异已消除 |
| 正确反向的空腔和岛 | 64 | 每个壳的深度和合成体积均正确 |
| 同向两壳和三壳 | 64 | 18 件原版丢失内壳，46 件原版累加壳体积。本地全保留并按嵌套深度计算 |
| 圆化阈值 | 90 | 34 件多边形、42 件整圆、14 件只有孔圆化。阈值两侧的体积、面积和拓扑计数均符合预期 |
| 开槽、凹口、四分之一圆、半圆、孔板和短弧 | 192 | 原版与本地计数一致，体积和面积相对差在 1e−8 内 |

所有源顶点到返回面集的最大距离为 4.395 × 10⁻¹⁴ mm。另对每个源三角形的三边中点和重心投影到全部裁剪面，最大距离为 0.136297 mm，各自都在指定公差内。临界样本最大距离约为公差的 99.987%。

两端实体的顶点按坐标逐个唯一匹配，欧氏距离最大为 7.161 × 10⁻¹⁵ mm。原版仅返回外壳的 18 件只对外壳做此匹配，本地保留的内壳另查深度、面积与材料体积。106 件完整周期圆柱和管件还按原始顺序核对顶点相位，最大单坐标差为 7.348 × 10⁻¹⁶ mm。

逐件 CSV 对所有嵌套壳使用独立材料公式，对圆柱和管件按阈值分别使用圆盘或正多边形公式，对 192 件附加轮廓采用原版数值。相对误差峰值为面积 8.589 × 10⁻⁹、体积 1.555 × 10⁻¹⁵。以上均为实测样例，未得到任意输入的双向 Hausdorff 误差证明。

对 192 件附加轮廓，另用[轮廓解析公式](mesh-profile-check.py)分别核对两端面积和体积。开槽样本按返回顶点识别接缝处保留的直弦，再扣除相应弓形面积和弧长差。两项中的最大相对误差为本地 1.011 × 10⁻¹⁴、原版 8.589 × 10⁻⁹。这一项不要求每条接缝都被圆化。

## 扩展长槽与端盖回归

[扩展对照](mesh-round-profiles.csv)把六种轮廓、两侧公差从 16 轮扩大到 128 轮。1,536 件包含主表中的 192 件。SolidCore 与本地的拓扑计数一致，唯一匹配的顶点距离最大为 5.685 × 10⁻¹⁴ mm。面积与体积最大相对差为 8.589 × 10⁻⁹ 和 2.809 × 10⁻¹⁴。按实际保留的直弦验算，本地面积或体积最大相对差为 8.31 × 10⁻¹⁴。61 个长槽保留了短弦，与理想圆弧相比最大偏差为 0.1532%。

第 1,229 号长槽原先通过了拓扑与质量对照。独立投影时两个端盖共四次把圆心附近的采样点投到侧壁，距离误差为 2.5 mm。还原圆心后的轴向残差为 7.11 × 10⁻¹⁵ mm，归一化却把它放大到了一个半径。[直拉伸查询](../../../components/turbo-shape/solid/query/sweep-profile.cc)现在先把径向向量投到截面平面，轴向残差不再参与归一化。修复后该件最大采样距离为 0.012039 mm，低于 0.013242 mm 的公差。默认组另行重放这个长槽，保持原有 538 条输入编号不变。

扩展组源顶点最大距离为 3.471 × 10⁻¹³ mm，三角形中点与重心的最大距离为 0.057645 mm，逐件最大距离均不超过相应公差的 90.91%。串行、TBB 和 ASan 与 UBSan 联合插桩的输出均逐字节相同。macOS `leaks` 检查两种发布构建，各处理 1,536 件，输出摘要与常规运行相同，两个进程均报告 0 字节泄漏。这里只对照 SolidCore 重建和独立几何条件，未将查询函数标为通过 SMLib 验收。

## 根因

- SolidCore 的 `mesh_reconstruction/geometry.rs` 将完整圆记录成一条 2π 圆弧，`native.rs` 为其生成整张圆柱面。本地默认采用同一张周期面，保留一条经线的两次相反使用和上下两条整圆边。旧的半圆壁可通过 `RoundWalls::SPLIT` 获取。普通周期圆柱 V/E/F 为 2/3/3，通孔为 4/6/4。环形端面在欧拉示性数中扣除内环。
- 原版 `mesh_reconstruction/parts.rs` 的分解路径将各部分做布尔并，随后以 `4 × 轴对齐包围盒对角线² × 公差` 检查体积差。外壳体积与同向累计体积的差满足该条件时，18 件仅剩外壳。其余 46 件走分片表达。该分界逐件预测到 64 个同向样本，但不能据此推断任意模型的分解路径。
- 正多边形完整圆拟合以至少 12 点、相邻转角不超过 30°、弦高与数值余量之和不超过公差为必要条件。孔半径较小时可能只有孔满足。出现接缝附近的奇偶误判时，原因是两条弧分别计算同一个端点，相差一个浮点舍入单位。现使用同一拓扑顶点参与两条弧的半开区间判断。

## 验证边界

- 每个圆管测三个高度、每个高度 32 条径向射线。复核每条射线的交点数、半径、UV 回代、孔壁法向和材料内外，最大位置误差 7.458 × 10⁻¹⁵ mm。额外检验倾斜的周期与分片圆管。锥面及非正交拉伸不允许误识别为受支持的直壁。
- 混合直壁查询只接受能够核对上下两层顶点、平移控制点、帽面、直线和有理圆弧的封闭直拉伸。每个圆弧分段不超过四分之一圈，支持多跨和缝合的完整圆孔。新路径只扩展 `ClosestToPoint` 和 `Classify` 及其共享定位入口。每张曲壁取 15 个参数位置，以真实曲面法向两侧各 0.001 mm 验证分类和单面最近点。显式分片与默认模式分别测试。任意自由曲面、斜拉伸及未知裁剪没有据此加入支持。
- 曲面实体的 `Body::Triangles()` 按原设计可为空，显示用 `Triangulate`。以 0.005 mm 构造显示网格，逐三角形复核非退化、面索引、焊后反向配边、每个顶点单扇、每壳单连通分量和 Euler 特征，独立积分与 BRep 相比的最大体积相对差为 0.286%。

## 重放

`CORE` 为由固定版 Rust 构建的 `mesh-fit-reference.rs` 可执行文件，`SERIAL` 和 `PARALLEL` 分别为串行和 TBB 模式的 C++ 内核静态库，`GLM` 为头文件根目录，`TBB` 为 oneTBB 安装目录，`WORK` 为临时目录。从仓库根目录运行。

```sh
bench=benchmark/turbo-shape/solid
set -- -std=c++20 -O3 -DNDEBUG -DGLM_ENABLE_EXPERIMENTAL -DTS_HAS_SOLID=1 \
    -DEIGEN_DONT_PARALLELIZE=1 -I. -Icomponents/turbo-shape -isystem "$GLM" \
    -Wall -Wextra -Werror "$bench/mesh-round-verify.cc"
clang++ "$@" -DTS_SERIAL=1 "$SERIAL" -o "$WORK/serial"
clang++ "$@" -DCOMMON_HAS_ONETBB -isystem "$TBB/include" common/threading/parallel.cc \
    "$PARALLEL" -L"$TBB/lib" -Wl,-rpath,"$TBB/lib" -ltbb -o "$WORK/tbb"
python3 -B "$bench/mesh-round-check.py" "$CORE" "$WORK/serial" "$WORK/round.ref" \
    --csv "$WORK/serial.csv"
python3 -B "$bench/mesh-round-check.py" "$WORK/round.ref" "$WORK/tbb" --csv "$WORK/tbb.csv"
cmp "$WORK/serial.csv" "$WORK/tbb.csv"
cmp "$WORK/serial.csv" "$bench/mesh-round-results.csv"
python3 -B "$bench/mesh-round-check.py" "$CORE" "$WORK/serial" "$WORK/profiles.ref" \
    --profiles 128 --jobs 8 --csv "$WORK/profiles.csv"
python3 -B "$bench/mesh-round-check.py" "$WORK/profiles.ref" "$WORK/tbb" \
    --profiles 128 --csv "$WORK/profiles-tbb.csv"
cmp "$WORK/profiles.csv" "$WORK/profiles-tbb.csv"
cmp "$WORK/profiles.csv" "$bench/mesh-round-profiles.csv"
```

驱动支持 `--base` 复跑最初 256 件，`--round-only` 复跑前 346 件。切换集合时需重新生成对应的原版记录。

| 数据 | SHA-256 |
| --- | --- |
| 538 件输入 | `0b476ed72c565b7e8db1c0b95a25a78363dce5b3bc795167339eae957af18c3c` |
| 原版输出 | `c6d5083b907c9dac2c934f2cc2a0efc8db9d1d2719ee5fc5421b7107f843dbf7` |
| 串行与 TBB 原始输出 | `25d74ef80aa68d19d01f6c1933ce39115aaf2ee2b58c75f1f53e504fddb6e87a` |
| 逐件 CSV | `956de13c5439aac252f8fff94912f702b05d3bd814cc8aa2ad715f2dc6d01016` |
| 1,536 件输入 | `dad5233d228c6646c327ba64209e6ff322d18228f8cfd6aac62f9d17bb2c44c5` |
| 扩展组原版输出 | `9f525c89fa0aa11cee02bbc3cf157139c98ba67d04dd0708683ebac5a97f27f0` |
| 扩展组本地输出 | `ac0382d9d73a3c936030eca6f599db00de3f8ea7c775a0cb4735ccea52b274af` |
| 扩展组 CSV | `ffaabeefed3be2b6dc0860e93d323717641d6bc87a70bf5c3db3742f567b4d3c` |
