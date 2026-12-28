# 保留导轨节点的曲面删结

[独立驱动](protected-knots.cc)把相同的次数、节点、齐次控制点和保护坐标交给两个实现。原版使用 NVIDIA USD BRep 固定提交 `3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5` 的 [N_SrfRemoveKnotsConstraints](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfTool.cpp#L11424)，本地调用 [Surface::RemoveKnotsConstrained](../../../components/turbo-shape/solid/nurbs/tensor-removal.cc)。[原版蒙皮](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_SrfAdv.cpp#L15181)在原曲面上执行删结。驱动按该调用方式传递完整的保护序列，包括重复内部坐标及两端的全部夹持节点。单向删结时，另一轴的原版约束指针为空，末下标为零。

## 结果

[原始分组计数](protected-knots.csv)覆盖 12,288 张曲面，每张分别从原始控制网执行 U、V、UV 三次调用。两端全部成功，次数、控制网尺寸与节点数量一致。展开节点和齐次控制点共 41,520,987 个双精度数，逐位差异为零。比较前先把多项式曲面的 `NL_NOW` 标志还原为单位权重，保留正负零的差别。

| 输入 | 调用 | 活动轴有重复保护节点 | 实际删结 | 删除 U / V 拷贝数 | 逐位比较数 | 位移采样数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 三次导轨布局 | 12,288 | 11,715 | 7,109 | 17,278 / 16,767 | 13,250,636 | 1,813,341 |
| 混合次数多项式 | 12,288 | 10,083 | 7,181 | 35,365 / 34,701 | 12,215,976 | 1,858,217 |
| 正权有理曲面 | 12,288 | 9,925 | 1,615 | 2,878 / 2,961 | 16,054,375 | 417,537 |
| 总计 | 36,864 | 31,723 | 15,905 | 55,521 / 54,429 | 41,520,987 | 4,089,095 |

驱动还检查原曲面不变、未删结时控制点不变、非活动轴节点不变、保护节点的原有重数完整保留。对同一输入，本地只传去重后的内部坐标也得到相同的节点和控制网。每组第一张曲面另测域内外不存在的坐标、降序、NaN、负与无穷大公差、无效方向，全部拒绝。

对实际删结的曲面，在原始两轴各节点及非空区间中点的笛卡尔积上，用本地求值器检查删结前后的欧氏距离。各调用均满足采样位移不超过各自公差加 `1e-11`。最大采样位移约 17.8494，对应大公差压力场景。此项记录的是几何修改量，跨实现差异另由浮点位型核对。有限采样不能证明连续域内处处达标。测试只覆盖独立张量曲面，完整倒圆的裁剪边和实体流形仍需另测。

## 批量插结

[独立对照驱动](skin-refine.cc)按 1 至 5 次分别构造单位权重和变化正权重的夹持曲线，每组 10,000 条。直接调用同一版 SMLib 的 [N_CrvRefineToKnotVector](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvAdv.cpp#L8770) 和 [RefineSkinRow](../../../components/turbo-shape/solid/construct/skin-net.cc)。后者从右向左一次写出目标行，供放样和变半径倒圆共享。

[10 组结果](skin-refine.csv)共 100,000 条，73,016 条还对已存在的内部结点增加重数。8,801,688 个齐次控制点分量全部逐位相同。多项式的原版无权标志恢复为单位权重。逐曲线另取 17 个点，对照本地插结前后的形状，1,700,000 个点的最大偏移为 4.612e−16。此组没有覆盖极近的权重归一化分支、无插入或非法参数。

## 复现

三组分别以 `0x5AFE2481 + 组号` 为 `mt19937_64` 种子，组号从零起。每轴含 5 至 8 个不同内部节点。三次组交替采用三重和简单节点，其余两组分别在两轴选取 1 至 5 次，正权落在 [0.5, 1.5)。保护方式覆盖仅端点、全部、部分内部坐标，公差循环采用 0、1e-9、4e-5、0.01、0.25、2、35。压力用的大数值不适用于默认建模公差。

在仓库根目录设置 `NV` 为固定版本的 `source/SMLib`，`GLM` 为含 `glm/` 的目录，`SM_ARCHIVE` 为对应的原版静态库文件，`KERNEL` 为本地串行静态库文件。删结驱动已用完整归档复测，也可显式编入删结实现，便于单独插桩。批量插结驱动需要包含本次改动的完整归档。

```sh
OUT=$(mktemp -d)
SUITE=benchmark/turbo-shape/solid
xcrun clang++ -std=c++20 -O3 -DNDEBUG -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
    -ffp-contract=off -Wall -Wextra -Werror -Icomponents/turbo-shape \
    -isystem "$GLM" -isystem "$NV/inc" "$SUITE/protected-knots.cc" \
    components/turbo-shape/solid/nurbs/tensor-removal.cc \
    "$KERNEL" "$SM_ARCHIVE" -lz -o "$OUT/protected"
"$OUT/protected" 4096 > "$OUT/protected-knots.csv"
cmp "$OUT/protected-knots.csv" "$SUITE/protected-knots.csv"
xcrun clang++ -std=c++20 -O3 -DNDEBUG -DGLM_ENABLE_EXPERIMENTAL -DTS_SERIAL=1 \
    -ffp-contract=off -Wall -Wextra -Werror -Icomponents/turbo-shape \
    -isystem "$GLM" -isystem "$NV/inc" "$SUITE/skin-refine.cc" \
    "$KERNEL" "$SM_ARCHIVE" -lz -o "$OUT/refine"
"$OUT/refine" > "$OUT/skin-refine.csv"
cmp "$OUT/skin-refine.csv" "$SUITE/skin-refine.csv"
```

本次 macOS 串行结果的 SHA-256 为 `54f76cc5e7835f61f92b31bf8d252ec1cfc8498afc64ac30d637ebd2c96496e3`。把上述命令中的 `-O3` 替换为 `-O2 -fsanitize=undefined -fno-sanitize-recover=all`，重编驱动与删结实现，重复全批次得到同一份 CSV，没有 UBSan 报告。两份预编译归档未加入本次插桩。
