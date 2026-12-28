# Sr3D AI

## 从编辑器使用

点击标签栏右上角、主题按钮左侧的星光图标。首次打开时对话停靠在属性栏右边。拖动浮窗标题可移动位置，收起后点击胶囊可恢复。三个布局共用同一份会话和草稿。关闭面板保留会话，关闭文档释放它们。

未配置服务时可直接点击「查看场景数据」「全部入镜」和「重置相机」。输入其他内容后发送会打开服务设置。填完地址、模型 ID 和通行证，点击「应用设置」，回到输入框确认内容并发送。服务设置仅在当前标签页内存中生效。

| 地址写法 | 发送目标 |
| --- | --- |
| `https://api.openai.com` 或 `https://api.openai.com/v1` | `/v1/chat/completions` |
| 以 `/chat/completions` 结尾的完整地址 | 原地址，使用 Chat Completions |
| 以 `/responses` 结尾的完整地址 | 原地址，使用 Responses |
| 本机兼容服务，如 `http://127.0.0.1:8080/v1` | 允许回环 HTTP，追加 `/chat/completions` |

每条消息可附一张 PNG 或 JPEG，最多 4 MiB、1200 万像素，需选择支持视觉输入的模型。再次选择会替换附件。发送时将原文件作为内联数据交给指定服务，原文件可能含有相机、位置等元数据。发送前可点叉号移除。AI 不会自行截屏或上传模型。一次交互结束后只保留缩略图，再次分析原图需重新添加。回复使用原生 Markdown 排版，未启用外部图片加载或自动打开链接。

## 调用路径

- `components/module/assistant` 负责对话面板、设置、焦点和布局。标签栏下发 `AssistantAction`，面板以 `AssistantChanged` 请求当前文档重排。
- `Session` 在文档 UI 线程管理会话、选中的对话、请求取消和工具执行。每个文档独立持有一个实例。会话内的 `Thread → Turn → Item` 分层参考 [Codex 协议定义](https://github.com/openai/codex/blob/main/codex-rs/app-server-protocol/src/protocol/v2/thread.rs) 和 [Codex App Server](https://developers.openai.com/codex/app-server/)。
- `Client` 复用 `components/net`，采用非流式异步 JSON 请求。响应超时为 90 秒，响应体上限 1 MiB。通行证只用于 Bearer 请求头，关闭重定向。请求设置 `store=false`，实际留存由所配置的服务决定。
- `Reply` 通过文档事件队列回到 UI 线程。会话、轮次、请求三个标识均匹配时才接受回复。`ThreadChanged` 仅携带会话标识，界面从本地读取记录。
- 每个文档保留至多 12 个会话，每个会话至多 64 轮。发送上下文从当前轮向前选取至多 16 轮，历史文本和工具结果按 96 KiB 预算截断，保留当前轮的完整工具调用关系。更换地址、模型、凭据或工具权限会中断正在执行的请求并隔离先前的上下文。

## 消息与状态

| 类别 | 行为 |
| --- | --- |
| `USER_MESSAGE` | 保留文字和可选图片，图片按 [OpenAI 视觉输入格式](https://developers.openai.com/api/docs/guides/images-vision) 对应的协议编码 |
| `AGENT_MESSAGE` | 显示助手文本或拒绝说明，Markdown 解析失败时显示纯文本 |
| `TOOL_CALL` 和 `TOOL_RESULT` | 使用提供方调用 ID 关联，界面仅展示一次操作结果 |
| `ERROR` 和 `NOTICE` | 本地化错误与停止提示，不加入后续上下文 |

一次发送从 `IN_PROGRESS` 进入 `COMPLETED`、`FAILED` 或 `INTERRUPTED`。同一会话同时仅执行一轮。停止会取消网络请求并使旧的回调失效，已执行的相机动作仍然生效。

## 场景工具

默认关闭远程调用。开启后每次响应仅接受一个无参数工具，每轮最多三次。未注册名称、非空参数、重复调用 ID、多项并行调用和后台会话的工具请求均被拒绝。工具结果区分“不可用”和“已分发”。

| 工具 | 可用数据或命令 |
| --- | --- |
| `scene_stats` | 物体数、选中个数、三角面数 |
| `frame_all` | 向文档分发全部入镜命令 |
| `reset_camera` | 向文档分发重置相机事件 |

扩展时在 `Tool` 注册名称和参数约束，在 `Client` 适配协议，在 `Session` 校验权限与有效目标。新增会改变模型的操作应沿用编辑器的命令、预览与撤销机制。当前版本没有开放任意脚本、几何修改或文件写入。

## 回归检查

在已配置的 Sr3D 工程下构建 `sr3d_ai_tests`。对应的 `benchmark/sr3d/assistant-tests.cc` 覆盖会话隔离、历史限制、URL 和凭据处理、图片校验、两种协议的请求编码、异常工具拒绝与布局边界，可在没有远程凭据的情况下执行。
