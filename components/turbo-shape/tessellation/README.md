# 多边形三角化

单面入口 [Tess](tess.h)、批处理入口 [SoupTriangulator](../soup/tess/triangulator.h) 和渲染入口 [SoupTess](../soup/tess/tess.h) 默认使用 `TriangulationMode::DIRECT`。三者均保留输入面。每个有 n 个有效角点槽的面生成 n−2 个三角形，包括自交、折叠、重合、重复引用和共线的情况。算法不焊点、不移动控制点，也不修复相交。几何上仍可能有零面积、重叠或翻折的三角形。

## 批量生成索引与 UV

```cpp
#include <soup/tess/triangulator.h>

using namespace XOS::TS;

bool UpdateTriangles(const Soup& soup, SoupTrianglesIndicesContainer& output) {
    return SoupTriangulator::PerformReadOnly(&soup, &output, true);
}
```

- 每三个 `Indices()` 值是一组原始位置索引。`FaceIndicesStart()[f]` 和 `FaceIndicesCount()[f]` 分别是源面 f 的起点和长度，单位都是索引。`FacesCount()` 统计输出三角形。
- `TriangleUV()` 与每个输出索引逐项对应。角点 UV 优先，同一位置可以有不同 UV。没有角点层时读取顶点层，两者都没有时返回空视图。按源角点顺序紧排或与源索引使用相同间隙的角点层均可。
- 应复用输出容器。下一次写入或清空后重新取得视图。一个容器只供一个调用写入。输入在返回前保持只读。最后一个布尔参数允许并行，编译选项 `--turbo_shape_threads=n` 可关闭并行。
- 面至少三个角点，位置必须有限，引用不得越界。显式面范围需有序且不重叠，紧排时角点总数应与索引数一致。超出 32 位范围、结构损坏或使用了长度不匹配的 UV 时返回 `false` 并清空输出。传给单面入口的裸指针没有长度信息，调用方负责保证坐标可读。
- 同质三角面整段复制。四边面按四个面一组计算对角线，保留单面路径的浮点表达式。较大轮廓优先尝试从首角出发的扇形，必要时按投影剪耳。无法完整剪耳时按原角点顺序生成完整扇形。每批按前缀偏移直写最终缓冲区，避免分线程收集后再合并。

## 几何检查

通过 `SoupTriangulator::PerformReadOnly(&soup, &output, true, TriangulationMode::CHECKED)` 选用逐面检查。这一路径只输出几何索引和面范围，适用于不能接受部分面或退化面的转换。逐面检查无法发现不同面之间的所有相交。实体编辑提交和打印修复仍应执行[完整网格检查](../surface/doctor/README.md)。渲染入口有自己的法线和硬边顶点映射，不能把渲染顶点号当作源角点号。

见[独立回归与测速](../../../benchmark/turbo-shape/README.md)和[混合面测试](../../../benchmark/turbo-shape/direct-triangulation-test.cc)。
