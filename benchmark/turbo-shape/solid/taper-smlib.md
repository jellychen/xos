# 变宽台阶上的变半径圆角

[原生夹具](taper-smlib.cc)调用 NVIDIA SMLib `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5`。输入按 [SolidCraft 的 ledge](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend_variable.rs#L554) 构造。固定宽端 20 mm，另一端宽度记为 `y`。两次 `CreateLinearSweep` 沿 Z 方向生成高 15 mm 的台板和从 −15 到 30 mm 的后墙。`SmMerge::ManifoldBoolean(SM_BO_UNION)` 将两块实体合并。用解析体积 `42000 − 600y` 独立检查合并后的输入。

选边点为 `(20, 0, 15)`。按原边起点选择半径方向，三次样条有 11 个单位权重控制点，节点为四个零、1/8 至 7/8、四个一。每行依次给出窄端宽度、请求半径、由 SolidCraft 返回的起点 X 和 11 个原始控制半径。原生求解器只接收该行的实际半径曲线，请求半径用于标识输入。SMLib 用 `SM_FSG_CIRCULAR` 和 `SM_FS_VARIABLE_RADIUS` 运行 `SmFilletExecutive::DoFillet`。前后分别调用 `IsManifoldSolid` 和 `ComputePreciseProperties`，指定参数 `1e-9`。

## 原生实测

原生 64 个不同输入全部通过两次流形检查和属性查询。初始体积相对解析式的最大绝对差为 1.46×10⁻¹¹ mm³。所有成品体积为正，移除量为 25.9596854829 至 865.7867511361 mm³。

| 数据 | 输入 | 圆角后 |
| --- | ---: | ---: |
| 64 例共同的顶点、边、面数 | 16 / 24 / 10 | 18 / 27 / 11 |
| 第 2 例面积，mm² | 8155.9027319676788 | 8103.046950294548 |
| 第 2 例体积，mm³ | 40800 | 40726.032784507493 |

第 2 例为原始的 2 mm 窄端，半径请求为 3 mm。下列命令在该文档所在目录运行。令 `NV` 指向 NVIDIA 源树的 `source/SMLib`，`SMLIB` 指向同一提交编译的静态库。

```sh
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$NV/inc" \
  -w taper-smlib.cc "$SMLIB" -o "$TMPDIR/taper-smlib"
echo "2 3 0 3 3 3 3 3 3 3 3 3 2.4749908447265625 1.7999999999999998" |
  "$TMPDIR/taper-smlib"
"$TMPDIR/taper-smlib" < rules.txt > taper-native-results.txt
```

批量用例编号 `i = 1…64`，窄端为 `1 + (i % 8) / 2`。第 2 例的请求值固定为 3，其余为 `y + 0.25 + floor(i / 8)`。`rules.txt` 是固定提交 `2e34587e` 的 `taper` 逐次输出的 64 行控制数据。输出的第 18 和 19 列为面积和体积。

| 本轮文本 | SHA-256 |
| --- | --- |
| 64 行半径输入 | `28501ff9cf0bf94705ea30b026df1300c1c6f2a89ab3f6ee12256e9282508334` |
| 64 行 NVIDIA 结果 | `5c5b8bdff8f724251ec409dbb87a8d4be848cde6ca8034b534f4d44d2ca51b8c` |

[本地与原版对照](round-checks.md)记录半径、拓扑和成品差异。本页只记录原生 SMLib 的输出。夹具没有测量两实现之间的曲面偏差、双向距离、时间或内存。
