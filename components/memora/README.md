# Memora

C++20 非移动共享堆，入口为 `<components/memora/memora.h>`，命名空间为 `XOS::Memora`。不修改编译器，不接管全局 new，不扫描原生栈。一个堆可以供多个线程并发使用。只管理通过该堆创建并通过类型化引用连接的对象。

## 快速开始

每个线程创建一个 `GC::Thread gc;` 就能接入同一个默认堆。局部对象用 `gc.Make<T>(...)` 创建，离开作用域自动放开根。需要隔离、限制内存或控制关闭时机时，先创建 `GC::Heap heap;`，每个线程改用 `GC::Thread gc(heap);`。不同动态库应显式共享同一个堆和运行库。

```cpp
#include <components/memora/memora.h>

namespace GC = XOS::Memora;

struct Node final {
    int value_ = 0;
    GC::Field<Node> next_;
    MEMORA_FIELDS(&Node::next_)
};

int main() {
    GC::Thread gc;
    auto a = gc.Make<Node>();
    auto b = gc.Make<Node>();
    if (!a || !b) {
        return 1;
    }
    b->value_ = 42;
    a.Set(b);
    b.Set(a);
    auto weak = a.Weaken();
    b.Reset();
    gc.Collect();
    if (a.Get()->value_ != 42) {
        return 2;
    }
    a.Reset();
    gc.Collect();
    return weak.Lock(gc) ? 3 : 0;
}
```

| 操作 | 写法 |
|---|---|
| 标量或无引用结构体 | `auto x = gc.Make<int>(42);` 成功后用 `*x` 访问 |
| 读、写、断开唯一强引用 | `a.Get()`、`a.Set(b)`、`a.Clear()` |
| 直接构造并发布子对象 | `if (!a.Emplace()) { /* handle failure */ }` |
| 读取子对象的不可变数值或枚举 | `auto value = a.Read(&Node::value_);` 返回 optional，空槽为 nullopt |
| 多个不同字段 | `MEMORA_FIELDS(&Tree::left_, &Tree::right_)`，再用 `a.Load(&Tree::left_)`、`a.Store(&Tree::right_, b)` |
| 单个数组字段 | `a.Set(b, 3)`、`a.Get(3)`、`a.EmplaceAt(3, args...)`、`a.Clear(3)` |
| 创建托管工作线程 | 非空根用 `auto job = gc.Spawn(a, callback);`，显式 `job.Join();` 或在父线程离开作用域时等待 |
| 跨线程保活 | `auto shared = a.Share();` 在接收线程用 `shared->Lock(gc)` |
| 弱引用 | 对非空根用 `auto weak = a.Weaken();`，用 `weak.Lock(gc)` 判断是否仍存活 |
| 同步或异步 GC | `gc.Collect();` 或 `gc.RequestCollection();` |

Emplace 省去短命 Local 的挂链与注销。构造失败或内存不足时原引用保持不变。Read 只复制一个标量，不能并发改写这个普通数据成员。Get 返回独立的局部根，允许在下次安全点后继续访问。

## 在工作线程上处理对象

```cpp
auto job = gc.Spawn(a, [](GC::Thread& worker, auto& local) {
    worker.Collect();
    auto child = local.Get();
    if (child) {
        // Use the rooted child here.
    }
});
job.Join();
```

使用上面例子里的非空根 a。Spawn 在启动前保活对象，在新线程接入同一个堆并创建独立局部根。父线程之后可以释放 a。回调只用传入的 worker 和 local 操作托管对象，其他线程的 Local 不能直接捕获。普通成员仍须由业务代码同步。

任务在父线程上等待时自动冻结父线程的根。Join 可重复调用，第一次等待完成后会把子线程异常传给父线程。省略 Join 会在任务析构时等待，若此时有未处理的子线程异常则终止进程。任务须在父线程上使用并先于其 Thread 销毁。每次 Spawn 都会新建系统线程，已有线程池可使用后文的 Share 和 Lock。无线程构建不提供 Spawn。

## 调用耗时原生函数

```cpp
{
    GC::NativeScope native(gc);
    SlowFunction();
}
```

