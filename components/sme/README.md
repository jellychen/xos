# SME 跨进程共享内存

SME 让同一台机器上的多个 C++20 进程共享数据。发送方可以直接在共享内存中生成一帧，多个接收方各自读取同一帧。只需要链接 `sme`，无需后台守护进程、Rust、iceoryx2 或仓库的其他组件。

## 先发一条消息

在 xmake 的应用目标里加上 `add_deps("sme")`。两个进程使用同一服务名。先启动接收端，再启动发送端。

**接收端**

```cpp
#include <sme/sme.h>

#include <chrono>
#include <iostream>

int main() {
    auto reader = XOS::Sme::Subscribe("camera/preview");
    if (!reader) {
        std::cerr << reader.GetError().message() << '\n';
        return 1;
    }
    std::cout << "接收端已就绪" << std::endl;
    auto sample = reader->Receive(std::chrono::seconds(30));
    if (!sample) {
        std::cerr << sample.GetError().message() << '\n';
        return 1;
    }
    std::cout << sample->Text() << '\n';
}
```

**发送端**

```cpp
#include <sme/sme.h>

#include <iostream>

int main() {
    auto sender = XOS::Sme::Publish("camera/preview");
    if (!sender) {
        std::cerr << sender.GetError().message() << '\n';
        return 1;
    }
    auto sent = sender->Send("hello");
    if (!sent) {
        std::cerr << sent.GetError().message() << '\n';
        return 1;
    }
}
```

接收端会打印 `hello`。默认只投递给发送时已连接的订阅者。发送成功表示消息已提交，接收进程可能还没读取。没有订阅者且未启用历史时，消息会直接释放。要让晚加入的读者也拿到最近一条数据，可以设置 `history_ = 1` 并保持服务存活。

## 大数据直接写入共享内存

例如一个进程采集 3840 × 2160 的 RGBA 图像，另一个进程读取。两端用相同的参数打开服务。

```cpp
#include <sme/sme.h>

#include <algorithm>
#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

int main(int argc, char**) {
    XOS::Sme::Options options;
    options.capacity_ = 3840 * 2160 * 4;
    options.slots_    = 3;
    options.depth_    = 2;

    if (argc == 1) {
        auto reader = XOS::Sme::Subscribe("video/rgba", options);
        if (!reader) {
            std::cerr << reader.GetError().message() << '\n';
            return 1;
        }
        std::cout << "等待图像" << std::endl;
        auto frame = reader->Receive(30s);
        if (!frame) {
            std::cerr << frame.GetError().message() << '\n';
            return 1;
        }
        auto bytes = frame->Bytes();
        if (bytes.size() != options.capacity_) {
            return 1;
        }
        std::cout << bytes.size() << " bytes, first = " << std::to_integer<unsigned>(bytes.front())
                  << '\n';
        return 0;
    }

    auto writer = XOS::Sme::Publish("video/rgba", options);
    if (!writer) {
        std::cerr << writer.GetError().message() << '\n';
        return 1;
    }
    auto frame = writer->Borrow(options.capacity_, 1s);
    if (!frame) {
        std::cerr << frame.GetError().message() << '\n';
        return 1;
    }
    std::ranges::fill(frame->Bytes(), std::byte{42});
    auto sent = frame->Send(0, 1s);
    if (!sent) {
        std::cerr << sent.GetError().message() << '\n';
        return 1;
    }
}
```

把程序编译为 `frames`，先运行 `./frames`，看到“等待图像”后在另一个终端运行 `./frames send`。预期输出为 `33177600 bytes, first = 42`。实际应用中把填充操作替换为采集或解码函数，直接写入 `frame->Bytes().data()`，长度为 `frame->Bytes().size()`。

