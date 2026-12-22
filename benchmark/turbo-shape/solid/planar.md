# 平面片体、孔洞和嵌套岛

[PlanarFaces](../../../components/turbo-shape/solid/construct/planar-sheet.h) 对应 SolidCraft 的 `Profiles.planar_faces`。输入一组空间直线、圆弧或有理样条，返回共享同一支撑平面的有界片体。示例见[建模指南](../../../components/turbo-shape/doc/solid/guide.md)。

## 验证结果

[主集](results/release/planar.json)使用种子 65539，[压力集](results/release/planar-stress.json)使用种子 230517。两组共 14,096 个输入、18,326 个面和 117,132 条边。生成器随机调整轮廓顺序、边方向、偏移量和尺度，覆盖三个坐标平面及倾斜平面。十类轮廓含凹多边形、三到十九边的凸多边形、多个孔、四层嵌套、两个分离区域、四段有理二次圆和二次抛物线弓形。多个样本可共享相同的拓扑。

| 检查项 | 主集 4,096 组 | 压力集 10,000 组 |
| --- | ---: | ---: |
| SMLib 每个面的四个支撑控制点逐位相同 | 4,096 | 10,000 |
| SMLib 同时满足原始面序、环序、起始边、输入边号和方向相同 | 4,096 | 10,000 |
| SolidCore 每个环允许循环移位，按有向边匹配面与孔 | 4,096 | 10,000 |
| SolidCore 原始次序及重建的支撑角点均相同 | 2,601 | 6,342 |
| 面积最大相对误差 | 6.22 × 10⁻¹¹ 以内 | 6.22 × 10⁻¹¹ 以内 |
| 形心距离除以面积平方根 | 2.15 × 10⁻¹¹ 以内 | 2.15 × 10⁻¹¹ 以内 |
| 渲染三角形总面积最大相对误差 | 1.53 × 10⁻⁵ 以内 | 1.53 × 10⁻⁵ 以内 |

SolidCore 可能先返回岛面，记录中的解析平面按原点、坐标轴及参数域重建角点，两组最大分量差为 8.53 × 10⁻¹⁴。SMLib 直接读取 `SmPlane` 的控制点，以原始次序逐项检查，不对这些结果旋转或排序。参考库仅在独立对照程序中使用。

[测试程序](../solid-planar-compare.cc)检查拓扑结构、开放壳、顶点数、空间边与有向 UV 曲线的五处采样、三角形方向、重复有向边和边界度数。[独立检查](planar.py)按生成轮廓的解析面积与一阶矩复算每个面的面积和形心。额外冒烟覆盖整圆环、六层圆形嵌套、三次弓形及过严渲染精度。12 组无效输入覆盖空列表、断口、零长边、重复、交叉、共线、非共面、接触和超出容差的间隙，全部被本地接口拒绝。未将拒绝分支计入与参考库逐位一致的样例。

串行、启用 TBB 和 ASan 加 UBSan 三个构建的两组输出文本一致。该操作内部仍为串行。macOS `leaks --atExit` 单独检查压力集前 512 个模型，报告 0 个泄漏、0 字节。上述结果只覆盖实测路径。

## 实现边界

- [端点和支撑平面](../../../components/turbo-shape/solid/construct/plane-loops.cc)按 SMLib 的线段端点构造、二次与三次贝塞尔半段包围盒、采样法向量和中心投影顺序计算。沿最长轴排序以缩小候选集，要求最近端点互相匹配。每个点序列都要原地归一化一次公共法向量。跳过这一步会使压力集第 3958 个样例的角点出现末位偏差。
- [曲线采样](../../../components/turbo-shape/solid/construct/trim-trace.cc)采用 15 度转角和五弦长度一半的步长上界。两控制点的直边直接取端点。通过轮廓间距检查后，以包含关系建立父子层级，外环和岛逆时针，孔顺时针。保留原始曲线与有向参数曲线，额外用贝塞尔控制多边形检查弦误差、相邻方向及嵌套关系。
- [三角化](../../../components/turbo-shape/solid/construct/sheet-boundary.cc)以面为单位保留孔洞，按投影、拼接、弦高和浮点打包误差检查精度。失败时返回空缓冲。片体允许边界，闭合实体的检查不变。
- 严格匹配范围限于上表中的字段。SMLib 的完整裁剪参数、容差、失败分支、所有高次曲线及完整实体历史还未逐项对齐。当前接受至多 16,384 条边、最高 16 次夹紧样条，SolidCore 的次数上限为 25。端点歧义、投影和拼接总误差达到 10⁻⁵ 或边界无法确认分离时拒绝。三角化还受每面 4,096 个采样点及 64 个孔的限制。未将 `HeldKernel.planar_faces` 计入已映射接口。

## 构造耗时

macOS arm64 Release，取主集前 512 个模型，预热一轮，记录九轮单模型平均耗时的中位数。本地 6.75 微秒，SMLib 93.28 微秒，SolidCore 155.20 微秒，分别相差约 13.8 倍和 23.0 倍。三方计时均排除文本解码、结果导出、测量与三角化。SMLib 从已建立的曲线和空 B-rep 开始，SolidCore 包含公共接口的解析和收尾，本地生成专用片体，三方输出对象的功能范围有差别。耗时仅代表这些小型轮廓的构造路径。

## 复现

按[构建说明](README.md)准备环境。第二个 `--replay` 指向单独构建的 ASan 与 UBSan 串行程序。

```sh
python3 -B "$SUITE/planar.py" "$OUT/planar-serial" "$OUT/smlib-planar" "$OUT/planar-reference" "$OUT/planar.json" --seed 65539 --count 4096 --rounds 9 --replay "$OUT/planar-tbb" --replay "$OUT/planar-san"
python3 -B "$SUITE/planar.py" "$OUT/planar-serial" "$OUT/smlib-planar" "$OUT/planar-reference" "$OUT/planar-stress.json" --count 10000 --replay "$OUT/planar-tbb" --replay "$OUT/planar-san"
```