像锁守卫一样使用，可嵌套。只在最外层进入和退出时切换线程状态。提前返回或抛异常也会恢复。单个调用可直接用 `auto result = gc.CallNative(SlowFunction, arg);`。跨接已有 enter/leave 回调时也可以手动配对，必须在同一线程平衡调用。

```cpp
gc.EnterNative();
SlowNoThrowFunction();
gc.LeaveNative();
```

进入后冻结已有局部根和批次。严禁操作冻结上下文的托管对象，包括保存下来的裸地址。请在守卫外创建和销毁局部根。需要持续操作托管数据的长循环应定期调用 `gc.Poll()`。直接阻塞一个活动线程会拖住回收和受内存压力限制的分配。

## 批量对象

```cpp
auto values = gc.MakeBatch<int>(4096);
if (!values.Generate([](std::size_t i) noexcept { return static_cast<int>(i); })) {
    return 1;
}
auto keep = values.Get(7);
values.Clear();
gc.Collect();
return *keep == 7 ? 0 : 2;
```

- 容量固定，根数组按批次分配，计入进程内存但不计入堆的 span 限额。容量为零表示未预留空间。批次只能在所属线程使用并在其 Thread 之前销毁。
- `batch.Emplace(args...)` 每次追加一个对象，也支持含 Field 的对象。满时返回 false。下标访问借用对象，最长到 Clear 或批次析构。需要跨越该边界时，先用 Get 拿到独立根。
- `Generate` 从当前 Size 填到 Capacity，适用于可无异常移动的值。生成器接收绝对下标，返回 T，必须 noexcept、不阻塞且不能重入托管接口。每连续至多 128 个对象检查一次安全点。失败时保留已完成的前缀。
- `Clear()` 一次放开所有批次根并保留根数组供复用。对象仍独立参与精确回收。被其他强引用保留的元素继续存活。
- `batch.ForEach([](std::size_t i, const int& value) noexcept { /* use value */ });` 顺序访问已填充的值，每 128 个元素最多执行一次批内安全点检查。回调不得阻塞、重入托管接口或保留引用。
- 批次记录连续槽的起止位置，按位图字精确标记。超过记录容量的部分逐个扫描。对已填满、没有调用过 Get、区间完整、可平凡复制且不含受管边的值，Clear 后紧接着 Generate 可直接重建值并保留原槽。即使仅用 Get 创建过弱引用，本批也会放弃复用。Clear 和下一次 Generate 之间若发生根快照，旧槽立即失去复用资格。Clear 之后任何借用都失效。

## 并行标记

默认无需设置。自动模式最多使用 4 个标记线程，包含协调线程，并受硬件并发数限制。排队页数达到 64 后，从队首最多取 64 页的待扫描位图，结合每种类型声明的引用槽数估算剩余扫描量。估计至少要读取 8192 个引用槽时才唤醒辅助线程。这个估算只决定调度，所有可达引用仍会被扫描。稀疏队列只在页数翻倍后再次取样。小图、纯叶对象和无线程构建不会启动辅助线程。

通过 Heap 构造函数的第三个参数可手动选择线程数。1 表示仅由协调线程标记，2 到 4 表示排队页数达到 8 即可使用辅助线程，超过 4 按 4 处理，0 恢复自动选择。CPU 紧张或多个堆同时工作时，可先对比 1 和 0 的总 CPU 时间和实际耗时。

```cpp
GC::Heap heap(4 * 1024 * 1024, 0, 4);
GC::Thread gc(heap);
gc.Collect();
auto stats = heap.Stats();
```

辅助线程在第一次达到阈值时启动，空闲时休眠。并行阶段以原子位图认领对象，按 64 槽块领取扫描任务，在各自的固定容量栈上遍历后继，满时将一半工作交还共享队列。协调线程等待所有私有任务结束，再收齐业务线程的删除日志并处理弱引用。parallel_cycles_ 表示确有辅助线程完成工作的累计周期数，helper_blocks_ 表示辅助线程领取的累计块数。根快照、最后一次清空日志和清扫仍为串行。

## 手动触发与节奏