- **直接生成数据**时用 `Borrow(字节数)`，填满返回的区间后调用 `Send()`。借出的内容可能来自上一次使用，提交前必须初始化全部有效字节。
- **已有数据**可以用 `Send("文本")` 或 `SendCopy(std::as_bytes(std::span(buffer)))`。这两个入口会将数据复制一次到共享区。接收者直接借用共享区。
- **所有权**由 `Loan` 和 `Sample` 管理。发送成功后立即停止使用写视图。发送失败时可以保留原来的 loan 重试。未发送的 loan 在析构时归还。所有读者释放 sample 后，对应槽位才有可能重用。
- **跨线程处理**时把整个 sample 移交给工作线程。仅传 `Bytes()`、`Text()` 或裸指针无法延长数据寿命。建议先把 `Receive()` 的结果存入局部变量再取视图。
- **二进制格式**由进程双方约定。可以传像素、编码帧或具有明确字节布局的结构。不要把裸指针、`std::vector` 或 `std::string` 对象本身放进共享区。

## 共享数据引用

**一个进程写一次，两个进程直接读同一份 4 MiB 数据。** 发送端调用 `loan->Send()` 后，SME 把同一个共享内存槽位的编号放进两个订阅者各自的队列。每个接收端用 `Receive()` 取得自己的 `Sample`，再通过 `sample.Bytes()` 直接读取共享区。每个进程的映射地址可能不同，跨进程无需传递裸指针。

这个示例只分配一个槽位，方便观察最后一个读者何时释放数据。将下面的程序保存为仓库根目录下的 `shared-ref.cc`。

```cpp
#include <sme/sme.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <span>

using namespace std::chrono_literals;

int main(int argc, char**) {
    XOS::Sme::Options options;
    options.capacity_ = 4 * 1024 * 1024;
    options.slots_    = 1;
    options.depth_    = 1;

    if (argc == 1) {
        auto reader = XOS::Sme::Subscribe("demo/shared-ref", options);
        if (!reader) {
            std::cerr << reader.GetError().message() << '\n';
            return 1;
        }
        std::cout << "接收端已就绪" << std::endl;
        auto received = reader->Receive(60s);
        if (!received) {
            std::cerr << received.GetError().message() << '\n';
            return 1;
        }

        const XOS::Sme::Sample&    sample = received.GetValue();
        std::span<const std::byte> bytes  = sample.Bytes();
        if (bytes.size() != options.capacity_) {
            return 1;
        }
        std::cout << "seq=" << sample.Info().sequence_ << ", size=" << bytes.size()
                  << ", first=" << std::to_integer<unsigned>(bytes.front()) << std::endl;
        std::cout << "按回车释放引用" << std::endl;
        std::cin.get();
        return 0;
    }

    auto writer = XOS::Sme::Publish("demo/shared-ref", options);
    if (!writer) {
        std::cerr << writer.GetError().message() << '\n';
        return 1;
    }
    auto loan = writer->Borrow(options.capacity_, 1s);
    if (!loan) {
        std::cerr << loan.GetError().message() << '\n';
        return 1;
    }
    std::ranges::fill(loan->Bytes(), std::byte{42});
    auto sent = loan->Send();
    if (!sent) {
        std::cerr << sent.GetError().message() << '\n';
        return 1;
    }
    std::cout << "已发布 seq=" << sent.GetValue() << "，等待槽位归还" << std::endl;
    auto next = writer->Borrow(options.capacity_, 60s);
    if (!next) {
        std::cerr << next.GetError().message() << '\n';
        return 1;
    }
    std::cout << "槽位已可复用" << std::endl;
}
```

在 macOS 或 Linux 上，从仓库根目录编译示例。

```sh
cmake -S components/sme -B build/sme -DCMAKE_BUILD_TYPE=Release
cmake --build build/sme --config Release
c++ -std=c++20 -O2 -Icomponents shared-ref.cc build/sme/libsme.a -pthread -o shared-ref
```

1. 在终端 A 和 B 各运行一次 `./shared-ref`，等两边都显示“接收端已就绪”。
2. 在终端 C 运行 `./shared-ref send`。全新服务的两个读者都会打印 `seq=1, size=4194304, first=42`。
3. 在 A 按回车。B 仍持有引用，C 的第二次 `Borrow()` 会继续等待。在 60 秒内再到 B 按回车，C 才会打印“槽位已可复用”。

