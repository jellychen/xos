# 雕刻会话

## Soup 入口

固定拓扑雕刻可直接读写 Soup。会话一次性校验有序的流形多边形，建立[邻接数组](geo/rings.h)和[空间索引](spatial/tree.h)。导入完成后可以释放输入。初始化失败会抛出 `std::invalid_argument`。

```cpp
#include <sculpter/sculpter.h>
#include <soup/soup.h>

using namespace XOS::TS::Sculpter;

Session editor(soup, 64);
Brush brush(Tool::DRAW, 0.1);
if (editor.Apply(brush, sample)) {
    auto preview = editor.Geometry();
    auto output = editor.ToSoup();
}
```

连续笔画用 `BeginStroke`、`Dab` 和 `EndStroke`。通过 `Geometry()` 持有只读帧，使用 `AppendTouched` 获取最近一次落点涉及的顶点。[分块索引](spatial/tiles.h)用于确定需要重新提交的显示块。位置和属性按 512 项分页写时复制。一个会话应在同一线程中串行调用。每笔只产生一步历史，默认保留 64 步，传 0 可交由外部历史管理。`CancelStroke` 丢弃当前笔画。

只在需要导出时调用 `ToSoup()`。它复制有序多边形、顶点颜色、顶点和面角 UV，几何法线需重新计算。遮罩和面组保存在雕刻版本与快照中。检查 `Session::SupportsGeometry(tool)` 可确定固定拓扑支持的预设。Density、动态拓扑、体素重建目前需要编辑器适配层。

## 在其他程序中接入笔触

基础会话通过 [sculpter.h](sculpter.h) 公开。已有命中点时使用 `Dab`。只有相机射线时，使用 [ApplyRayStroke](stroke/path.h) 完成拾取、按弧长布点、压力插值、跨空白区域断笔和锚定拖拽。它直接驱动会话，不依赖 Sr3D、Nerion 或系统窗口。

```cpp
#include <sculpter/sculpter.h>
#include <sculpter/stroke/path.h>
#include <span>

using namespace XOS::TS::Sculpter;

StrokeResult Draw(Session& editor, std::span<const StrokeRay> rays, std::stop_token stop) {
    auto next = [&]() -> std::optional<StrokeRay> {
        if (rays.empty()) {
            return {};
        }
        auto ray = rays.front();
        rays = rays.subspan(1);
        return ray;
    };
    return ApplyRayStroke(editor, Brush(Tool::DRAW), next,
                          {.spacing_ = .2, .pressure_radius_ = true}, {}, stop);
}
```

- [StrokeRay](stroke/ray.h) 使用物体局部坐标。正交投影下 `offset_` 的长度是笔刷半径。透视投影下它是横向相隔一个笔刷半径的两条射线之差，方向向量使用相同投影尺度。首个落点决定模型半径。默认间距为该半径的 20%。
- 在 `StrokeEvent::CHANGED` 时读取 `DenseChanges()` 或调用 `AppendTouched` 累积脏顶点。需要跨线程预览时，保留 `Geometry()` 的只读版本并复制需要留存的变更位。输入和回调在调用线程内串行执行，回调中避免重入修改会话。
- 输入源返回空值表示松笔。一次成功调用只提交一条历史。首条射线落空时返回 `MISSED`。笔画中取消或回调抛错时丢弃候选。异常继续传给调用者。
- [压感曲线](stroke/pressure.h)和[扭转角度](stroke/dial.h)可供其他视口直接复用。[投影遮罩](geo/region.h)支持矩形、椭圆、套索和镜像。可见性查询绑定冻结的模型版本。[RebaseDetail](geo/detail.h) 在顶点和四边面顺序一致的层级间传递细节。
- 启用 Soup、体素和转换模块后，[Rebuild](adapter/rebuild.h) 可接受包含开口的模型，按预算选择体素大小并尝试不同网格位置。返回独立候选及实际间距，调用方决定是否接受。带通道的源模型可另外调用 `Session::TransferChannels`。

### 落笔与布料约束