- `gc.Collect()` 等到一次新的快照完成并清扫后返回。如果已有周期在运行，会等待下一次快照。并发请求可以合并。当前线程冻结自己的根后，如果没有其他活动线程且没有正在执行的 GC，会直接在调用线程完成本轮回收，省去后台线程切换。其他情况下由后台线程协调。调用期间本线程的局部根仍存活，需要释放的局部根请先 Reset 或离开作用域。
- `heap.RequestCollection()` 或 `GC::Heap::Default().RequestCollection()` 异步提交请求。允许未登记线程调用。同一轮的重复请求只唤醒一次空闲协调线程。后台线程在没有请求时阻塞等待，进入原生函数也不会单独唤醒它。提交后业务线程须继续配合安全点，勿持有活动上下文忙等结果。单线程构建在下次 Poll 时处理。
- 默认自动触发窗口下限为 4 MiB。可通过 `Heap(minimumBytes, limitBytes)` 调整。第二个参数默认 0 表示不设硬上限，非零时限制 span 与它的元数据总量，不包含栈、运行库和分配器自身开销。过小的限额可能连一个 span 都放不下。分配失败会尝试回收一次，再失败时 Make 返回空句柄。
- `heap.Stats()` 的 live_ 为最近完成的快照保留对象数，排除快照之后的新分配。reclaimed_ 为清扫释放的累计对象数。recycled_ 为批量原地重建所结束的旧生命周期数，在根快照或线程退出时汇总。peak_bytes_ 统计 span 高水位。pauses_、long_pauses_ 和 max_pause_ns_ 分别统计握手次数、至少 1 ms 的次数和最长握手加暂停时间。单线程的同步扫描和清扫总耗时另计。

## 线程与原生调用

```cpp
auto shared = a.Share();
std::thread worker([shared] {
    GC::Thread other;
    auto local = shared->Lock(other);
    other.Collect();
});
{
    GC::NativeScope native(gc);
    worker.join();
}
```

- 以上示例假定 a 为默认堆的非空局部根。Share 返回可复制的 shared_ptr，跨线程交接才需要创建它。空根返回空指针。启动工作线程前先创建 shared，结束时先 join 再销毁堆。默认堆在运行库退出时销毁，避免静态对象之间的销毁顺序依赖。
- 每条业务线程在同一堆中只能同时持有一个活动 Thread。Thread 比其 Local 长寿，Heap 比线程和所有句柄长寿。跨堆写入、跨上下文 Store、越界访问、操作空根、未声明字段或活动上下文重复登记会终止进程。跨线程误用 Local 属于契约错误，调试版额外检查所属线程。
- 长循环主动 `gc.Poll()`。分配、访问受管引用、从持久或弱引用获得 Local 也会检查请求。线程阻塞、join、I/O、外部库调用和可能等待其他参与者的业务锁需要放在 `gc.CallNative(...)` 内。进入时冻结根，GC 不等原生函数返回，返回或抛异常时自动重新登记。原生代码只能使用非托管数据，不能通过裸地址访问堆，也不能操作冻结上下文的 Local。需回调托管逻辑时临时建立新的 Thread，退出回调前销毁它。
- 其他线程通过生命周期受同步保护的 Persistent 或 Weak 调用 Lock。句柄地址固定，可用 shared_ptr 管理句柄自身。多个读者可并发调用同一个句柄的 Lock，调用期间保证句柄本身存活。Lock 仅将结果登记到当前线程，常规读取不争用堆登记锁。锁定弱引用可能返回空句柄。不要在托管对象里嵌入持久根。业务数据需要独立同步，Field 仅对引用槽提供原子发布。
- 在没有工作线程的构建中，CallNative 仍保留根和恢复契约。单一执行线程阻塞时不会并行运行收集器。

## 托管类型

对象必须可平凡析构，布局固定。标量和无受管边的平凡可复制构造类型无需描述符。其余类型用 `MEMORA_FIELDS(...)` 列出所有受管引用，无引用用 `MEMORA_FIELDS()`。原有静态 Fields() 返回 tuple 的写法继续有效。例如 `Field<Node, 64>` 表示 64 个固定强引用槽，Load、Store、Clear 的末尾参数为下标，默认 0。动态数据可用托管节点链接固定大小的块。禁止复制槽字节、重建存活对象、用普通指针或未登记容器保持对象存活。裸指针仅在根有效且当前上下文活动时短暂借用。