**让 `received` 活到读取结束。** 它持有 `Sample`，局部引用 `sample` 和只读视图 `bytes` 都不会延长其寿命。若要交给工作线程处理，用 `std::move(received).GetValue()` 将样本移入线程持有的对象，再从那个对象取视图。发送方在 `Send()` 成功后也必须停止使用原来的写视图。

## 其他通信方式

以下片段假设已包含 `<sme/sme.h>`，并启用 `using namespace std::chrono_literals;`。为便于演示，两端放在同一段函数中，可以分到两个进程运行。调用 `->` 和 `GetValue()` 前要检查结果。

### 自动发现已有服务

如果发送端已经运行，接收端可以用 `Discover()` 取得现有服务配置，直接加入。发现操作仅映射控制区，不占用接收端口。以下片段先建一个非默认容量的服务，实际使用时可以去掉创建发布端的部分，让另一进程负责发布。

```cpp
XOS::Sme::Options options;
options.capacity_ = 1024 * 1024;
auto sender       = XOS::Sme::Publish("video/discovery", options);
if (!sender) {
    return 1;
}

auto services = XOS::Sme::Discover();
if (!services) {
    return 1;
}
for (const auto& service : services.GetValue()) {
    if (service.name_ == "video/discovery" &&
        service.pattern_ == XOS::Sme::Pattern::PUBLISH_SUBSCRIBE) {
        auto reader = XOS::Sme::Subscribe(service.name_, service.options_);
        if (!reader) {
            return 1;
        }
        return reader->Peers().empty() ? 1 : 0;
    }
}
return 1;
```

指定域和目录时使用 `Discover(options.domain_, options.directory_)`。返回的是当前快照，服务可能在打开前退出。发现得到的配置默认只加入已有服务。

### 请求与响应

```cpp
auto server = XOS::Sme::Serve("compute");
auto client = XOS::Sme::Connect("compute");
if (!server || !client) {
    return 1;
}
auto id      = client->Send("start");
auto request = server->Receive(1s);
auto answer  = server->Borrow(1);
if (!id || !request || !answer) {
    return 1;
}
answer->Bytes()[0] = std::byte{7};
auto sent          = server->Respond(request.GetValue(), std::move(answer).GetValue());
if (!sent) {
    return 1;
}
auto result = client->Receive(1s, id.GetValue());
if (!result || result->Bytes().size() != 1 || result->Bytes()[0] != std::byte{7}) {
    return 1;
}
```

请求广播给已连接的服务端。服务端持有请求样本时可以连续发送多个响应。每个响应仅投递给发起请求的客户端。`Receive(1s, id)` 按请求编号取响应，`Receive(1s)` 按到达顺序取任意响应。请求与响应共用内存池，要给响应预留空槽。

### 事件与定时器

```cpp
auto listener = XOS::Sme::Listen("render");
auto signal   = XOS::Sme::Notifier("render");
if (!listener || !signal) {
    return 1;
}
XOS::Sme::WaitSet wait;
auto              event = wait.Attach(listener.GetValue());
auto              timer = wait.Every(1s);
if (!signal->Notify(42)) {
    return 1;
}
auto ready = wait.Wait(2s);
if (ready && ready.GetValue() == event) {
    auto message = listener->Receive();
    if (!message || message->Info().key_ != 42) {
        return 1;
    }
} else if (ready && ready.GetValue() == timer) {
    return 0;
}
```

单个事件源直接调用 `listener->Receive(1s)` 即可。等待集轮询多个队列和定时器，返回就绪索引，调用方自行取消息。`Clear()` 释放等待集持有的端口。

### 黑板共享最新状态