- [射线笔画](stroke/path.cc)在首个命中的视平面上计算移动距离。压感控制半径时，保留上次落笔后走过的距离，沿当前输入段求首次达到前后两次步距均值的位置。先对每个端点的压力进行校验，再插值。压力不变时直接使用固定步距。
- 步距求解依赖当前[半径响应](stroke/pressure.h)在有效压力范围内单调且为凸函数。新增自定义曲线时，需同时检查快速升压、半径下限和最小像素间距。透视投影按视平面上的位置插值，允许输入方向向量已归一化。
- [布料求解](brushes/cloth.cc)在一次笔印内部建立分页索引。六轮约束交替读写两个位移缓冲区，轮次之间等待所有并行任务结束。取消时丢弃尚未提交的候选几何。扩张与收缩改变边的目标长度，固定点的位移保持为零。
- [压感、布料和镜像验证](../../../benchmark/sr3d/sculpt-flow.md#压感连续性与布料扩张复核)列出使用的回放、坐标阈值和性能测量范围。

### 内存和并行约定

Soup 通过流形检查后，按顶点统计相邻面。内部边的邻点编号出现两次，异或抵消。只有开口顶点需要增加一个邻接槽。[适配器](adapter/soup.cc) 为每个顶点分配互不重叠的区间，随后并行排序。普通顶点在原地扫描，连接超过 24 个面的顶点使用临时索引。

[空间树](spatial/tree.h)按稳定的 Morton 顺序分区。固定拓扑的 Draw、镜像 Draw 和单轮无镜像 Smooth 命中大范围时，每个[工作块](stroke/block.h)最多负责 512 个顶点。Draw 复用笔画开始时的法线，按空间顺序累加影响。Smooth 复用邻接关系，每次根据最新位置重新计算法线和邻点平均值。写入前按页分离私有副本，写完后验证受影响面并更新局部包围盒。遮罩、边界保护、动态拓扑和多轮平滑保留通用流程。

开启表面限制后，[连通检查](stroke/reach.cc)分别验证每个镜像区域。原笔尖从命中面的角点出发，镜像笔尖从球内最近的顶点出发，等距时按空间顺序选取。一旦某个笔尖需要完整搜索，后续分块继续收集覆盖范围和法线，跳过这个笔尖的快速连通性判断。

分块镜像 Draw 同时处理最多四个需要搜索的笔尖。以每顶点一个双精度距离估算，按 160 MiB 的距离表预算确定每批的并行数，至少允许一次稀疏搜索。这个预算不包含队列和网格。每个任务独立分配距离页，只能原子清除自己在顶点掩码中的位，用完即释放。全部任务结束后，按原空间顺序合并权重和法线。

[距离队列](stroke/frontier.h)只存顶点编号，实际距离始终使用双精度。尚未处理的同一距离桶内，一个顶点只需排队一次。当前桶内发现更短路径时会重新入队。搜索可以绕出球体，只有剩余距离连直线返回球内都不够时才停止扩展。有效路径上限仍为半径的 1.45 倍，包含到起始顶点的距离。

镜像 Draw 在两侧坡度不同的表面上可能造成局部面翻转。只有完整写入后未通过面检查时，[变形内核](brushes/deform.cc)才从同一个写时复制快照重试。两侧位移一起降为原来的 1/2、1/4、1/8，采用第一个通过全部检查的结果。已通过的落点不改变强度。三次仍不通过、坐标非有限或越过镜像平面时放弃本次落点。重试不会发布中间几何，也不会创建额外的撤销记录。

[临时索引](stroke/scratch.h)以 4 KiB 为一页，按访问分配。`ReserveSurfaceQuery` 只预留页目录。写入线程在并行区开始前备好所需页，工作线程仅写自己负责的槽位。松笔或取消释放数据页，历史版本不保留查询缓存。

### 镜像回归和性能记录

[回归测试](../../../benchmark/turbo-shape/sculpter-matrix.cc)在互不相连的双层网格上开启八个重叠笔尖。下层有起伏，部分顶点虽然落在球内，但沿边距离超过上限。用独立的二叉堆最短路径逐顶点比对八位掩码，另查无效面、表层隔离、面朝向、撤销、取消后重做和属性。队列的同桶更新、过期项和精确端点见[引擎测试](../../../benchmark/turbo-shape/sculpter-test.cc)。

[逐笔数据](../../../outputs/mesh-repair/brush-study-5.1.2/mirror-replay.csv)来自 Apple M4 的 macOS arm64 Release 构建。对同一组依赖分别链接优化前后的搜索实现，交替运行 `sr3d_dense_tests 2240 tri live mirror-xy`。网格有 10,026,242 个三角面。每个进程连续画两笔，每笔按 60 Hz 在一秒内输入含首尾端点的 61 条射线。

两次测试的机器负载差异较大，分开报告。较低负载复测三轮，每个版本六笔。高负载测试五轮，每个版本十笔。下表对每笔指标取中位数，内存按每个进程的峰值取中位数。提交等待从最后一条计划输入算起。预览在 CPU 交付时计时，不包含 GPU 呈现。

| XY 镜像 | 较低负载前 | 较低负载后 | 高负载前 | 高负载后 |
| --- | ---: | ---: | ---: | ---: |
| 首个 CPU 预览 | 63.2 ms | 35.3 ms | 189.2 ms | 53.8 ms |
| 每笔预览间隔的 P95 | 49.4 ms | 39.2 ms | 215.9 ms | 80.4 ms |
| 提交等待 | 373.6 ms | 32.0 ms | 2914.7 ms | 799.3 ms |
| 每笔进程 CPU 时间 | 4696.0 ms | 4686.6 ms | 5183.5 ms | 4598.6 ms |
| 峰值常驻内存 | 1765.1 MiB | 1764.2 MiB | 1579.7 MiB | 1667.5 MiB |

较低负载下，主要收益来自多个笔尖同时工作，每笔 CPU 时间基本持平。正式构建另跑两笔，提交等待为 33.3 和 32.1 ms。高负载下仍有长卡顿，优化后最慢一笔等待 2003.7 ms，峰值常驻内存中位数增加约 88 MiB。X 单轴在高负载下测三轮，每笔 CPU 时间中位数从 2533.2 降到 2470.6 ms。系统负载未固定，不能据此推算固定帧率或与其他软件的速度比。

另用 `stroke` 无等待回放，分别在绘制、平滑、X、Y 和 XY 镜像每笔提交后导出 5,017,600 个顶点的 float32 XYZ。五组各两笔的坐标与旧实现逐字节相同。[笔刷记录](../../../outputs/mesh-repair/brush-study-5.1.2/mirror-brushes.csv)包含五类小网格上的 315 例和千万三角面上的 63 例。闭合圆环的三个边界工具按预期未改动，其他案例均完成编辑。自适应细分单独用 `ts-sculpter-matrix density triangles` 验证，其他千万面案例用 `ts-sculpter-matrix dense triangles` 验证。单次盖印只验证该输入的结果，不代表持续交互速度。

镜像测试、引擎测试和 Soup 测试在整个雕刻模块使用相同的 AddressSanitizer 与 UndefinedBehaviorSanitizer 编译设置后通过。只给部分文件添加检测时，读取候选顶点数组曾触发容器越界告警。全模块检测未复现该告警。

### 中止笔画和再次落笔

使用 `ApplyRayStroke` 时传入 `std::stop_token`。手动供样时调用 `session.Dab(sample, stop)`。只有会话所属线程操作网格，其他线程可通过对应的 `std::stop_source` 请求中止。观察到取消后会话丢弃整笔预览，保留已提交版本和重做分支。普通无效落点仍保留上一帧。区域查询、变形和校验之间协作检查取消状态，单次内核调用仍可能需要运行到下一个检查点。

[距离队列](stroke/frontier.h)按 128 个顶点一页组织。每个镜像任务单独拥有页池，已处理的页可以供后续距离桶复用。当前页处理期间允许向队尾追加，到页边界检查取消。队列独立测试在 512 个桶中各排入 512 个顶点，初始填满前四桶，随后每取一个编号就排入相隔 2048 的下一个编号。macOS 上用分配计数和 `malloc_size` 统计，从构造到销毁的分配次数由 5121 降到 5，峰值由 1061888 字节降到 28704 字节。此数仅覆盖队列，没有包含距离表、模型、显示缓存或其他线程。

[窗口控制器](../../../app/sr3d/components/act/aio/sculpt.cc)在中止已预热的笔画后使用工作线程的退出信号交还缓存。探针在交接期间跳过读取，下一笔由工作线程等待。若更早的准备任务仍占用缓存，则隔离尚未交还的版本。换模型或历史版本时仍校验对象和版本身份。[输入回归](../../../benchmark/sr3d/channel-tests.cc)核对中止后重新落笔的会话身份和实际显示坐标。

#### 同机回放

Apple M4、macOS arm64 Release，使用同一份基础库交替链接变更前后的引擎。网格为 5,017,600 个顶点、10,026,242 个三角面。每组交替顺序运行四轮，每版 40 次取消、8 笔连续回放。两组的系统负载随其他任务变化，原始记录保留每个进程开始时的一分钟负载。表中取每组中位数。取消试验在首条输入交给引擎时启动计时线程，等待 1 ms 后请求停止，记录从请求到雕刻调用返回的时间。两组均未等到空闲后才取消。

| XY 镜像 | 较低负载前 | 较低负载后 | 较高负载前 | 较高负载后 |
| --- | ---: | ---: | ---: | ---: |
| [取消等待](../../../outputs/mesh-repair/brush-study-5.1.2/dab-cancel.csv) | 17.28 ms | 0.20 ms | 146.21 ms | 2.89 ms |
| [首个 CPU 预览](../../../outputs/mesh-repair/brush-study-5.1.2/dab-live.csv) | 50.03 ms | 53.73 ms | 151.05 ms | 101.53 ms |
| 每笔 CPU 预览间隔 P95 | 49.59 ms | 53.42 ms | 188.25 ms | 152.41 ms |
| 最后一次计划输入至提交 | 223.28 ms | 184.11 ms | 2397.07 ms | 1883.42 ms |
| [无等待回放每笔耗时](../../../outputs/mesh-repair/brush-study-5.1.2/dab-stroke.csv) | 1052.94 ms | 1020.11 ms | 1660.94 ms | 1452.65 ms |

取消等待在两组中均缩短。较低负载组的首帧和连续预览间隔变长，较高负载组仍有积压。CPU 交付时间不能代表 GPU 帧率。未同步计时 Blender。

[坐标对照](../../../outputs/mesh-repair/brush-study-5.1.2/dab-coordinates.csv)覆盖 Draw、Smooth、X、Y、XY 各两笔。两版在每笔提交后输出的全部 float32 XYZ 逐字节一致。[笔刷回归](../../../outputs/mesh-repair/brush-study-5.1.2/dab-brushes.csv)记录 63 个预设的单次落笔，含 315 个小网格案例和 63 个千万三角面案例。三个闭合圆环边界笔刷按预期无修改。引擎、Soup 和小网格矩阵还通过了全雕刻模块的 AddressSanitizer 与 UndefinedBehaviorSanitizer 检查。

在构建目录运行以下命令复查调用延迟和连续预览。前两项使用不同的时间起点，不能把取消等待当成正常松笔耗时。

```sh
./sr3d_dense_tests 2240 tri cancel
./sr3d_dense_tests 2240 tri live mirror-xy
./sr3d_dense_tests 2240 tri stroke mirror-xy
```

### 规则三角网格的连续落笔

固定拓扑就绪时，按顶点编号每 64 个检查一次有序邻域。只有整段具有相同的六个相邻三角形、邻点偏移、绕序和三角形起始角，才复用索引。顶点位置仍取自当前笔画。遇到边界、局部重排或不完整区段，继续逐顶点遍历。完全不规则的网格在检查后释放索引表。5,017,600 个顶点对应约 2.09 MiB 的表空间。写回时将连续修改的顶点合并标记，稀疏修改仍逐个处理。

[坐标对照](../../../outputs/mesh-repair/brush-study-5.1.2/flow-coordinates.csv)覆盖 Draw、Smooth、X、Y、XY 各两笔，逐笔提交后两版全部 float32 坐标一致，共比较 602,112,000 字节。[刀具矩阵](../../../outputs/mesh-repair/brush-study-5.1.2/flow-brushes.csv)含 315 例小网格与 63 例千万三角面。闭合圆环上的三个边界工具按预期没有修改，其余 375 例产生修改。

以下用 Apple M4、10,026,242 个三角形、XY 镜像，取 [60 Hz 输入](../../../outputs/mesh-repair/brush-study-5.1.2/flow-live.csv) 与 [无间隔回放](../../../outputs/mesh-repair/brush-study-5.1.2/flow-stroke.csv) 中 series 为 `steady` 的五轮交替测试，每版每轮两笔。每笔连续输入 61 条射线，预览回调 32 次。除最长间隔外均为中位数，单位为毫秒。

| 指标 | 修改前 | 修改后 |
| --- | ---: | ---: |
| 拓扑和工作集准备 | 748.12 | 775.50 |
| 第一次 CPU 预览 | 36.38 | 26.43 |
| 每笔预览间隔的 P95 | 38.38 | 37.34 |
| 全组最长预览间隔 | 45.21 | 133.71 |
| 从最后一次计划输入到提交 | 29.87 | 26.55 |
| 无间隔回放一整笔 | 507.11 | 424.76 |

首次预览和整笔计算有改善，准备时间增加，最慢的一笔仍有明显停顿。表内记录的是 CPU 交付时间。CSV 保留了其他负载和途中版本的记录，不能跨组直接计算加速比，也未计入 Metal 显示延迟。

## 编辑器适配

使用 [Session](sculpter.h) 持有一份非空、已通过拓扑检查的 Surface 网格。`--turbo_shape_sculpter=n` 可关闭这个模块。笔刷与预设统一放在 [brushes](brushes/) 下。

```cpp
#include <sculpter/sculpter.h>

using namespace XOS::TS::Sculpter;

Session editor(mesh);
Brush brush(Tool::DRAW, 0.1);
brush.mirror_.x = true;
auto saved = editor.TakeSnapshot();
bool changed = editor.Apply(brush, Sample{{0.2, 0.1, 0.0}});
if (changed) {
    bool restored = editor.Rollback(saved);
}
```

`mesh` 为共享的半边网格。位置、半径、拖动距离和镜像原点均使用模型局部坐标。命中点可由调用者提供，也可用会话的射线拾取。没有命中、网格已被外部修改或候选无效时，检查操作返回值。

连续笔画先调用 `BeginStroke`，随后向 `Dab` 传入采样。`Preview` 返回独立 COW 版本。`EndStroke` 把整笔作为一个历史步骤提交，`CancelStroke` 丢弃预览。空闲状态下可调用 `Undo`、`Redo` 或 `Rollback`。默认保留 64 步自动历史，显式快照需由调用方持有。外部算子更换网格版本后应重建会话。

[预设和笔画回归](../../../benchmark/turbo-shape/sculpter-test.cc) 包含对称、密度细分和历史检查。已测的 Blender 笔画与千万面性能范围见[测试记录](../../../benchmark/turbo-shape/README.md)。

## 拾取和对称

`session.Raycast(origin, direction)` 返回可选的 [RayHit](session/hit.h)。最近正向交点的 `point_`、单位法线 `normal_` 和距离 `distance_` 均按模型局部坐标给出。`face_` 属于当前显示的网格，笔画中属于预览。射线可从背面命中，法线方向仍按网格绕序计算。无命中、方向为零、非有限参数或会话过期时，结果为空。将世界空间射线先转换到模型空间。

```cpp
auto hit = session.Raycast({0, 0, 3}, {0, 0, -1});
if (hit) {
    Brush pen(Tool::DRAW, .12);
    pen.mirror_ = {true, true, true};
    pen.origin_ = {0, 0, 0};
    pen.invert_ = true;
    pen.strength_ = .08;
    bool changed = session.Apply(pen, Sample{hit->point_, hit->normal_});
}
```

`mirror_` 分别控制 X、Y、Z，反射平面经过 `origin_`。重叠区域按权重混合方向，以最大权重限制强度。平面上的点保留对应分量。`invert_` 在开始笔画时翻转一次有符号强度，负强度再反向会恢复正向。正向密度笔刷会平滑局部表面。仅当边长超过目标值时，它还会插入新点。

## 遮罩和历史

`Tool::MASK` 在 `v:sculpt:mask` 里绘制 0 到 1 的权重，反向笔刷擦除权重。绘制遮罩本身始终可用。通过 `SetMaskMode` 在两笔之间切换，`GetMaskMode` 读取当前规则。

| 模式 | 可操作点 |
| --- | --- |
| `MaskMode::PROTECT` | 默认按 1 减去权重衰减，满权重受保护 |
| `MaskMode::DISABLED` | 全部点，保留已画权重 |
| `MaskMode::INSIDE` | 仅权重大于 0 的点 |
| `MaskMode::OUTSIDE` | 仅权重为 0 的点 |

`ClearMask()` 删除遮罩属性并保留当前规则。没有遮罩属性时按全零处理。绘制、清空和切换模式均可撤销。外部修改网格后应重建会话。

`SetHistoryLimit(n)` 立即调整撤销和重做合计容量，优先保留离当前版本最近的步骤，等距时优先撤销。`HistoryLimit()`、`UndoCount()`、`RedoCount()` 分别查询上限和两侧可用步数。上限为 0 时清空并关闭自动记录。之后仍可增大上限。已丢弃的步骤不会重新出现。`TakeSnapshot()` 的结果由调用者持有，不计入上限。`Rollback` 可恢复同一会话中的快照，保留版本的内存在最后一个持有者释放后回收。

## 动态细分

```cpp
Brush adaptive(Tool::DRAW, .08);
adaptive.dynamic_topology_ = true;
adaptive.detail_ = .012;
adaptive.mirror_.x = true;
bool changed = session.Apply(adaptive, sample);
```

每个笔印对笔刷及其对称副本范围内的长边细分一代，再按新顶点计算笔刷效果。长度阈值 `detail_` 为 0 时采用半径的四分之一。按边中点判定覆盖，保护边界和遮罩仍然生效。共享边只插入一个中点，相邻面按原绕序连接，角 UV 在各自图表中插值。无法安全构造面扇时，拒绝该笔印。动态细分和变形在同一笔提交，取消预览或撤销时一起恢复。`Tool::DENSITY` 可单独使用。这条路径只做局部细化，不做自动减面或体素重建。

反向密度笔刷收集笔尖内短于目标边长 55% 的边。动态拓扑在非锚定形变后收集低于 25% 的短边，留出间隔，避免网格在拆分和收缩之间反复变化。收缩在 `EndStroke` 执行一次，随后压紧索引并检查流形。镜像笔触和带 UV 的网格跳过收缩。开口边界、受保护的遮罩和颜色或面组不连续的边也不会收缩。`Dab` 的返回值只描述当前预览，应用最终结果以 `EndStroke` 为准。

`Presets()` 为每支笔刷提供强度、半径百分比间距和压感开关。方向性笔刷需要有效的 `drag_`。`ApplyStroke` 可从连续的命中点推导方向。交互式调用者通过 `view_` 提供朝向观察者的局部方向。Sr3D 按起笔视平面的路程采样，网格形变不会附加行程。

## 连续笔画和体素重建

```cpp
using namespace XOS::TS::Sculpter;

Session session(mesh);
const auto original = session.TakeSnapshot();
Brush pen(Tool::DRAW, .125);
pen.strength_ = .04;
bool drawn = session.ApplyStroke(pen, samples, .25);
bool rebuilt = session.VoxelRemesh(.025f);
```

[ApplyStroke](sculpter.cc) 在模型空间按弧长布置笔印。上例的最大间距为笔刷半径的四分之一，压力、法线、拖动与旋转在相邻输入间插值。一次完整笔画占一个撤销步骤。每个有效笔印只检验受影响的局部面，整网自交检查由调用者按需运行 Doctor。锚定笔刷使用初始命中与最终位移，密度笔刷保留离散采样。需要每个事件独立显示预览时仍可用 BeginStroke、Dab、EndStroke。

[VoxelRemesh](adapter/voxel.cc) 需要 sculpter、voxels、convert 和 bvh 同时启用。参数为模型单位的体素边长。输入必须是通过 Doctor 的闭合实体。重建在私有网格上完成，使用窄带有符号距离、等值面四边形和新的空间索引。生成的表面再通过完整检查后才进入历史。首次提取失败时，检查体素面上的交替符号和体对角接触，最多进行四轮局部修正。仅调整距零面小于 0.6 个体素的活动采样，复用原有网格间距，再提取一次并重新执行 Doctor。会话失效、笔画进行中、网格坐标溢出或预计表面积超过 1600 万个体素截面时返回 false。

颜色与遮罩按最近源三角形的重心坐标插值，面组按面心投影继承。位移参考重置为新表面。原 UV 图表和任意自定义属性保留在旧版本。Undo、Redo 和 Rollback 可恢复包括旧属性在内的整个历史版本。小于采样间距的薄片、间隙和孤立组件可能消失，选择体素尺寸时应考虑最小特征。

[重建回归](../../../benchmark/turbo-shape/sculpter-voxel-test.cc) 核对体积、法线方向、闭合拓扑、蒙版、颜色、面组、后续笔画及撤销。与 Nomad 逐笔和逐模型对照仍需原始笔迹及导出样本。

## 属性操作与独立拾取

[ChannelEdit](session/channels.h) 支持清除或反转遮罩、扩展、收缩、柔化、锐化、面组转遮罩、清除面组、按遮罩填色与清除顶点色。填色按线性 RGB 计算。保护区使用 1 减遮罩权重，内部填色使用遮罩权重，禁用遮罩则全部覆盖。清除遮罩会删除对应的属性列。

两笔之间可以调用 `Session::ApplyChannel`。只有 `ChannelStatus::EDITED` 会发布结果。需要在独立快照上执行时，使用 `EditChannel`。取消、参数错误和无改动都保留原输出。

在会话所属线程上调用 `Session::FreezeRaycast()` 固定已提交的网格及索引。返回的查询可独立用于视口辅助圈。提交新的几何版本后，调用端需释放旧查询并获取新查询。当前笔触预览仍由会话内的 `Raycast` 读取。不要在工作线程写会话时从其他线程直接访问会话。