构造函数不能重入堆、阻塞或发布自身。构造抛异常时未提交的槽留给下次分配。关闭异常时构造函数必须 noexcept。业务资源由堆外 RAII 管理。禁止在同一线程同时激活多个堆并相互等待。插件的扫描函数和类型描述符所在动态库必须比堆长寿。

## 回收原理与限制

1. 每个堆同一时间只允许一个回收周期，由后台线程或同步调用者请求握手。冻结局部根和持久根，撤销分配缓存，隔离快照页。原生上下文的根直接参与扫描。
2. 业务线程恢复，后续分配落入新页，本轮视为黑色。标记器用位图按 span 和 64 槽块聚合扫描，沿强边迭代遍历。引用覆盖在标记期间用原子交换取得真实旧值，按线程批量记录快照旧边。日志满时写线程协助追踪。活动线程阻止 GC 在读取和登记之间清空弱引用。标记期间，成功提升的弱引用也记入当前线程的日志。线程退出和终止握手都会清空这些日志，追踪被提升对象的子引用。
3. 根扫描后若没有待跟踪的子引用，直接完成弱引用清理并进入清扫，省去第二次握手。否则终止握手收齐隐藏日志并排空标记队列，清空失效弱槽。旧对象地址在此之前不能复用。恢复业务线程后，执行回收的线程把标记图转换成下一轮的存活位图，复用空闲区间。单线程与多线程在无硬限额时，自动收集可缓存至多一个分配窗口的普通空页，上限 16 MiB；整轮未使用的空页及独占大页直接归还。手动收集主动清掉本轮快照中的空页。cached_bytes_ 表示当前未租用的缓存字节，reused_pages_ 记录累计复用页数。每个分配缓存有四个页槽。大对象独占 span。
4. 增长窗口取最近存活槽字节的两倍和配置下限中的较大者，并受限额约束。多线程无硬上限、配置下限至少 4 MiB 且存活槽至少 64 KiB 时，窗口下限还会参考近期申请页的线程数，每线程 2 MiB，最多按 8 条线程计算。提高吞吐可能增加 RSS。并发分配在耗尽部分窗口时可等待回收进度。此等待不计入暂停统计。吞吐和业务延迟应同时在实际负载下测量。

协作式安全点没有硬实时保证。大量根、密集弱引用、终止期间新发现的子图或慢线程都会延长暂停。单个大数组的扫描尚未分片。辅助线程不会分割单个对象，也不保证任意工作负载都能加速。没有移动压缩、任意析构、通用 STL 容器扫描或进程级 RSS 保证。

## 选择线程模式

修改仓库根目录的 `xmake.config.lua`，重新运行 `xmake f` 后构建。根项目和从 components/memora 启动的独立构建读取同一项设置。

```lua
XOS_MEMORA_THREAD_MODE = "auto"
```

| 设置值 | 编译出的版本 |
|---|---|
| `"single"` | 纯单线程，当前线程同步回收，不创建后台线程，也不提供 Spawn |
| `"multi"` | 多线程共享堆，支持后台回收、并行标记和 Spawn，要求平台支持 C++ 线程 |
| `"auto"` | 默认值，Wasm、WASI、Emscripten 选择单线程，其他平台选择多线程 |

命令行 `--memora_single_thread=y` 强制单线程，`--memora_single_thread=n` 强制多线程，优先于文件中的有效设置。此前显式指定过命令行模式时，可用 `xmake f -c` 带上需要保留的其他配置参数重新配置。运行 `xmake show -t memora` 查看最终的 MEMORA_SINGLE_THREAD 宏。不要混用两种版本的库和头文件编译选项。

单线程也能运行 `memora_bench`，工作线程数参数须为 1。多线程专用基准只在多线程配置下注册。多线程构建中把 Heap 的标记线程数设为 1 只关闭并行标记，后台回收仍运行。