```cpp
auto writer = XOS::Sme::Writer("state");
auto reader = XOS::Sme::Reader("state");
if (!writer || !reader || !writer->Send("ready", 7)) {
    return 1;
}
auto state = reader->Read(7);
if (!state || state->Text() != "ready") {
    return 1;
}
auto revision = state->Info().sequence_;
if (!writer->Send("running", 7)) {
    return 1;
}
auto next = reader->Read(7, 1s, revision);
if (!next || next->Text() != "running") {
    return 1;
}
```

同一服务只允许一个写者。每个键保留一个最新值，读取不会删除它。旧值在所有读者释放前仍然有效。至少为更新留一个空槽。黑板目前没有删除键的接口。

## 选择容量和等待策略

| 参数 | 默认值 | 用法 |
| --- | --- | --- |
| `capacity_` | 64 KiB | 单条消息最大字节数，实际借用长度可变。事件不分配载荷 |
| `slots_` | 8 | 物理槽位总数，范围 1 到 256 |
| `depth_` | 4 | 每个接收端最多排队多少条，不超过槽位数 |
| `history_` | 0 | 发布订阅服务为新订阅者保留的消息数，不超过队列深度且小于槽位数 |
| `max_ports_` | 32 | 一个服务最多能同时打开的端口数，范围 1 到 32 |
| `max_loans_` / `max_borrows_` | 1 / 4 | 单个端口同时持有的可写槽位数和可读样本数上限 |
| `overflow_` | `Overflow::REJECT` | 任一队列满时整次发送失败或等待。可选 `DROP_OLDEST` 丢弃最早未读项，或 `SKIP` 跳过已满队列 |
| `spin_count_` | 4096 | 定时等待时先主动检查的次数。设为 0 更适合低频业务 |
| `mode_` | `OpenMode::OPEN_OR_CREATE` | 可选 `CREATE` 只创建或 `OPEN` 只加入 |
| `domain_` / `directory_` | 0 / 系统临时目录 | 隔离不同应用。容器或移动端可指定双方都有权限的本地目录 |
| `schema_` / `attributes_` | 0 / 空 | 业务格式版本和服务元数据，加入时精确匹配 |
| `node_` | 空 | 本端标签。`port->Peers()` 返回同一服务的端口、队列长度和丢弃计数 |

同一个服务由目录、域、名称和通信模式确定。两端的容量、槽位数、队列深度、历史、端口总数、溢出策略、格式和元数据必须一致。端口标签、借用限制、等待策略和打开方式可以不同。

共享区大小约为每槽容量向上对齐到 64 字节后乘以槽数，再加控制区。上面 4K 图像示例的三个槽位约占 95 MiB。多个读者引用同一份物理载荷。需要考虑最慢读者保留的样本、历史、积压和下一次写入。即使选择丢弃策略，也必须有空槽才能先借到写入空间。

## 常见返回值

大部分调用返回 `Result<T>`。成功时用 `->` 或 `GetValue()`，失败时用 `GetError()` 取得 `std::error_code`。不传超时参数时只尝试一次。

| 错误 | 处理方式 |
| --- | --- |
| `resource_unavailable_try_again` | 当前无消息、无空槽、队列满或借用数超限。释放已有样本或使用带超时的调用 |
| `timed_out` | 等待预算耗尽。确认服务名、进程、启动顺序和读者速度 |
| `message_size` | 本次请求超过 `capacity_`。关闭旧服务后让各端一起提高容量 |
| `protocol_error` | 共享布局版本或两端参数不匹配 |
| `not_connected` | 当前没有服务端，或发起请求的客户端已经退出 |
| `operation_not_supported` | 构建目标缺少原生共享内存后端 |

## 平台和生命周期

