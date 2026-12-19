# Python 建模脚本

在 C++ 宿主中调用 `XOS::TS::Scripter::Bind(vm)`，就能在该解释器中执行 `import turbo_shape as ts`。绑定通过 [interpreter-py](../../interpreter-py/README.md) 提供的包、原生类、参数转换和异常机制工作。部署形式为嵌入式包。普通系统 Python 进程没有注册这个包。

## 构建与运行

[内核配置](../xmake.config.lua) 默认关闭脚本。开启时添加 `--turbo_shape_scripter=y`，需要 `base` 和带开发文件、使用 GIL 的 CPython 3。可通过 `--interpreter_py_python=/path/to/python3` 选择解释器，通过 `--interpreter_py_shared=y` 选择动态库。关闭时内核不链接解释器。并行仍由 `--turbo_shape_threads=y/n` 单独控制。

以下命令在仓库根目录运行，测试并执行[立方体打孔示例](../../../benchmark/turbo-shape/scripter-example.py)。示例使用内存中的 GLB 字节，测试构建退出后自动清理。产物路径对应 macOS arm64。

```sh
python3 benchmark/run-clean.py -y -m release --turbo_shape_only=y \
    --turbo_shape_scripter=y -- bash -ec '
    xmake build -j 6 ts-scripter-test ts-script
    bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    "$bin/ts-scripter-test"
    "$bin/ts-script" benchmark/turbo-shape/scripter-example.py
'
```

`ts-scripter-test` 由 `turbo_shape_tests` 控制，`ts-script` 是 `turbo_shape_benchmarks` 下的单文件运行器。二者默认随脚本选项注册，宿主程序只需依赖 `turbo-shape` 目标。独立工程用 `xmake f -P components/turbo-shape -m release --turbo_shape_scripter=y` 配置。

## 宿主接入

```cpp
#include <scripter/scripter.h>
#include <soup/soup.h>

#include <memory>

std::shared_ptr<XOS::TS::Soup> Translate(const std::shared_ptr<XOS::TS::Soup>& source) {
    XOS::Python::Interpreter vm;
    auto types = XOS::TS::Scripter::Bind(vm);
    vm.Bind("source", types.soup_.Wrap(source));
    vm.Run(R"py(
from turbo_shape import soup
translated = soup.translate(source, (1, 0, 0))
)py");
    return vm.Get<std::shared_ptr<XOS::TS::Soup>>("translated");
}
```

以上示例要求开启 `soup`。宿主也可调用 `vm.RunFile(path)`。需要取回原生对象时包含对应的完整类型头文件。`Bind` 的返回值持有当前配置可用的类句柄，包括 `soup_`、`mesh_`、`solid_`、`tree_`、`hull_`、`grid_` 和 `tris_`。通过目标继承 `TS_HAS_*` 宏，避免宿主与静态库使用不同的类布局。

`Wrap` 共享原生实例的所有权。脚本内对象传递不会在每次调用时重建几何。显式读取顶点、索引或 Python 列表才会复制相应数据。宿主与脚本并发操作同一网格时需要同步写入。脚本可以访问宿主进程的文件和 Python 模块，只运行可信脚本。

每个包名注册一次。不同的解释器上下文共享进程的 Python 导入缓存，同时使用时可选不同的名字，如 `Bind(vm, "editor.geometry")`。销毁注册上下文会移除它拥有的导入条目。已保存的原生函数和对象可继续持有自己的依赖。

## 脚本接口

完整构建提供以下入口。已注册的顶层模块见 `ts.__all__`，函数和嵌套包可用 `dir(ts.surface)` 等查看。组件关闭时，对应子包和依赖它的跨模块接口一起消失。此处列的是已绑定的建模流程，C++ 中的其他重载和内部辅助函数没有自动导出。

