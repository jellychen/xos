# 切线连续选边

[接口示例](../../../components/turbo-shape/doc/solid/guide.md) · [对照程序](chains.py) · [归档结果](results/release/chains.json) · [SMLib 参考进程](smlib-operations.cc)

## 单边起步

以 [SmEdge::FindTangentEdgeString](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmEdge.cpp) 的实际输出为准。固定种子 347291 生成 1,024 个长方体，轮换三个轴向，在一到四条平行边上分别倒圆。种子 916438 控制选边顺序。对每个结果的所有边用 0.5 度阈值查询。

外部进程分别生成边号。按两个空间端点逐分量在 1e-7 内唯一匹配，核对映射为双射，最大端点差 1.081e-12。先将起始边对齐到本地正向。若起始边方向相反，则反转整条链并翻转各边方向。闭环循环移位至起始边，开链保留首尾。检查首尾相接、没有重复边、所有边号和方向逐项相等。

19,968 次查询全部匹配，共 82,096 个有向边记录。11,946 次扩展至多条边，最长 8 条。这里的完全相同只指上述对齐后的离散序列。端点坐标未逐位匹配。任意样条、角度临界值和多条可选分支的次序仍待原库对照。

## 持有实体的扩展选边

[SolidCore 对照进程](blend-reference.rs)使用相同实体和单边起点。19,968 次的边集合相同，15,975 次顺序相同，3,993 次顺序不同。此接口保留多起点、跳过边和折痕终止选项，不能据此认定全部参数与原库一致。[本地固定回归](../solid-operation-compare.cc)另测重复起点、跳过中间边、反向遍历、闭合圆边、无效编号和角度。

串行、TBB、ASan/UBSan 三种构建的本地输出相同。macOS leaks 在本轮串行进程退出时报告 0 字节泄漏。

## 复测

按[构建说明](README.md)准备三个进程。可再次传入 `--replay` 指定启用地址和未定义行为检查的构建。

```sh
python3 -B "$SUITE/chains.py" "$OUT/operation-serial" "$OUT/smlib-operations" \
    "$OUT/operation-reference" "$OUT/chains.json" --replay "$OUT/operation-tbb"
```