| 平台 | 实现 |
| --- | --- |
| macOS、iOS 系列、tvOS、watchOS、visionOS | [Apple 等待](platform/apple)与 [POSIX 映射](platform/posix)。新系统用共享地址等待，旧系统短暂休眠后复查 |
| Linux、Android 等 Linux 内核目标 | [Linux futex](platform/linux)与 [POSIX 映射](platform/posix) |
| Windows 桌面 | [文件映射、字节范围锁和命名事件](platform/windows) |
| 具备独立打开文件锁语义的其他 Unix 系统 | [POSIX 后端](platform/posix)，要求支持 `flock`、`mmap(MAP_SHARED)`、`O_NOFOLLOW` 和 `O_CLOEXEC` |
| WASI、浏览器、无相应进程能力的目标 | [不可用后端](platform/portable)。`IsCurrentSystemSupported()` 返回 `UNSUPPORTED` |

平台目录按操作系统和共用的 POSIX 能力组织。实际可用性还取决于 SDK、文件系统与应用沙箱。仅供同机、同用户、互相信任的进程使用。两端必须能访问同一个本地目录，不能在运行中替换或截断映射文件。Linux 如需使用内存文件系统，可把双方的 `directory_` 指向容量充足的 `/dev/shm`。默认临时目录可能位于磁盘上。

数据以文件映射共享，控制信息使用进程共享的原子字和短临界区。写入、读取载荷时不持有元数据锁。等待预算针对资源等待，受进程调度和锁竞争影响，不保证硬实时截止时间。进程被暂停时仍然拥有租约。

正常关闭最后一个端口和借用对象时，服务名称会被清理。进程崩溃后，其他进程可调用 `port->Reclaim()` 立即检查租约。打开、关闭、查询端口和长时间等待时也会检查。若所有进程同时异常退出，下次打开同名服务会清理旧状态。使用 `fork` 后应先 `exec`，不要在子进程沿用父进程的端口。

## 独立构建、验证与测量

在仓库根目录运行以下命令。

```sh
python3 benchmark/run-clean.py --sme_only=y -m release -- xmake test sme_tests/sme
python3 benchmark/run-clean.py --sme_only=y -m release -- xmake run sme_bench
```

[多进程测试](../../benchmark/sme/sme-tests.cc)使用独立启动的进程检查数据内容、广播、并发顺序、异常退出和回收。[性能基准](../../benchmark/sme/sme-bench.cc)输出两个进程之间从借用、发布到收到回执的往返耗时，给出 P50、P95 和 P99。预热后只改读一个字节的测试用于观察通知成本。另一个测试写满 4 MiB，接收端逐字节校验后回复，按有效载荷计算 GiB/s。两个数值不能互相换算。

本机 Apple M4、macOS ARM64、CMake Release、默认等待策略的三轮测试结果如下。每轮先预热 64 次。测试使用两个独立进程，往返时间包含确认事件。其他机器、系统负载、文件系统和休眠策略均会影响结果。

| 4 MiB 样本的访问方式 | 每轮次数 | 三轮往返 P50 范围 | 三轮有效载荷吞吐范围 |
| --- | ---: | ---: | ---: |
| [共享数据引用](#共享数据引用)，预热后仅改读首字节 | 10,000 | 0.500–0.541 微秒 | 不计算整帧吞吐 |
| 发送端写满，接收端逐字节求和并核对 | 128 | 269.292–270.166 微秒 | 12.93–14.40 GiB/s |

也可以只复制 `components/sme` 目录，独立使用 CMake 3.20 或更新版本。

```sh
cmake -S components/sme -B build/sme -DCMAKE_BUILD_TYPE=Release
cmake --build build/sme --config Release
cmake --install build/sme --config Release --prefix build/sme-sdk
```

应用配置时设置 `CMAKE_PREFIX_PATH` 指向安装目录，随后用 `find_package(XOSSme CONFIG REQUIRED)` 和 `target_link_libraries(my_app PRIVATE XOS::Sme)`。在仓库内还可直接 `add_subdirectory(components/sme)`。

SME 参考了 [iceoryx2 的通信模式](https://docs.rs/iceoryx2/latest/iceoryx2/)，使用独立的 C++ API 和内存布局。两者不能直接互通。当前采用有界预分配池，支持服务发现和端口查询，尚未覆盖上游的动态分段扩容、完整节点管理、所有服务质量选项和无锁算法。