## 构建与验证

在仓库根配置 `--memora_only=y`，或从 components/memora 独立配置 xmake。链接目标 memora。CMake 支持 add_subdirectory 和 XOS::Memora。仅需宿主式 C++20 运行库，线程模式需要 std::thread、互斥量和条件变量。无线程平台显式选择 `--memora_single_thread=y` 或 `-DMEMORA_SINGLE_THREAD=ON`。所有翻译单元必须使用一致的 MEMORA_SINGLE_THREAD 和 MEMORA_EXPLICIT_INDEX。非平坦地址平台设置 MEMORA_EXPLICIT_INDEX=1，直接存储槽下标。无 uintptr_t 或 CHERI 纯能力指针平台默认走显式下标。

```sh
python3 benchmark/run-clean.py --memora_only=y -m release
python3 benchmark/run-clean.py --memora_only=y --memora_single_thread=y -m debug
python3 benchmark/run-clean.py --memora_only=y -m release -- xmake build memora_bench
```

### Windows 安装与接入

在仓库根目录用 PowerShell 构建、测试和安装 SDK。

```powershell
cmake -S components/memora -B build/memora -DMEMORA_BUILD_TESTS=ON
cmake --build build/memora --config Release
ctest --test-dir build/memora -C Release --output-on-failure
cmake --install build/memora --config Release --prefix build/memora-sdk
```

将安装目录的绝对路径加入使用方的 `CMAKE_PREFIX_PATH`。导出的目标会传递 C++20 要求、线程模式和构建时显式启用的槽下标设置。

```cmake
find_package(XOSMemora CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE XOS::Memora)
```

可用 CMake 的 `-DMEMORA_EXPLICIT_INDEX=ON` 或 xmake 的 `--memora_explicit_index=y` 强制存储槽下标。未开启时沿用平台默认值。MSVC 报 `LNK2038` 并指出 Memora 宏不匹配时，请统一库和应用的配置后重新编译。应用可以先包含 `windows.h`，无需为 Memora 禁用 Windows 的 `min` 和 `max` 宏。

### 性能对照

对照测试位于 benchmark/memora。运行下面的命令会在临时目录编译两个程序，将逐轮 CSV 写入当前目录。第三种场景使用一个共享热点引用，其他场景由各线程在同一堆内维护独立根集。

```sh
python3 benchmark/run-clean.py --memora_only=y -m release -- sh -ec '
    dir="$NXR_TEST_RUN_DIR"
    clang++ -O3 -DNDEBUG -std=c++20 -pthread -I. components/memora/*.cc benchmark/memora/throughput.cc -o "$dir/cpp"
    go build -o "$dir/go-test" benchmark/memora/throughput.go
    python3 benchmark/memora/compare.py "$dir/cpp" "$dir/go-test" memora-go.csv
'
```

每个子进程都执行结果校验和末次强制 GC。CSV 的 span_peak_or_go_heap_sys 两列含义不同，请用 rss_bytes 比较进程内存。Go 的暂停数据取运行库最近最多 256 个周期，Memora 统计全部握手，不能直接等同比较。


### CPU 开销

多线程构建增加了 `memora_cpu` 目标。默认驱动先预热一次，再测九轮。比较两版时用本次相同的基准源码分别链接两版库，再传入 `--baseline` 和 `--baseline-publication` 指定旧版的两个可执行文件。

```sh
python3 benchmark/run-clean.py --memora_only=y -m release -- sh -ec '
    dir="$NXR_TEST_RUN_DIR"
    clang++ -O3 -DNDEBUG -std=c++20 -pthread -I. components/memora/*.cc benchmark/memora/cpu.cc -o "$dir/cpu"
    clang++ -O3 -DNDEBUG -std=c++20 -pthread -I. components/memora/*.cc benchmark/memora/throughput.cc -o "$dir/publish"
    python3 -B benchmark/memora/compare-cpu.py "$dir/cpu" memora-cpu.csv --publication "$dir/publish"
'
```

