# Cache Disk 磁盘缓存

用一个 `XOS::CacheDisk::Cache` 管理一个本地目录。小对象直接用 `Put` 和 `Get`，大文件按偏移用 `Write` 和 `Read`，下载片段可能乱序到达时用 `WriteSparse` 和 `Available`。完整声明见 [cache.h](cache.h)。

## 接入 xmake

仓库根项目已经注册 `cache-disk`。在使用缓存的目标中加入以下配置。

```lua
target("my_app")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_files("main.cc")
    add_deps("cache-disk")
target_end()
```

独立项目可以在声明目标前用 `includes("路径/components/cache-disk/xmake.lua")` 加载模块。需要 C++20、可写的本地文件系统和支持事务、外键、触发器的 SQLite 3.24 或更新版本。原生 Linux 需要安装 SQLite 开发包，Apple 平台使用 SDK，其他目标的依赖选择见 [xmake.lua](xmake.lua)。

## 最小示例

下面的程序可直接保存为 `main.cc`。首次运行写入缓存，第二次运行从同一目录读回。实际应用应把相对路径换成应用有写权限的缓存目录。

```cpp
#include "components/cache-disk/cache.h"

#include <exception>
#include <iostream>

int main() {
    try {
        XOS::CacheDisk::Cache cache("app-cache", 64LL << 20);
        if (auto value = cache.Get("welcome")) {
            std::cout << *value << '\n';
        } else {
            cache.Put("welcome", "hello");
            std::cout << "cached\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

- 目录不存在时自动创建。默认容量为 256 MiB。写入成功返回时事务已经提交，最后一个缓存、句柄或任务释放后关闭连接。
- 键不能为空。键和值都支持二进制数据，含零字节时传入带长度的 `std::string_view` 或 `std::string`。输入只需在调用期间有效，读取结果拥有自己的存储。
- `Get` 返回 `std::optional<std::string>`。键不存在时返回 `std::nullopt`，键存在但流为空时返回有值的空字符串。使用 `if (value)` 判断命中。
- `Put` 自动创建条目，已存在时只替换指定流。需要占用一个新键时用 `Create(key)`，重复创建返回 `false` 并保留旧内容。`Remove(key)` 删除该键的所有流，返回是否实际删除。

## 分块读取与覆盖写入

以下片段假定已有上面的 `cache` 实例。每个键有三个独立的普通流，索引为 0、1、2，默认使用 0。下例将响应头和正文分别放在流 0 和流 1。

```cpp
cache.Put("page", "text/plain");
cache.Put("page", "abcdef", 1);
cache.Write("page", 2, "XY", 1);
auto part = cache.Read("page", 1, 3, 1);       // "bXY"
cache.Write("page", 4, "!", 1, true);         // "abXY!"
auto info = cache.Inspect("page");            // info->sizes_[1] == 5
```

偏移和长度均以字节计，起点为 0。覆盖写默认保留尾部，最后一个参数为 `true` 时将流截断到本次写入末尾。写到流末尾以外的区域会补零，间隙占用逻辑额度。读取遇到末尾会返回实际读到的字节，起点已达末尾时返回空字符串。底层块最大 32 KiB，调用者无需对齐。

## 乱序下载与稀疏区间

稀疏条目只能使用普通控制流 0 和稀疏数据区。写过普通流 1、2 的条目不能切换到稀疏模式，反向切换也会抛出 `std::logic_error`。需要更换模式时删除并重建条目。用它区分尚未下载的空洞和内容恰好为零的字节。普通的 `Get` 只读取普通流。

```cpp
cache.Remove("video");
cache.WriteSparse("video", 5, "world");
auto range = cache.Available("video", 0, 10);  // {5, 5}
auto gap = cache.ReadSparse("video", 0, 10);   // ""
cache.WriteSparse("video", 0, "hello");
auto data = cache.ReadSparse("video", 0, 10);  // "helloworld"
```

`Available(key, offset, length)` 在指定窗口内查找第一段连续数据，返回值的 `first` 是绝对起点，`second` 是连续字节数。窗口内无数据时返回 `std::nullopt`。`ReadSparse` 必须从指定起点开始，遇到第一个空洞就停止。重叠写入以后一次为准，空洞不计入容量。稀疏写入必须包含至少一个字节。

## 条目句柄和删除

使用句柄时包含 `components/cache-disk/entry.h`。同一个键可能被其他线程删除并重新创建。需要在多次 I/O 中操作同一份数据时，用句柄锁定条目的身份。

```cpp
bool created = false;
auto old = cache.OpenOrCreate("asset", &created);
old->Write(0, "old", 0, true);
old->Doom();
auto fresh = cache.CreateEntry("asset");
fresh->Write(0, "new");
auto previous = old->Read(0, 3);    // "old"
auto current = cache.Get("asset");  // "new"
old.reset();
```

- `Open(key)` 只打开现有条目，未命中返回空指针。`CreateEntry(key)` 仅在键不存在时创建并返回句柄。需要一次完成查找和创建时用 `OpenOrCreate(key, &created)`，第二个参数可省略。
- `Doom()`、`Remove`、`Clear` 和淘汰会立即从查询、枚举和额度统计中移除条目。已有句柄仍可读写旧数据，再次调用旧句柄的 `Doom()` 不影响新条目。最后一个句柄及其在途任务释放后才回收旧数据，长时间持有句柄会增加实际磁盘占用。
- 句柄是 `std::shared_ptr<Entry>`，用 `reset()` 或离开作用域关闭。通过 `Key()`、`Inspect()`、`CouldBeSparse()` 查询元数据。用 `SetHint(0..3)` 保存两位提示，`cache.Hint(key)` 可直接查询内存索引，未命中返回 0。提示只用于优化，不能作为正确性判断依据。

## 异步操作和取消

使用 `entry.h` 后可以用 `IoQueue` 把磁盘操作提交到后台。以下代码在调用线程接收回调。生产环境应长时间复用队列，在主循环中调用非阻塞的 `Poll()`。示例用 `Drain()` 等待已提交的任务和回调。

```cpp
XOS::CacheDisk::IoQueue queue;
auto file = cache.OpenOrCreate("download");
auto written = file->WriteSparseAsync(queue, 4096, "data");
queue.Then(std::move(written), [](std::future<std::size_t> result) {
    try {
        std::cout << result.get() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
});
file.reset();
queue.Drain();
```

普通流使用 `ReadAsync` 和 `WriteAsync`，稀疏流使用 `ReadSparseAsync`、`WriteSparseAsync` 和 `AvailableAsync`。调用方可以直接消费 future，也可以将它交给 `Then` 一次。释放句柄不会取消已提交的操作。

同一条目的稀疏操作一次只能有一个，包括通过键直接访问。需要提前停止时，调用 `file->CancelSparseIO()`。取消在分块处理和提交前检查，已提交的数据不会撤销。取消成功时 future 抛出错误码为 `std::errc::operation_canceled` 的 `std::system_error`，回调仍会收到这个结果。用 `ReadyForSparseIO()` 查询是否空闲，或将 `WhenReady()` 交给 `queue.Then`，等原事务完成后再提交下一次操作。

后端的打开、删除、统计等操作可以用 `cache.Post(queue, work, callback, priority)`。同优先级按提交顺序处理，较大的优先级先执行，已开始的工作不会被抢占。所有公开缓存副本都释放后，后端回调会被抑制。条目操作独立完成。

```cpp
cache.Post(queue,
    [](XOS::CacheDisk::Cache& backend) { return backend.Count(); },
    [](std::future<std::int64_t> count) {
        try {
            std::cout << count.get() << '\n';
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
        }
    }, 1);
queue.Drain();
```

在创建队列的线程注册和派发回调、销毁队列。传入的任务应按值捕获输入，回调应自行处理异常，不能在回调中销毁队列。队列析构会等待剩余任务并派发已注册回调。不要在工作线程内等待同一个队列后面的任务。

## 逐条遍历

包含 `components/cache-disk/iterator.h`。迭代器按需打开条目，遍历本身不改变淘汰顺序。并发修改可能使未访问的条目被跳过或替换。只要键列表时用 `Keys()` 获取快照。

```cpp
auto cursor = cache.Iterate();
while (auto item = cursor.Next()) {
    std::cout << item->Key() << '\n';
}
```

## 容量、淘汰与清理

| 操作 | 行为 |
| --- | --- |
| `Size()`、`Capacity()` | 查询已用逻辑字节和当前上限 |
| `Resize(bytes)` | 修改容量，必要时立即淘汰最近最少使用的整个条目 |
| `Count()`、`Keys()` | 查询条目数，或按最近使用时间从新到旧返回键快照 |
| `Inspect(key)` | 返回三个普通流长度、稀疏有效字节数和最后访问时间，未命中返回空值 |
| `Touch(key)` | 外部缓存命中时刷新该键的淘汰顺序，键不存在返回 false |
| `Size(begin, end)`、`Clear(begin, end)` | 统计或删除最后访问时间位于左闭右开区间内的条目，单位为 Unix 微秒 |
| `GetStats()` | 查询可见条目数、已用容量、上限，以及本次连接的读取命中、未命中、写入和淘汰计数 |
| `MaxFileSize(key)` | 查询其他流为空时，普通流可占用的最大逻辑长度 |
| `Idle()` | 空闲时请求 SQLite 释放可回收的页缓存 |
| `Clear()` | 清空所有条目，保留数据库和容量设置 |

容量按键长度、三个普通流的逻辑长度和已存稀疏字节之和计算。SQLite 页、索引及事务日志还会占用磁盘空间。读取命中和写入会刷新淘汰顺序，查询元数据不会。单条记录超过容量时写入回滚，原有数据保留。

构造时传入容量 0 会根据剩余空间的 10% 选择额度，范围为 1 MiB 到 1 GiB。`Resize(0)` 将额度收缩至 1 字节。只需要会话内缓存时可用 `auto memory = XOS::CacheDisk::Cache::Memory();`，默认 32 MiB，各次创建相互隔离。

## 并发和异常

直接调用同步完成。缓存可以跨线程共享，销毁实例前应等待对该实例的直接调用结束。同一进程内打开同一目录的实例共享连接和容量，每次构造都会重新应用传入的上限，建议使用同一个配置。数据库由一个进程独占，其他进程应使用不同目录。单次数据写入保证原子性，多个调用之间其他线程仍可修改或淘汰条目。

非法流号、空键、负容量或越界区间抛出 `std::invalid_argument`。单条超限抛出 `std::length_error`。文件系统、SQLite 和校验失败可通过 `std::runtime_error` 捕获。块校验失败时可删除对应键并从源重新获取。缓存适合保存可再生数据。

## 构建与验证

在仓库根目录执行以下命令。第一条在临时目录构建和运行测试，后两条用于单独构建静态库。

```sh
python3 benchmark/run-clean.py --cache_disk_only=y
xmake f --cache_disk_only=y
xmake build cache-disk
```

只验证模块自己的 xmake 入口时，在仓库根目录运行以下命令。

```sh
python3 benchmark/run-clean.py -P components/cache-disk -- xmake test -P components/cache-disk
```

[测试代码](../../benchmark/cache-disk/cache-tests.cc) 覆盖重启、跨块写入、稀疏区间、容量回滚、校验损坏、并发访问、句柄生命周期、回调和取消。macOS arm64 和 Rosetta 下的 x86_64 测试已通过。iOS、tvOS、watchOS 和 visionOS 已用 Xcode SDK 交叉编译并链接，尚未在设备上运行。其他目标仍需验证。

## 与 Chromium 的对应关系

本模块对照 [Chromium disk_cache.h](https://chromium.googlesource.com/chromium/src/+/lkgr/net/disk_cache/disk_cache.h) 实现应用层缓存操作。内部使用独立的 SQLite 数据库 `cache-v1.sqlite3`，请使用应用自己的目录。

| Chromium 接口 | 本模块 |
| --- | --- |
| OpenEntry、CreateEntry、OpenOrCreateEntry | Open、CreateEntry、OpenOrCreate |
| DoomEntry、DoomAllEntries、DoomEntriesBetween、DoomEntriesSince | Remove、Clear()、Clear(begin, end)、Clear(begin) |
| CalculateSizeOfAllEntries、CalculateSizeOfEntriesBetween、GetEntryCount | Size()、Size(begin, end)、Count() |
| CreateIterator、OpenNextEntry | Iterate、Next |
| OnExternalCacheHit、OnBrowserIdle、SetMaxBytes | Touch、Idle、Resize |
| GetDataSize、GetLastUsed、GetKey | Inspect().sizes_、Inspect().last_used_、Key |
| ReadData、WriteData、GetAvailableRange | Read、Write、Available |
| ReadSparseData、WriteSparseData、CancelSparseIO | ReadSparse、WriteSparse、CancelSparseIO |
| Close、Doom | 释放 shared_ptr、Doom |

本模块没有实现 Chrome 的磁盘文件格式、已有浏览器缓存导入、NetLog 或加密委托。应用通过 C++ 异常、future 和显式派发队列处理结果。调度、容量估算与淘汰策略由本模块实现，未验证与 Chromium 的性能和所有后端行为一致。
