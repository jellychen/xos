# Chrome DevTools 调试

`interpreter_inspector` 是独立的可选静态库。开启后可以在 Chrome DevTools 中设置断点、查看变量和调用栈、单步进入、单步跳过和继续执行。应用使用 `add_deps("interpreter_inspector")` 接入。普通 `interpreter` 构建不包含 Inspector 和 CivetWeb。

## 启动

```cpp
#include <components/interpreter/inspector/server.h>
#include <components/interpreter/interpreter.h>

XOS::Interpreter::Interpreter js;
XOS::Interpreter::Inspector::Server debugger(js);
```

`Server` 构造完成即开始本机监听。在 Chrome 打开 `chrome://inspect/#devices`，在 **Configure** 加入 `127.0.0.1:9229`，找到 **V8 Interpreter** 并点击 **inspect**。解释器会在执行脚本或调用 JS 函数前自动处理已到达的调试消息。脚本传给 `Evaluate()` 的第二个参数会作为 Sources 面板中的脚本名。

调试启动脚本时，可以在构造时指定一次性的连接等待时间：

```cpp
using namespace std::chrono_literals;

XOS::Interpreter::Interpreter js;
XOS::Interpreter::Inspector::Server debugger(js, {.break_on_start_timeout_ = 10s});
const auto result = js.EvaluateAs<int>("let count = 40;\ncount += 2;\ncount;", "startup.js");
```

首次执行会等待 Chrome，连接后在第一条语句暂停。等待超时后脚本直接运行。端口传 `0` 可自动选择空闲端口，通过 `debugger.GetPort()` 和 `debugger.GetWebSocketUrl()` 获取实际地址。宿主空闲时可调用 `debugger.Poll()` 处理控制台求值等命令。`Server` 离开作用域时会断开会话并关闭监听，解释器可以继续执行脚本。

同一 isolate 有多个 context 时，把需要调试的实例传给 `Server`。每个 isolate 同时支持一个 `Server`。切换目标时，先销毁当前 `Server`，再用另一个 context 创建它。调试服务存活期间会持有被调试的 context。

## 异步传输与暂停恢复

HTTP 和 WebSocket 由网络线程处理。收发采用有界队列，V8 调试命令只在解释器线程执行。Chrome 断开后，暂停的脚本会继续执行。每次暂停默认最多等待 60 秒，可以通过 `ServerOptions::pause_timeout_` 调整。若宿主需要在脚本暂停时保持 UI 响应，请在独立工作线程中创建和运行解释器及其调试器。

服务只监听 IPv4 回环地址，一次接入一个 DevTools 客户端。

## 构建

```sh
xmake f --interpreter_only=y --interpreter_inspector=y -m release
xmake build interpreter_inspector_demo
xmake run interpreter_inspector_demo
```

示例会注入常量 `START`、对象 `settings` 以及 C++ 函数 `host.add()` 和 `host.report()`。Chrome 连上后会在 `inspect-demo.js` 的第一条可执行语句暂停。单步进入 `plusOne()` 时可以在作用域中看到 `value = 40`。继续执行后，宿主会打印 `host.report(42)`。

V8 SDK 必须包含 Inspector 功能和匹配的 `v8-inspector.h`。如果使用 Homebrew Node 的 V8 库，可以用下列命令取得对应的头文件，再追加所示配置参数：

```sh
node_version="$("$(brew --prefix node)/bin/node" --version)"
mkdir -p build/interpreter-inspector-headers
curl -fsSL "https://raw.githubusercontent.com/nodejs/node/${node_version}/deps/v8/include/v8-inspector.h" \
    -o build/interpreter-inspector-headers/v8-inspector.h
xmake f --interpreter_only=y --interpreter_inspector=y -m release \
    --interpreter_inspector_headers="$PWD/build/interpreter-inspector-headers"
```

Linux 和 Windows 可以使用 xmake 的 V8 SDK，也可以通过 `--interpreter_v8_root` 指定本机 SDK。Windows 使用默认 V8 静态包时传入 `--runtimes=MT`。WebSocket 依赖默认使用 xmake 的 CivetWeb 包。本机已有启用 WebSocket 的 CivetWeb 时，可用 `--interpreter_civetweb_root` 指定安装目录。

运行 `xmake test interpreter_inspector_demo/devtools` 验证目标发现、断点、单步进入、单步跳过、恢复、断开连接、暂停超时和共享 isolate 中的目标切换。测试使用本机网络和 Python 3。
