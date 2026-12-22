# Chrome DevTools 调试

`inspector` 是独立的可选静态库。开启后可以在 Chrome DevTools 中设置断点、查看变量和调用栈、单步进入、单步跳过和继续执行。应用使用 `add_deps("inspector")` 接入。普通 `interpreter` 构建不包含调试服务。

跨平台代码可用 `<components/interpreter/inspector/system-support.h>` 中的 `XOS::Interpreter::Inspector::IsCurrentSystemSupported()` 查询当前构建。缺少后端时，可选目标提供查询接口并返回 `XOS::SystemSupport::UNSUPPORTED`。`XOS_INTERPRETER_HAS_INSPECTOR` 可用来条件编译 `Server` 的接入代码。

## 启动

```cpp
#include <components/interpreter/inspector/server.h>
#include <components/interpreter/interpreter.h>

XOS::Interpreter::Interpreter js;
XOS::Interpreter::Inspector::Server debugger(js);
```

`Server` 构造完成即开始本机监听。在 Chrome 打开 `chrome://inspect/#devices`，在 **Configure** 加入 `127.0.0.1:9229`，找到 **V8 Interpreter** 或 **QuickJS Interpreter** 并点击 **inspect**。解释器会在执行脚本或调用 JS 函数前自动处理已到达的调试消息。脚本传给 `Evaluate()` 的第二个参数会作为 Sources 面板中的脚本名。

调试启动脚本时，可以在构造时指定一次性的连接等待时间：

```cpp
using namespace std::chrono_literals;

XOS::Interpreter::Interpreter js;
XOS::Interpreter::Inspector::Server debugger(js, {.break_on_start_timeout_ = 10s});
const auto result = js.EvaluateAs<int>("let count = 40;\ncount += 2;\ncount;", "startup.js");
```

首次执行会等待 Chrome，连接后在第一条语句暂停。等待超时后脚本直接运行。端口传 `0` 可自动选择空闲端口，通过 `debugger.GetPort()` 和 `debugger.GetWebSocketUrl()` 获取实际地址。宿主空闲时可调用 `debugger.Poll()` 处理控制台求值等命令。`Server` 离开作用域时会断开会话并关闭监听，解释器可以继续执行脚本。

同一运行时有多个 context 时，把需要调试的实例传给 `Server`。每个运行时同时支持一个 `Server`。切换目标时，先销毁当前 `Server`，再用另一个 context 创建它。调试服务存活期间会持有被调试的 context。

## 异步传输与暂停恢复

HTTP 和 WebSocket 由网络线程处理。收发采用有界队列，引擎调试命令只在解释器线程执行。Chrome 断开后，暂停的脚本会继续执行。每次暂停默认最多等待 60 秒，可以通过 `ServerOptions::pause_timeout_` 调整。若宿主需要在脚本暂停时保持 UI 响应，请在独立工作线程中创建和运行解释器及其调试器。

服务只监听 IPv4 回环地址，一次接入一个 DevTools 客户端。

## 后端与调试范围

V8 使用原生 Inspector。内置 QuickJS 在调试器挂接后为新编译的源码插入语句位置，支持按文件名或脚本 ID 设断点、条件断点、单步进入、跳过、跳出、查看调用栈与局部变量、监视表达式和控制台求值。请先创建 `Server`，再运行带文件名的源码。已经编译的代码和加载的字节码没有调试位置。外部 QuickJS SDK 返回 `UNSUPPORTED`。

QuickJS 仅实现单步调试所需的 CDP 子集，未实现 CPU 分析、堆快照、异步栈等全部 DevTools 功能。控制台求值和条件断点的 JS 执行受约一秒的中断限制，暂停时还受剩余暂停时间限制。同步 C++ 回调必须自行限制耗时。

## 构建

使用内置 QuickJS 时，在项目根目录执行以下命令即可构建调试示例，无需下载引擎或 WebSocket 库。

```sh
xmake f --interpreter_only=y --interpreter_engine=quickjs --interpreter_inspector=y -m release
xmake build interpreter_inspector_demo
xmake run interpreter_inspector_demo
```

构建 V8 调试示例可使用以下命令。

```sh
xmake f --interpreter_only=y --interpreter_engine=v8 --interpreter_inspector=y -m release
xmake build interpreter_inspector_demo
xmake run interpreter_inspector_demo
```

示例会注入常量 `START`、对象 `settings` 以及 C++ 函数 `host.add()` 和 `host.report()`。Chrome 连上后会在 `inspect-demo.js` 的第一条可执行语句暂停。单步进入 `plusOne()` 时可以在作用域中看到 `value = 40`。继续执行后，宿主会打印 `host.report(42)`。

要延长手动调试时间，运行 `xmake run interpreter_inspector_demo --interactive`。示例会打印自动分配的本机端口，在 Chrome 的 **Configure** 中添加该端口。每次暂停最多等待 30 分钟。可以在第 6 行设断点，按 F11 进入 `plusOne()`，在 Console 求值 `value + settings.step` 得到 `41`，再按 F8 到第 6 行查看 `total` 的值 `42`。

V8 SDK 必须包含 Inspector 功能和匹配的 `v8-inspector.h`。如果使用 Homebrew Node 的 V8 库，可以用下列命令取得对应的头文件，再追加所示配置参数：

```sh
node_version="$("$(brew --prefix node)/bin/node" --version)"
mkdir -p build/interpreter-inspector-headers
curl -fsSL "https://raw.githubusercontent.com/nodejs/node/${node_version}/deps/v8/include/v8-inspector.h" \
    -o build/interpreter-inspector-headers/v8-inspector.h
xmake f --interpreter_only=y --interpreter_engine=v8 --interpreter_inspector=y -m release \
    --interpreter_inspector_headers="$PWD/build/interpreter-inspector-headers"
```

Linux 和 Windows 可以使用 xmake 的 V8 SDK，也可以通过 `--interpreter_v8_root` 指定本机 SDK。Windows 使用默认 V8 静态包时传入 `--runtimes=MT`。

运行 `xmake test interpreter_inspector_demo/devtools` 验证目标发现、源码与断点位置、单步进入、跳过、跳出、局部变量、监视表达式、对象组释放、恢复、断开连接、暂停超时和共享运行时中的目标切换。两个后端使用同一个 Python 3 调试客户端，测试只连接本机回环地址。

## 本机 WebSocket 服务

两个后端共用 [websocket.h](websocket.h) 和 [websocket.cc](websocket.cc) 中的调试服务。Windows 使用 Winsock，Linux 和 macOS 使用 POSIX 套接字。xmake 自动编译项目内的 Common 编码工具，关闭 Inspector 或构建回退版本时跳过网络实现。

调试服务通过 `/json`、`/json/list` 和 `/json/version` 提供目标信息。Chrome 使用目标中的 `webSocketDebuggerUrl` 连接。调试过程中仍可查询目标列表。断开连接会清空本次会话的收发队列，新会话获得独立的连接编号。

服务只处理 DevTools 使用的 UTF-8 文本消息，支持分片和心跳。单条消息最多 8 MiB，每个方向的待处理队列最多存放 1,024 条消息或 8 MiB 数据。超限时断开当前连接。该服务仅用于本机调试，不提供静态文件、TLS 或二进制消息。
