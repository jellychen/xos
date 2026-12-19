# 三角网格流形与精确保形

三角面转四边面可直接调用 `TrisQuad::Convert()` 自动估算面数。指定上限、硬边、允许误差和异步用法见[水密四边面重建](quadrangulation.md)。

```cpp
#include <tris/manifold.h>

using namespace XOS::TS;

std::shared_ptr<Tris> SplitFans(const Tris& input) {
    std::vector<uint32_t> sourceVertices;
    return TrisManifold::Split(input, &sourceVertices);
}
```

`Tris::IsManifold()` 允许简单开边。传入 `true` 时要求闭合。每条双侧边必须反向配对，每个顶点只能属于一条边界路径或一个闭合扇。无索引数组按每三个顶点为一面解释，不自动合并位置相同的不同索引。

`TrisManifold::Inspect` 给出边界、异常边、异常扇和孤立点。存在越界或退化三角形时优先返回无效面，避免使用不可信的角点继续寻址。

`TrisManifold::Split` 独立实现按角点切开再拼接的算法。先处理普通反向边，再按边的入射度处理分支。每次试拼时检查两端扇区，沿新接缝继续搜索。普通边的隐式拼接若未通过完整扇区审计，第二次对普通边也执行局部试拼。超过 128 个相邻面的单边采用有界配对，避免在极大扇区上进行无界二次搜索。该路径的分组可能与其他实现不同。

- 所有保留的顶点位置直接来自原始数组。逐角点满足 `sourceVertices[result->Indices()[i]] == input.Indices()[i]`。面顺序和绕序保持不变。未被引用的顶点不进入输出。
- `TrisManifold::Repair(input, &sourceVertices, &sourceFaces)` 允许去掉被其他三角形完整覆盖的退化点和线段。退化线段的两个端点必须对应保留面的一条边，不能证明覆盖时返回空指针。保留下来的三角形通过 `sourceFaces` 对应原行。失败不修改输入或之前的映射。
- 要求闭合时将最后的 `requireClosed` 参数设为 `true`。拆开非流形扇区不补面，也不保证几何上没有接触。保形拆分可能在同一位置产生两个拓扑顶点。此类结果不能直接判定为可打印。
- 打印路径见 `TrisRepair3dPrinter`，会调用 [Surface Doctor](../surface/doctor/README.md)，并重新检查浮点转换后的实际三角形。

算法对照采用 [libigl 的角点拆分](https://github.com/libigl/libigl/blob/main/include/igl/split_nonmanifold.cpp) 和 [顶点扇区判定](https://github.com/libigl/libigl/blob/main/include/igl/is_vertex_manifold.cpp)。内核和常规测试均不包含或链接 libigl。参考结果由独立进程产生，见 [可复核摘要](../../../benchmark/turbo-shape/tris-manifold-reference.json)。
