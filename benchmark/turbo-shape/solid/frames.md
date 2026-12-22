# 草图方向与辅助法向

[双端驱动](smlib-frame.cc)把同一组二进制向量分别交给本地实现和 NVIDIA USD BRep 3fd5b954。每条记录比较单位化状态及方向、坐标系状态及成功时的三个轴、公开接口的状态及成功时的两个轴。拒绝构造时不读取未定义的输出。

[10 万组结果](results/release/frames.json)覆盖零向量、长度阈值及两侧相邻浮点数、平行、反平行、近似平行、无参考方向、两个备用方向、缩放及一般方向。两端接受 86,453 组，拒绝 13,547 组，记录逐位相同。独立检查单位长度、两轴点积、叉积长度和第一轴方向，公开的 [OrthonormalAxes](../../../components/turbo-shape/solid/affine/orthogonal.cc) 最大误差为 4.441×10⁻¹⁶。

[单位化](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/inc/SmVector3d.h#L537) 对长度平方小于 10⁻²⁴ 的向量写入正 Z 并返回失败。[构造坐标系](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmVector3d.cpp#L162) 先求单位 X 与参考向量的叉积，长度平方不大于 10⁻²⁴ 时试用正 Y，必要时再试正 Z。将所得 Z 归一化后，由 Z × X 求单位 Y。公开接口另行拒绝非有限输入，有限向量平方和上溢时先按最大分量缩放。这两种情况仅有本地测试。

**严格几何检查未通过。** 在 10,000 组近似平行输入中，2,353 组的辅助 Z 与 X × Y 相差超过 10⁻¹²，最大距离 8.0782×10⁻⁵，最差记录从零起算为 26,264。两端均保留第一次叉积得到的 Z。近似平行时，两个接近的乘积相减会放大舍入误差。公开接口仅返回 X、Y。[圆弧识别](../../../components/turbo-shape/solid/curve/recognition.cc)还会使用辅助 Z 计算扫角，不能由草图接口结果推断所有下游算子都满足解析精度。

## 复现

在仓库根目录设置 GLM 头文件根目录、SMLib 源目录、参考静态库和输出目录。驱动发现任一位差异或几何超限都会写出报告并返回 1。上述种子会触发辅助 Z 检查。审计脚本分别检查逐位对照结果与已记录的超限数量。

```sh
SUITE=benchmark/turbo-shape/solid
ROOT=components/turbo-shape
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -I "$SMLIB/inc" "$SUITE/smlib-frame.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-frame"
clang++ -std=c++20 -O3 -DNDEBUG -I "$ROOT" -isystem "$GLM" \
    "$SUITE/smlib-frame.cc" "$ROOT/solid/affine/orthogonal.cc" -o "$OUT/ts-frame"
python3 "$SUITE/frame-check.py" "$OUT/ts-frame" "$OUT/nv-frame" "$OUT/frames.json" --seed 334865 --count 100000
```
