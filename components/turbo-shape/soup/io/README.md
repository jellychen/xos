# Soup 模型读写

`SoupIO` 提供内存和本地文件接口。内存输入在调用期借用，输出 `Soup` 独立持有数据。`std::string` 用作二进制缓冲区，可以包含零字节。已有的 `soup.SaveFile(path)` 和 `SoupIO::SaveFile(&soup, path)` 继续可用。

```cpp
#include <soup/soup.h>
#include <soup/io/io.h>

using namespace XOS::TS;

bool MeshToGLB(const std::filesystem::path& path, std::string& glb, std::string& error) {
    SoupLoadOptions options;
    options.chord_tolerance_ = 0.01;
    options.angular_tolerance_ = 0.1;
    options.max_segments_ = 65536;

    auto soup = SoupIO::LoadFile(path, options, &error);
    return soup && SoupIO::Save(*soup, SoupFormat::GLB, glb, &error);
}
```

`SoupIO::Load(bytes, format, options, &error)` 接受 `std::string_view` 或 `std::span<const uint8_t>`。读文件时优先使用明确指定的格式或文件扩展名。写文件可用 `SoupIO::SaveFile(*soup, file, format, &error)` 覆盖扩展名。只有完整编码并写入同目录临时文件后才替换目的文件。内存编码失败时保留原缓冲区。

OBJ、STL、3MF 与 glTF 的底层编解码由 [Base](../../base/io/mesh) 共享。`SoupIO` 继续负责 Soup 的读写、属性传递和多边形三角化。使用 [Solid 曲面接口](../../doc/solid/guide.md) 时可独立关闭 Soup。

## 当前可用范围

| 格式 | 读取与写出范围 |
| --- | --- |
| OBJ | 多边形、负索引、线段、角点 UV、顶点法线和 RGB。一个位置对应多个法线时保留共享拓扑，舍弃无法放入每顶点一列的分裂法线。 |
| STL | 二进制和文本均可读写。默认写二进制，`STL_ASCII` 写文本。读取按完全相同的坐标重建共享顶点。接受 `.srl` 作为本项目的 STL 扩展名别名。 |
| PLY | 读取 ASCII 和大小端二进制，按属性名识别位置、法线、RGB、面索引。写小端二进制。 |
| OFF | 文本多边形。 |
| GLB、glTF | 2.0 静态场景、嵌入缓冲区、矩阵和节点变换、反射绕序、三角列表、条带和扇形。写单个三角网格。外置二进制文件、压缩扩展、稀疏访问器和骨骼姿态不在当前范围。 |
| 3MF | 解析单模型部件的存储和 DEFLATE 压缩 ZIP，验证模型 CRC，按 build 实例和组件变换展开。写入一个模型部件及包关系。跨文件组件和切片器项目扩展没有完整实现。 |
| AMF | 基础顶点、三角形和多个 volume，写 XML。 |
| VRML、X3D | 静态 IndexedFaceSet 多边形。支持经典 VRML 2 文本和 XML X3D。嵌套变换、实例引用需要先展开。 |
| VTK | 旧版 ASCII POLYDATA 的 POINTS 和 POLYGONS。 |
| STEP、STP | 只读。支持 POLY_LOOP、平面有向边环、直线与圆弧、成对匹配圆弧裁剪的圆柱面、球和直圆柱原语、部分显式三角面记录。自由曲面、一般 NURBS 裁剪、多孔平面、复合装配和布尔表达式仍有限制。 |

## 精度和打印约束

STEP 采用源坐标单位。圆弧按弦高误差和最大角步长两者中更严格的条件离散，角度以弧度计。相邻面复用同一条有向边的采样点。分段上限不足时返回错误。最终 Soup 使用单精度坐标，极大世界坐标配合微小特征时需要先选择合适的局部坐标系。导入 STEP 后只保留网格，不保留参数化 CAD 历史。

3MF 和 AMF 将声明的长度换算为毫米。其他格式保留原始坐标数值。跨格式写出之前，应由调用方根据源文件和目标格式的单位约定设置缩放。只进行几何交换，材质、纹理、制造设备设置和场景动画无法无损往返。

导入保留可用于诊断的开口或损坏几何。结构有效不代表实体可打印。建议结合 [三角网格保形拆分](../../tris/README.md) 和 [Surface 修复](../../surface/doctor/README.md)，并在导出后复读检查。三角格式共用内核的完整三角化验证。无法表达的松散线段会使非 OBJ 导出失败。

[独立输入与输出检查](../../../../benchmark/turbo-shape/soup-io-reference.py) 用标准库生成不同压缩级别、混合标量宽度、反向实例和共享圆弧裁剪样本。相关规范见 [glTF 2.0](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)、[3MF Core](https://github.com/3MFConsortium/spec_core/blob/master/3MF%20Core%20Specification.md)、[DEFLATE](https://www.rfc-editor.org/rfc/rfc1951.html)、[X3D 几何](https://www.web3d.org/documents/specifications/19775-1/V4.0/Part01/components/geometry3D.html) 与 [STEP 圆柱面](https://www.steptools.com/stds/stp_aim/html/t_cylindrical_surface.html)。