- `interval_cpu_seconds` 累计计时区间内整个进程的 CPU 时间，包含 GC 和业务线程。对象图构建、两次预热回收和最终校验在区间外。`elapsed_seconds` 是区间实际耗时。多核并行时 CPU 时间可以大于实际耗时。
- `idle` 进入原生区域休眠，参数为毫秒。`native` 重复进出原生区域。`requests` 连续异步请求，最后等待一次同步回收。`manual` 对一个存活节点重复完整同步回收。
- `sparse` 每 2048 次分配保留一个节点，共 128 个根。`dense` 保留 131072 条长度为 8 的带回边链。`strong` 和 `weak` 让多个线程通过同一持久或弱句柄读取并核对子节点，计入读线程启动和退出，目标始终存活。
- `publish` 复用持续分配和引用替换基准。该场景用 `process_cpu_seconds` 统计整个子进程的 CPU 时间，包括启动和退出。该列及进程峰值 RSS 由支持 wait4 的 macOS 和 Linux 提供，其他平台留空。以固定工作量对照，避免将减少并行度误判为业务提速。

### 单独比较分配和回收

```sh
python3 benchmark/run-clean.py --memora_only=y -m release -- sh -ec '
    dir="$NXR_TEST_RUN_DIR"
    clang++ -O3 -DNDEBUG -std=c++20 -pthread -I. components/memora/*.cc benchmark/memora/allocation.cc -o "$dir/alloc"
    go build -o "$dir/go-alloc" benchmark/memora/allocation.go
    python3 -B benchmark/memora/compare-allocation.py "$dir/alloc" "$dir/go-alloc" memora-allocation.csv
'
```

每个值有四个 64 位整数。system 使用 make_unique 和 reset，对每个对象调用普通 new 和 delete。local 使用逐个局部根，batch 使用 Generate，Go 使用逐个独立逃逸的对象。batch-fresh 每次通过 Get 保留一个跨越 Clear 的根，保证下一批全部使用新分配。batch 允许自动复用。带 -reuse 的系统、Go 和 Java 对照组会在首轮分配后逐轮覆盖全部字段。每批在全部对象存活时校验四个字段，再释放引用。GC 实现包含最后一次同步回收。summed_allocation_seconds 是各线程分配循环耗时之和，可能超过墙钟时间。wall_seconds 包括校验、放开所有权和最终回收。两项不能相减来估算 GC 时间。


## 复现 Go、Java G1、系统分配器对照

需要 Go、JDK 21、Python 3 和支持 C++20 的 Clang。先把对应 JDK 的 bin 放入 PATH。下列脚本在仓库根执行，构建目录随测试清理，CSV 留在当前目录。未安装 JDK 时去掉 javac 和各行的 `--java "$dir"`。

```sh
python3 benchmark/run-clean.py --memora_only=y -m release -- sh -ec '
    dir="$NXR_TEST_RUN_DIR"
    for bench in mark throughput allocation; do
        clang++ -O3 -DNDEBUG -std=c++20 -pthread -I. components/memora/*.cc "benchmark/memora/$bench.cc" -o "$dir/$bench"
        go build -o "$dir/go-$bench" "benchmark/memora/$bench.go"
    done
    javac -d "$dir" benchmark/memora/MemoraBench.java
    python3 -B benchmark/memora/compare-mark.py "$dir/mark" "$dir/go-mark" memora-mark.csv --java "$dir" --trials 7
    python3 -B benchmark/memora/compare.py "$dir/throughput" "$dir/go-throughput" memora-publication.csv --java "$dir" --rounds 7
    python3 -B benchmark/memora/compare-allocation.py "$dir/allocation" "$dir/go-allocation" memora-lifetimes.csv --java "$dir" --trials 7
'
```

mark 保持 131072 条各含 8 个节点的链，每个子节点都有指回根的边。先预热两轮，再计时 12 次完整同步回收，结束后校验整张图。此处比较完整显式回收耗时，三种运行库的回收行为和附加工作不同，不能视为纯标记速度或业务延迟。其余两项包含末次同步回收，Java 进程额外预热三次。比较复用时应对照同样复用的路径。Go 和 Java 仅为基准依赖。
