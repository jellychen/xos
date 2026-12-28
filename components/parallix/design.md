# Parallix 计算图设计草案

**长期目标是覆盖 NVIDIA Warp 的完整编程能力。第一阶段以 C++ 覆盖 Warp 的语义与执行能力，第二阶段直接读入 Warp Python 代码。** 借鉴 [Three.js TSL](https://github.com/mrdoob/three.js/wiki/Three.js-Shading-Language) 在宿主语言里组合表达式的模式。C++ 接口按并行计算设计，节点集合由 Warp 的语义需求决定。下文示例保留初版接口草图。可编译的接口及使用限制见[快速上手](README.md)。

先看[可行性评审](feasibility.md)。以 [Warp 1.20.1](https://github.com/NVIDIA/warp/releases/tag/v1.20.1) 为对照基线。参阅[能力与验收矩阵](warp-coverage.md)和[逐项索引](warp-api.csv)。每项都要有表达路径、负责层和验证方式。文档索引只代表调研范围，任何列入清单的功能都不能据此宣称已支持。

需要同时描述两层计算图。**kernel 图**描述单个逻辑线程或协作线程块内部的计算与副作用。**任务图**描述多个 kernel、拷贝、库调用和同步之间的依赖。自动微分会用到两层，第一期设计就要能串起它们。

## 多语言构图与优化边界

**长期保留两个入口，两者必须达到同等表达能力。** 现有 C++20 节点直接录入 [IR::Graph](core/ir/graph.h)，显式 [IR::Builder](core/ir/builder.h) 或指令列表通过相同的录制器生成该图。两者都在 Kernel 定稿时经过 [core/ir/opt](core/ir/opt/optimize.cc)，由同一个 Computer 接口执行。显式入口目前覆盖基础指令、结构化分支与循环、只读字表、一至四维类型化数组、按轴索引的原子视图、原子梯度、从设备坐标和设备索引建树、设备建树计划与支持同拓扑更新的驻留树绑定、空间查询游标选择、带结果数量校验的命名调用、多结果投影和多输入反向求导。两个入口共用块的进入、条件校验和结束逻辑。显式入口在块结束时使块内的源指令 ID 失效，包括最终复用外层值的类型转换。下图包括仍待完成的高级语义及跨语言工作。`parallix.h` 保持轻量，直接构图和调试工具使用独立头文件。

```text
C++20 Kernel / Map       显式 IR Builder       未来 Warp Python 前端
          └────────────────────┼─────────────────────┘
                        类型与作用域校验
                               ↓
                   语义 IR · 函数、值、块、资源
                               ↓
             特化、自动微分、依赖分析、公共图优化
                               ↓
           TaskGraph · 驻留、融合、调度与缓冲区复用
                               ↓
             设备能力检查、布局选择、指令展开与优化
                               ↓
               CPU / JIT / GPU 代码生成和执行
```

### 本次目标和长期验收标准

每个算子按 Warp 版本、名称、重载签名、数据类型、形状和求导条件逐一登记。单算子、随机组合、复杂表达式分别验证，不能彼此替代。对同一输入与上游种子，保存 Warp CPU 的前向结果和每个输入的梯度位模式。两种构图入口分别在打开和关闭公共 IR 优化时与基准比较。任何差异都记录种子、表达式、设备、输入、输出列和差异位。未实际执行的组合保持未验证状态。

C++ 节点是长期入口。其它语言可通过适配器提交同一套显式指令，后续以版本化的 IR 接口隔离语言运行时。优化开关属于单个内核，避免并发构图时互相影响。

- **完整性**。逐项对照 Warp 的重载、数据类型、自动微分、空间结构、运行时及错误行为。每项分别记录两种入口、各后端和实测证据。未测和不支持的项单列。
- **正确性与稳定性**。CPU 对照 Warp，其他后端对照 CPU。严格模式逐位检查结果，包括梯度、特殊值和边界条件。对顺序未定义的并发操作单列契约和确定性限制。验证非法图、分配失败、并发编译、长时间复用和随机组合。
- **简单性**。普通用户继续用节点、Kernel 和 Computer。直接构图的调用者只提供操作、操作数和必要属性，无须自行计算寄存器、资源生命周期或设备布局。
- **性能**。优化器临时表使用每次编译独立的 Arena 和线程本地内存池。图和设备资源按各自生命周期管理。后续扩大复用必须验证异步完成和别名安全。默认让设备数组驻留，显式获取结果才回读。按工作负载比较优化开关前后的耗时、内存、dispatch 和数据传输。

### 为什么要在现有节点之上保留语义

[Recording](core/ir/recording.h) 已经有值身份、作用域和反向规则，[Kernel](core/ir/kernel.h) 已经持有排好序的 [Node](core/ir/node.h)。但部分聚合对象存在录制期的 `std::any` 中，部分反向规则依赖 C++ 闭包，冻结后的标量指令无法完整恢复它们。只公开节点数组会让其他语言自己重建形状、求导和副作用规则。现有节点适合作为低层执行表示，逐步将高层语义移入共享层。

以 `y[i] = x[i] * x[i] + x[i] * x[i]` 为例，前端可显式创建一次读取、两个乘法和一个加法。优化器可以复用同一读取快照的乘积。反传仍保留加法的两条输入边，避免丢掉一份梯度。若两次读取之间可能有别名写入，就要保留各次读取。严格模式下不能随意把乘加改成 FMA，也不能改变归约顺序。

### 接口和实施顺序

1. **共享构图器**。先做数组、标量、索引、算术和写回的完整纵向测试。C++ 运算符和显式构图器调用相同的类型推导与校验。冻结后统一交给 `Computer`。保留来源位置供错误定位。
2. **跨语言边界**。提供带版本的 C ABI，使用不透明句柄、定宽 ID 和带长度的数组。支持批量提交整段图以降低逐节点跨语言调用开销。验证操作码版本、类型、支配关系、资源范围和形状后才调用编译器。常量、设备数组和运行时参数分开传递。图中不保存宿主地址、语言对象或回调指针。
3. **保留高级算子**。以稳定操作码和属性表达 Tile、矩阵、空间资源、原子、控制流与导数规则。在设备能力和布局确定后选择实现。先行展开为标量指令会丢失矩阵专用指令和共享内存优化机会。无法导出的本地扩展应明确拒绝导出。
4. **区分两种图**。内核图描述单次启动内的并行语义。任务图描述启动间的依赖、资源版本、生命周期与同步。只在能证明无跨线程依赖且成本合适时融合。设备数据一直用句柄流转，只有显式读取才请求主机结果。
5. **验收**。同一个程序分别从 C++ 和显式 IR 构建，比较规范化 IR、导数、错误、生成代码和各设备结果。另记录冷编译时间、缓存命中、稳定运行耗时、提交次数、峰值显存与读回字节。代码变短不能单独证明实际执行加速。

## Warp 兼容约束

第一阶段以可运行的 C++ 任务作为验收单位。第二阶段的目标是让已有的 Warp 程序保留原来的 Python 写法，直接复用同一套计算和调度实现。每次扩展 C++ 能力时同步核对下面四项。

1. 记录对应 Warp 版本、完整签名、类型和形状规则，区分表达式、可变引用、迭代器和多返回值。名称映射表只统计可直接按名展开的重载。
2. 让前端保留实参顺序、数据依赖、读写与同步语义。适配器把宿主对象映射为资源句柄，再将 kernel 语义交给共用 IR。设备实现不依赖 Python 解析器。
3. 分别检查数值、可观察写入、错误路径和可微性。优先用原版 Warp 跑完整任务，保存可复现的输入输出和测试脚本，并列出尚未支持的行为。
4. 每个后端分别记录生成、编译和执行证据。暂时不能表达的语义要明确报错并保留在[验收矩阵](warp-coverage.md)中。

例如 `wp.hash_grid_query` 需要保留候选集合和可推进的游标。C++ 的 `HashGridNeighbors` 还会按距离筛选，因此未来适配器应调用 `HashGridQuery` 与 `HashGridQueryNext`。现有 [TaskGraph](core/task-graph.h) 支持同域的有序提交和参数重绑，未来还需要让不同调用点显式映射实际资源，支持不同启动域和设备端捕获。

## 先看使用者会写什么

让每个线程更新一颗粒子。先用加速度更新速度，再用**新速度**更新位置。两个数组等长且互不重叠，线程只读写自己的元素。这个例子同时检查节点复用、就地更新和多个输出。

```cpp
using namespace XOS::Parallix;

auto advance(auto x, auto rate, auto h) {
    return x + rate * h;
}

auto build_step() {
    Graph g;
    auto pos = g.buffer<vec3f>("position", Access::ReadWrite);
    auto vel = g.buffer<vec3f>("velocity", Access::ReadWrite);
    auto acc = g.param<vec3f>("acceleration");
    auto dt  = g.param<f32>("dt");

    auto integrate = g.kernel("integrate", [&](auto& k) {
        auto i = k.tid();
        auto nextV = advance(vel[i], acc, dt);
        auto nextP = advance(pos[i], nextV, dt);
        vel.store(i, nextV);
        pos.store(i, nextP);
    });

    return g.freeze(integrate.over(pos.size()));
}
```

- `buffer` 声明具名数组，`param` 声明每次启动时传入的值。建图不分配设备内存，也不需要知道粒子数。
- `advance` 是普通 C++20 函数。传入节点句柄，运算符便生成带类型的表达式。重复使用 `nextV` 只产生一个值，两个消费者共享它。
- `vel[i]` 在当前位置读取一次，`vel.store(i, x)` 明确写入。需要传引用时单独使用 `vel.ref(i)`。局部变量、数组元素和原子操作的修改规则各自独立。
- `over(n)` 声明逻辑迭代域，`freeze` 校验并生成拥有全部数据的不可变图。两步都不提交执行。图中不保留指向局部变量的 C++ 引用。
- 例子可手算。若某轴初始位置为 10、速度为 2、加速度为 4、步长为 0.5，结果应为速度 4、位置 12。若得到位置 11，说明错误地使用了旧速度。

### 同一个算法在 Warp 里

```python
import warp as wp

@wp.func
def advance(x: wp.vec3, rate: wp.vec3, h: float):
    return x + rate * h

@wp.kernel
def integrate(pos: wp.array[wp.vec3], vel: wp.array[wp.vec3],
              acc: wp.vec3, dt: float):
    i = wp.tid()
    next_v = advance(vel[i], acc, dt)
    next_p = advance(pos[i], next_v, dt)
    vel[i] = next_v
    pos[i] = next_p

device = "cpu"
pos = wp.zeros(1024, dtype=wp.vec3, device=device)
vel = wp.zeros_like(pos)
wp.launch(integrate, dim=pos.shape[0],
          inputs=[pos, vel, wp.vec3(0.0, -9.8, 0.0), 0.01], device=device)
```

Warp 把 Python 宿主代码与 kernel 代码分开。宿主管理数组和启动，kernel 描述一个逻辑线程的工作。上例两个数组在 `inputs` 中并且都被写入。Warp 将 `inputs` 与 `outputs` 按顺序拼成实参，不能仅凭分组推断只读权限。Parallix 应保留形参顺序，同时从操作中统计实际读写。见 [Warp Basics](https://nvidia.github.io/warp/stable/user_guide/basics.html) 和 [Runtime](https://nvidia.github.io/warp/stable/user_guide/runtime.html)。

### 同一个算法在 TSL 里

以下假定 `pos`、`vel` 是已创建的 `vec3` 存储节点，`acc`、`dt` 是 uniform 节点，`count` 是粒子数。

```js
const advance = Fn(([x, rate, h]) => x.add(rate.mul(h)));

const step = Fn(() => {
    const p = pos.element(instanceIndex);
    const v = vel.element(instanceIndex);
    const nextV = advance(v, acc, dt).toVar();
    const nextP = advance(p, nextV, dt).toVar();
    v.assign(nextV);
    p.assign(nextP);
})().compute(count);
```

TSL 通过 `Fn`、链式算子、索引、局部变量与赋值组织代码，最后由 `renderer.compute(step)` 提交。它的 [StackNode](https://github.com/mrdoob/three.js/blob/dev/src/nodes/core/StackNode.js) 维护有序节点，和表达式依赖配合使用。Parallix 只借鉴组合方式，用显式的 `Graph` 和 kernel 作用域管理生命周期。参见 [TSL Compute](https://github.com/mrdoob/three.js/wiki/Three.js-Shading-Language#compute) 和 [ComputeNode](https://threejs.org/docs/pages/ComputeNode.html)。

## 图里到底存什么

从调用方看，`p + v * dt` 像一棵树。只要复用中间值，就出现多个消费者。允许读写数组后，还必须记住每次读取在写入之前还是之后。建议采用**带类型的值依赖图和有序语句块**。纯值共用节点，内存访问和控制流留在对应的块中。

上例冻结后的可读表示如下。编号仅用于展示，缩进表示作用域。

```text
kernel integrate(position: rw vec3f[], velocity: rw vec3f[],
                 acceleration: vec3f, dt: f32)
domain [0, size(position))
  %i  = tid 0
  %v0 = load velocity[%i]
  %dv = mul acceleration, dt
  %v1 = add %v0, %dv
  %p0 = load position[%i]
  %dp = mul %v1, dt
  %p1 = add %p0, %dp
  store velocity[%i], %v1
  store position[%i], %p1
```

图应能回答三个问题。谁使用了 `%v1`？哪两条写入必须保留？哪条读发生在哪个写之前？仅保存一个返回值或将所有节点做一次拓扑排序都可能丢失信息。

| 建图对象 | 语义 | 关键约束 |
| --- | --- | --- |
| `Value<T>` | 某一步得到的不可变值 | 拷贝句柄共享同一个值。节点携带类型、所属图、定义块和来源位置 |
| `Ref<T>` | 可寻址的位置，如数组元素 | 受资源访问权限约束。显式取引用，避免与读取的值混淆 |
| `Var<T>` | 当前逻辑线程的可变局部量 | 必须初始化。允许分支赋值和跨迭代更新，使用 `get()` 取得当前值 |
| `Buffer<T, Rank>` | 数组形参 | 元素类型、秩和访问权限属于签名。长度与实际资源在启动时提供 |
| `Block` | 顺序执行的语句及其子块 | 持有读写、局部变量、分支、循环及未来的原子操作 |
| `Kernel` 与 `over(...)` | 入口定义与一次逻辑启动描述 | 分开保存算法和迭代域。算法要求的块尺寸随图记录，具体设备与队列在绑定时确定 |

### 读写顺序必须能验证

```cpp
auto before = a[i];
a.store(i, before + 1.0f);
auto after = a[i];
out.store(i, after - before);
```

若 `a[i]` 起始为 7，`out[i]` 应为 1。两次 `load` 指向同一位置，却读取不同版本。第一期按块内顺序保留内存访问，禁止把二者合并。冻结时从所有可观察的写入和控制流追溯依赖。纯运算可共享，禁止把分支内可能越界的读取提前到分支外。

C++ 的 `=` 只处理宿主句柄。对下标返回的临时值禁用赋值，避免 `a[i] = x` 看似成功却没有生成写操作。有先后依赖的读写各占一条语句，避免让 C++ 函数实参的求值顺序决定 kernel 行为。

## 用上层算法检验表达能力

### 动态邻居循环

[Warp 的 SPH 示例](https://github.com/NVIDIA/warp/blob/v1.20.1/warp/examples/core/example_sph.py) 先建立空间索引，再对每个粒子遍历邻居并累加密度。先用预先算好的邻接表把循环本身说清楚。假定 `offset` 长度为粒子数加一，`neighbor` 存邻居编号，`active` 为整数标记，`h2` 是半径平方。下例只演示权重累加。

```cpp
auto density = g.kernel("density", [&](auto& k) {
    auto i = k.tid();
    auto sum = k.local(0.0f);
    k.if_then(active[i] != 0, [&] {
        auto x = pos[i];
        auto begin = offset[i];
        auto end = offset[i + 1];
        k.for_range(begin, end, [&](auto j) {
            auto d = x - pos[neighbor[j]];
            auto w = max(h2 - dot(d, d), 0.0f);
            sum.set(sum.get() + w * w * w);
        });
    });
    rho.store(i, sum.get());
});
```

外层 C++ lambda 在建图时运行。内层 lambda 各记录一次分支体和循环体，设备执行时才知道迭代次数。若粒子未激活，运行时不能读取它的邻接区间，结果为零。已有的 [HashGrid 查询节点](core/nodes/hash-grid.h)提供有状态的候选迭代器。需要精确邻居时，直接使用 `HashGridNeighbors` 记录循环体，见[粒子示例](README.md#按半径累加粒子质量)。

| 表达意图 | C++ 建图约定 |
| --- | --- |
| 固定维数、算法选项、编译时展开 | 普通 C++ 函数、模板、宿主 `if` 与 `for`。改变参与特化的值会生成不同的图 |
| 运行时条件和短路 | 节点不能隐式转换成宿主 `bool`。用 `k.if_then` 的回调记录分支。短路逻辑的右操作数也要放在分支里 |
| 两个已算好的值中选一个 | `where(cond, yes, no)`。两侧都可能已经求值，不能用它保护越界读取 |
| 运行时循环和提前退出 | 区间、条件和查询迭代三种循环都需要块、循环携带值、`break`、`continue` 和提前返回语义 |
| 跨块传值 | 通过外层局部变量或显式块结果合并。拒绝在外层直接引用只在某个分支定义的值 |
| 可复用函数 | 普通 C++ 函数组合节点。需要独立签名、引用参数、多返回值或自定义梯度时保存带身份的函数调用，支持按类型特化 |

### 并发写入

```cpp
auto compact = g.kernel("compact", [&](auto& k) {
    auto i = k.tid();
    k.if_then(active[i] != 0, [&] {
        auto dst = atomic_add(count.ref(0), 1u);
        indices.store(dst, i);
    });
});
```

假定计数器在任务开始前清零，输出容量至少为输入长度。原子加返回旧值，每个活跃线程得到唯一位置。调用方只要求结果集合正确时可以接受任意顺序。要求稳定顺序时，需要前缀和加散写的另一套算法。把 `atomic_add` 展开为独立读和写会丢失结果。

### 从单个 kernel 到多步仿真

```text
positions(t) ──► build_grid ──► density ──► forces ──► integrate ──► positions(t+1)
                     │                       ▲            ▲
                     └───────────────────────┘            │
velocities(t) ────────────────────────────────────────────┘
```

图中省略部分输入边。空间索引归运行时持有，`density` 和 `forces` 共享同一版本。所有读旧位置的工作都完成后，才可覆盖它。反向传播若需要旧位置，还要保存、重算或禁止覆盖。单个工作组的屏障无法替代跨工作组的任务依赖。

任务图中的一次启动应引用 kernel、逻辑域和一组绑定。同一 kernel 可以先后绑定两组数组。跟踪同一底层分配上的视图重叠和读后写、写后读、写后写关系，无法证明互不重叠时保守排序。资源外还要能表达事件、外部调用、条件和循环。后续可将独立任务映射到不同队列。

## 第一期设计验收

1. **用户写法**。粒子积分、二维图像、动态邻居累加、原子压缩、分块归约和两步可微仿真，都能用同一组 C++ 规则描述，无需用户手写目标语言。本文示例覆盖积分、累加和压缩，其余场景见[可行性评审](feasibility.md)。
2. **可检查的图**。可以描述不可变快照、类型、参数、逻辑域、块、操作顺序、资源读写、来源位置和能力要求。两个前端应能对相同算法给出可比的规范化图。
3. **错误案例**。只读数组写入、跨图混用、分支值逃逸、请求的线程坐标数超过启动秩、发散分支内的协作操作都要有定位方式。运行时才知道的形状、别名与容量约束推迟到绑定阶段检查。
4. **完整性审查**。逐项核对 Warp 的语言结构、内建操作、运行时和库。每项都需有映射或明确记录缺口。只提供无法分析的原生代码片段，不能算完成跨端表达。
5. **本期边界**。用 C++ 完成建图、校验、后端执行与 Warp 行为对照。按[阶段验收](warp-coverage.md)关闭特性缺口后再接入 Warp Python 源码。CPU 提供解释执行、asm 本机代码生成和 Clang/LLVM 优化编译三条路径。

## 仓库内可评估的复用点

- [顶层构建](../../xmake.lua) 使用 C++20。可参考 [Nerion 材质图](../nerion-render/svm/README.md) 的校验、冻结和依赖裁剪。计算图还要保留无返回值的写操作。
- [GLSL 生成器](../glsl/compiler/program/codegen/emitter/README.md) 已覆盖部分计算阶段的 SPIR-V、MSL 与 HLSL，输入为 GLSL AST。需独立核对缓冲区、地址空间、原子和协作运算覆盖范围。
- [ASM](../asm/README.md) 已用于 [CPU JIT](backend/cpu-jit/compile.cc)，通过寄存器指令生成带分支、循环和原子操作的本机函数。线程调度和工作组同步仍需单独设计。
- [现有 WGSL 射线查询](../nerion/tracer/backend/webassembly/shader/trace-compute.wgsl) 可作为综合用例，包含结构体数组、动态索引、提前返回和循环。以上均为候选项，当前不引入依赖。
