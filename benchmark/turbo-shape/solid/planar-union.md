# 平面区域联合三角化

[TriangulateUnion](../../../components/turbo-shape/solid/tessellation/planar-union.h) · [原版驱动](union-reference.rs) · [本地驱动](../solid-union-compare.cc) · [对照程序](planar-union.py) · [结果](results/release/planar-union.json)

对照 SolidCraft 固定提交 `2e34587e` 的 `solidcore_tess::triangulate_union`。本地使用已有约束三角化，先拆分交叉与共边，再按原环对每个连通区域判定材料归属。输出逆时针三角片。原始顶点顺序保留，闭合重复点省略，实际使用的交点追加到点表。Rust 参考程序仅参与测试。

输入涵盖闭合重复点、重叠、整条共边、部分共边、反向重复、分离区域、孔和嵌套、斜边交叉、点接触及非法环。串行、TBB 和检测构建的输出摘要相同。

| 比较项目 | 样本 |
| --- | ---: |
| 全部输入 | 12,005 |
| 两端都成功，面积差不超过 5e-10，定向边界端点距离不超过 1e-12，三角片数相同 | 11,000 |
| 其中定向边界坐标完全相同 | 10,419 |
| 其中无视三角片顺序和片内点序的三角形坐标集合完全相同 | 9,419 |
| 其中完整顶点表相同 | 8,313 |
| 顶点和三角形编号及顺序都相同 | 0 |
| 原版接受点接触夹点，本地拒绝 | 1,000 |
| 共同拒绝 | 5 |

点接触会让一个顶点具有多个边界出向半边，本地返回拓扑错误。三角形选择、输出顺序和部分交点的末位仍有差异。此接口记为部分对应，未计入 SMLib 逐位一致项。平面填充的验证范围不包含三维闭合壳。

按[构建说明](README.md)生成两个驱动后复测。

```bash
cd "$SUITE"
for mode in serial tbb; do
    python3 -B planar-union.py "$OUT/union-reference" "$OUT/union-$mode" "$OUT/union-$mode.json"
done
```
