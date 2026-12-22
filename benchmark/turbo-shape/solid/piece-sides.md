# 多平面切割和子面判侧

[测试报告](results/release/piece-sides.json)记录两项独立对照。两个测试都用串行和 TBB 构建各跑一次完整输入。对照程序独立链接参考库，产品代码无需这些库。

## 对照范围

- [SMLib 面内点](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFace.cpp#L1171)先固定 V，再固定 U。每个方向试 20 条线，参数为 j/21。在中点属于面内部的首个区间取 45% 位置。[本地实现](../../../components/turbo-shape/solid/query/internal-point.cc)对长方体复用原生参数轴和比例，跳过边界扫描。一般平面借助裁剪边求区间，再检查实际返回点。没有完整参数域或无法确认内部时返回空值。
- [面内点程序](../solid-piece-compare.cc)生成 2,048 个从原点开始的轴对齐长方体，前一半尺寸为 1/64 的整数倍，后一半用非二进制分母。各盒按世界坐标排序，12,288 个内部点的 36,864 个双精度分量使用 17 位有效数字往返表示，输出完全相同。未验证平移、旋转、一般裁剪或曲面参数化后的逐位一致性。
- [SolidCore 切割](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/split.rs#L283)每轮继续切割选中面的所有后代。[Rust 参考程序](piece-reference.rs)与[本地测试](../solid-split-test.cc)对 1,024 个长方体各切两次，一半为平行平面，一半为正交平面，各有两种工具次序。结果共 15,360 个子面。逐例比较顶点数、边数、排序后的新增面数以及逐面排序的顶点集合。网格坐标单位为 1/32，本地额外检查离格误差。顶点集合不包含环绕方向，双方另检闭合流形、体积和面积。本地逐一核对子面范围、归属平面和无遗漏无重复。
- [判侧语义](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/splitface.rs#L597)由工具到内部点的最近支撑面法向偏移决定。两个平面共 30,720 项判侧与 Rust 结果中子面顶点独立推导的符号相同。没有直接调用 Rust 高层 `split_piece_sides`。只对已经完整切开的子面使用该查询。
- 本地专项还检查单面重复切割、斜切、工具落空、后续失败时原体不变、重复和缺失面号、容差带、管孔内外侧、窄环形端面、顺逆向圆、闭合多边形、开放直线、三次曲线及斜向投影。ASan 和 UBSan 下专项及已有实体、曲面测试通过。macOS leaks 检查串行专项报告 0 字节泄漏，受调试权限限制。
- 压印支持直边平面闭壳与可延伸成平面的工具。判侧可用平面、实体支撑面、草图扫掠和[空间曲线链](wires.md)。一般曲面的最近点、圆锥延伸段、带孔曲面与跨周期接缝仍需对照。上游原始面号与本地面号不可跨实体复用。

## 切割性能

[复测脚本](piece-check.py)每个程序预热一轮，之后轮换执行顺序，共测九轮。表中是每轮 1,024 次双平面切割累计时间的中位数。计入切割所需的本地构建和有效性保护，排除输入建模、转记录、判侧、独立检查与输出。每轮都复查结果。

| Release 构建 | 每轮中位数 | 相对 SolidCore |
| --- | ---: | ---: |
| SolidCore | 379.68 ms | 1.00 倍 |
| C++ 串行 | 25.16 ms | 15.09 倍 |
| C++ 启用 TBB | 25.60 ms | 14.83 倍 |

本地使用直边平面专用路径，原版通过通用 BRep 处理工具。单个实体的平面切割有先后依赖，该路径保持串行。比值只适用于上述小型长方体，不代表判侧、一般曲面或整个内核的性能。

## 复现

使用[构建说明](README.md)中的两个本地配置与外部参考库，运行下列命令。

```sh
SUITE=benchmark/turbo-shape/solid
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -I "$SMLIB/inc" "$SUITE/../solid-piece-compare.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-piece"
python3 -B "$SUITE/piece-check.py" "$OUT/nv-piece" "$OUT/piece-reference" \
    "$OUT/piece-serial" "$OUT/piece-tbb" "$OUT/split-serial" "$OUT/split-tbb" \
    "$OUT/piece-sides.json"
```
