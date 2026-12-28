# 三边圆角的 NVIDIA 对照

[FilletG2Corners](../../../components/turbo-shape/solid/held/curvature-corner.cc) 支持轴对齐长方体上同一顶点的三条边。允许指定顶点退让距离，默认值为半径的 1.5 倍。重复指定同一顶点时取最后的值。没有三边汇合时，按截面类型调用普通圆角或五次截面圆角。多处汇合、混合选边、非长方体的三边汇合、未完整选中的高价顶点暂不支持。对未通过曲面或壳体验收的输入返回空值，保留原始实体。

**这一版只实现 NVIDIA 的六片补角。SolidCraft 额外的单片曲率匹配仍缺失，不能据此宣称整个角部达到 G2 连续。**

## 计算路径

- [SolidCraft 的原始路由](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend.rs#L898)负责选边、识别汇合点与匹配退让位置。按 [NVIDIA 的有向边选择](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletGeom.cpp#L3315)计算停止位置，部分棱从另一端量起。不同角点不能只镜像同一个结果。
- 原生测试直接调用 `SmFilletExecutive`，选择 `SM_FSG_CIRCULAR` 或 `SM_FSG_BLEND_CURVE`，使用常半径、默认缩放 1 和连续阶数 1 或 2。执行 `CreateFilletCorners`、`SetSetBackDist`、`DoFilleting` 后检查 `IsManifoldSolid` 并以精度参数 `1e-9` 调用 `ComputePreciseProperties`。不把测试输出回填给产品。
- [NVIDIA 的角部构造](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletCorner.cpp#L1955)通过 [N_FillNSidedHole](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfAdv.cpp#L18585)闭合三条截面和三条平面过渡曲线。每条边界从中点拆开，向公共中心构造径向曲线，按横向一阶导数约束和混合导数修正得到六张 Coons 曲面。圆弧对应双四次补片，五次法截面对应双六次补片。插结点后两端区间长度均按新区间计算，避免单段曲线仅在一端加结点时另一端仍沿用旧导数缩放。
- [SolidCraft 的附加处理](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/corner_g2.rs#L1)保留开口，再用 `MatchedFill` 拟合一张双三次高度场修剪面，最后缝合。其曲率阈值为 `0.005 / radius`。两者的拓扑、曲率约束和输出体积不能混为同一基线。

## 60 次同输入对照

[输入与比较程序](g2-corner-compare.py)按角点位号覆盖 60 × 40 × 20 长方体的八个角，再变化尺寸、半径和退让距离。位号的低三位分别选择 X、Y、Z 的上界。每例用两种截面各计算一次。下表把原生实体与本地实体逐一比较，长度单位为 mm。面积与体积的相对误差按原生值归一化。所有统计均取最大绝对偏差。

| 截面 | 原生闭合 | 本地闭合 | 共同拒绝 | 体积相对差 | 面积相对差 | 顶点距离 | 已验收补片采样距离 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 有理二次圆弧 | 26 | 20 | 4 | 9.495e-9 | 1.509e-8 | 1.387e-5 | 3.953e-5 |
| 五次曲率连续截面 | 26 | 20 | 4 | 9.605e-8 | 4.371e-8 | 1.387e-5 | 1.387e-5 |

40 个双边成功的实体均有 23 顶点、36 棱、15 面，包含三张滚动面和六张补片。本地均通过 `IsClosedManifold`、`Check(ALL)` 和正体积检查。双方在退让距离 4 或 20、半径 5、角点 1 或 3 的八例中均拒绝。没有出现原生失败而本地返回实体的案例。

另有 12 例原生接受、本地拒绝。它们均为 60 × 40 × 20、半径 5、退让 7.5 的角点 0、2、4、5、6、7，分别采用两种截面。角点 0、2 未通过相邻面的分离证明，其余四个角未通过曲面包围与定向检查。这些拒绝没有证明几何一定自交。对照程序另取 [CornerSurfaces](../../../components/turbo-shape/solid/blend/setback-box.cc) 的中间支撑作诊断，未把中间面计为实体。

每张补片使用 9 × 9 规则采样，允许交换 UV 和各轴反向，六张补片一一配对。将上述 12 例也计入后，52 组共 312 张补片、25,272 个采样位置，最大偏差 7.412e-5。207 对控制网具有相同尺寸，其中 197 对的归一化结点最大差不超过 1e-6，这 197 对的齐次控制点最大距离 1.606e-5。其余 105 对控制网尺寸不同，另 10 对虽然尺寸相同但结点分布不同。全部同尺寸网格直接按序比较时，结点最大差 0.067227，控制点最大距离 1.80936。有限采样和外形接近均不足以证明参数或算法逐位一致。

### 接缝曲率

以位号 1、60 × 40 × 20、半径 5、退让 7.5 的五次截面为例，原生体积 47545.49956558817，本地 47545.500759822。对六张补片的 12 条外侧半边各取局部参数 0.35、0.5、0.65。用一、二阶偏导算出切平面内垂直边界方向的法曲率。相邻支撑为平面或沿直线拉伸的滚动面，这个方向上的法曲率为零。原生和本地补片侧测得的最大绝对值分别为 32.57163 和 32.57170 mm⁻¹，明显超过上述 0.001 mm⁻¹ 的匹配阈值。因此五次截面不保证 NVIDIA 的补角本身达到 G2。

## 复测

[本地驱动](../solid-g2-corner-compare.cc)无参数运行时额外检查默认退让、覆盖顺序、单边回退、取消、无效选择和原体不变。对一组双截面样例，焊接 0.05 弦差的显示网格，检查顶点扇、正向体积和非邻接三角形的分离。还覆盖正、反向近重合结点及窄区间尖峰。仿射认证中的临时片段保留独立区间，返回的参数映射仍只有两个端点。

从仓库根目录运行。环境变量 `NV` 指向上述固定提交的 `source/SMLib`，`SMLIB` 指向同一版本的原生静态库，`LOCAL` 指向编译后的 `ts-solid-g2-corner-compare`。

```sh
B=benchmark/turbo-shape/solid
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -w -I "$NV/inc" \
  "$B/g2-corner-smlib.cc" "$SMLIB" -o "$TMPDIR/g2-corner-smlib"
"$LOCAL"
python3 "$B/g2-corner-compare.py" "$LOCAL" --native "$TMPDIR/g2-corner-smlib"
```

默认回归检查要求 52 组原生成功、全部 312 张补片可测、至少 40 个有效本地实体且没有误接。顶点、补片采样和近同结点控制网的距离上限为 1e-4，面积与体积相对差上限为 1e-6。`--strict` 额外要求每一组原生成功都有通过验收的本地实体，当前仍失败。已有固定的完整原生输出时可用 `--reference FILE` 替换 `--native BIN`，程序会核验 SHA-256。