| 模块 | 主要调用 |
| --- | --- |
| `base` | `distance(a,b)`、`dot(a,b)`、`cross(a,b)`、`concurrency()` |
| `tessellation` | `triangulate(points, checked=False)` 返回单个面环的局部三角索引。默认直接剖分，可能保留退化三角形 |
| `soup` | `cube(width=1, height=width, depth=width)`、`sphere(radius=1, slices=32, stacks=16)`、`cylinder(radius,height,sides=32)`、`cone`、`torus(major,minor,slices,sides)`、`copy`、`translate`、`from_data`、`vertices`、`faces`、`vertex_uv`、`corner_uv`、`is_embedded` |
| `soup.io` | `load(path)`、`loads(data, format="auto")`、`save(mesh,path)`、`dumps(mesh,format)`。内存接口传递 `bytes`，文件路径传 UTF-8 字符串 |
| `surface` | `cube()` 使用内核单位外接球六面体，指定边长可用 `convert.soup_to_surface(soup.cube(2))`。另有 `quad_sphere(levels)`、`positions`、`edges`、`faces`、`is_embedded`、`area`、`volume`、`snapshot`、`shares_state`、`commit` |
| `surface` 编辑 | `extrude(mesh,faces,distance)`、`inset`、`bevel(mesh,edges,width,segments=1)`、`cut(mesh,path,closed=False)`、`project(mesh,path,view,closed=False,through=False,perspective=False)`、`bisect(mesh,point,normal,keep="both")`、`triangulate`、`subdivide`、`smooth(mesh,iterations)` |
| `surface.doctor` | `inspect`、`is_watertight`、`repair`。另有 `inspect_soup` 和 `repair_soup`，供导入后尚未排除自交的网格使用 |
| `surface.modifier` | `Stack()`、`add_translate`、`add_subdivision`、`add_triangulate`、`add_smooth`、`preview(stack,mesh)`、`apply(stack,mesh)`。栈支持 `move`、`move_up`、`move_down`、`set_enabled`、`is_enabled`、`remove`、`clear`、`invalidate` |
| `boolean` 和 `surface.boolean` | `union`、`intersection`、`difference`、`symmetric_difference`。前者使用 `Solid`，可由 `boolean.box(low,high)` 创建，后者使用 `surface.Mesh`。合法空集的 `.empty` 为真 |
| `bvh` | `build(points,triangles)`、`closest(tree,point)`、`intersect(tree,origin,direction)`、`convex_hull(points)`、`hull_data(hull)`。未命中返回 `None` |
| `subdivision` | `refine(points,faces,levels=1)` 返回点和四边面。带 UV 的网格可用 `catmull_clark(soup_mesh,levels=1)` |
| `unfold` | `solve(points,faces,seams=[])` 返回面角 UV，`unwrap(soup_mesh,seams=[])` 返回独立网格。接缝以两端顶点索引表示 |
| `lathe` | `tube(path,radius,sides=16,rounding=(0,0))` 支持端部倒圆、闭合路径、内径比例、扭转和 UV。`revolve(profile)` 按起点和每段三个控制点读取三次曲线 |
| `voxels` | `from_data(points,faces,voxel_size,band=3)`、`offset`、`smooth`、`union`、`intersection`、`difference` |
| `tris` | `from_data`、`from_soup`、`to_soup`、`indices`、`vertices`、`inspect`、`repair`、`split`。启用 BVH 后可用 `quadrangulate` 与 `QuadPreview` |
| `sculpter` | `Session(mesh)`、`presets()`、`stroke`、`preview`、`snapshot`、`rollback`。会话支持 `undo()`、`redo()`，具备体素、转换和 BVH 时支持 `voxel_remesh(voxel_size)` |
| `convert` | 通过 `源_to_目标` 在 `soup`、`surface`、`solid`、`hull`、`voxels`、`bvh` 的可用组合之间转换，如 `soup_to_voxels(model, 0.1)` 和 `voxels_to_surface(grid, isovalue=0)` |

必需参数按位置传递，可选参数可使用表中的关键字。索引从零开始。坐标使用模型单位的三元组。构建多边形时，`soup.from_data(points,faces,corner_uv=None,closed=True,vertex_uv=None)` 接受一个顶点列表和按绕序排列的面环列表。面角 UV 按面环依次展开，接缝两侧可取不同值。`Soup` 与 `Surface` 往返携带默认的顶点和面角 UV 通道。自定义属性和具名 UV 层没有通用的跨表示映射。

`soup.io` 的格式名包括 `obj`、`stl`、`stl_ascii`、`ply`、`off`、`glb`、`gltf`、`3mf`、`amf`、`step`、`vrml`、`x3d` 和 `vtk`。STEP 导入前可传 `chord_tolerance`、`angular_tolerance`、`max_segments`，具体格式限制见[读写指南](../soup/io/README.md)。

## 提交和失败处理

```python
from turbo_shape import convert, soup, surface

model = convert.soup_to_surface(soup.cube(2))
saved = surface.snapshot(model)
candidate = surface.extrude(model, [2], 0.5)
if not surface.commit(model, candidate):
    raise RuntimeError("Extrusion rejected")
print(surface.volume(model))
if not surface.commit(model, saved):
    raise RuntimeError("Rollback rejected")
```

- `surface` 的编辑函数在独立候选版本上工作。快照使用写时复制。读出的点、边、面字典保留原生编号，拓扑变化后重新读取。投影切割的 `view` 默认为方向，开启透视时为视点。平面切割的 `keep` 支持 `both`、`positive` 和 `negative`。
- `surface.commit`、`surface.modifier.apply` 和成功的雕刻笔画会改变目标网格。检查返回的布尔值。修改器栈应用成功后被清空。跨笔画时用雕刻会话保存历史。
- 导入、三角数据分析、直接三角化和原始控制网细分可处理未认证的数据。实体建模默认检查闭合。有意保留开口时对支持该参数的接口传 `closed=False`。用 `inspect` 的 `complete` 和 `clean` 判断检验是否完成以及结果是否合格。`open_halfedges` 是开口半边编号。`intersections` 的每组分别有 `faces` 与 `pairs`。无法无损转换成半边结构的输入需先在 `tris` 诊断。
- 输入参数、类型或索引错误会抛出 Python 异常。拒绝的四边化、失败的布尔、未命中的切割及不能得到合格实体的修复会抛出 `RuntimeError`。区分异常与布尔运算成功返回的空集。

## 四边化和雕刻

```python
from turbo_shape import sculpter, soup, surface, tris

triangles = tris.from_soup(soup.cube(2))
cache = tris.QuadPreview()
report = tris.quadrangulate(triangles, preview=cache, report=True)
print(report["faces"], report["volume_error"], report["min_jacobian"])

mesh = surface.quad_sphere(3)
session = sculpter.Session(mesh)
saved = sculpter.snapshot(session)
changed = sculpter.stroke(session, "Draw", [(0, 0, 1)], 0.5,
                          normal=(0, 0, 1), strength=0.05, mirror=(True, False, False))
if changed:
    assert session.undo() and session.redo()
    assert sculpter.rollback(session, saved)
```

四边化省略 `max_faces` 时自动估算预算。可设置 `preserve_sharp`、`sharp_angle`、`guides`、`max_deviation`、`max_volume_error` 和 `atlas_triangles`。默认直接返回 `Soup`，`report=True` 时从字典的 `mesh` 取结果。缓存复用候选时仍按本次约束验收。详见[四边化指南](../tris/quadrangulation.md)和[端到端回归](../../../benchmark/turbo-shape/scripter-test.py)。
