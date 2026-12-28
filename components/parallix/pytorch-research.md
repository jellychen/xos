# PyTorch 能否使用 Parallix

短答是可以，已验证一个受限的推理图。适合先做 PyTorch 自定义算子和图编译器。PyTorch 仍管理模型与参数，Parallix 负责已匹配的计算。此处的实验在临时目录运行，项目没有安装正式的 PyTorch 插件。

后续 C++ 实现已支持[常驻数组](README.md#让数据留在显卡上)。在 [DenseChain](../../benchmark/parallix/device-array.cc) 中，两个 Dense 内核共享中间结果，只取回最终输出。以下 PyTorch 实验保留原来的主机张量传参方式，尚未把设备句柄接入 PyTorch 的存储管理。

## 本机实验

Apple M4，Python 3.9.6，PyTorch 2.7.0，单线程 PyTorch CPU 参考。实验用 [torch.compile 自定义后端](https://docs.pytorch.org/docs/stable/torch.compiler_custom_backends.html) 捕获固定的 `Linear(32,64) → ReLU → Linear(64,8)`。仅接受该图、连续 CPU FP32、批大小 16 和禁用梯度。拒绝其他图。调用 C++ `Computer.Run` 两次，第一层用 `Dense(32,64,true)`，第二层用 `Dense(64,8)`。每次更换数据与参数。Python 传入张量的宿主地址，持有其生命周期直到同步返回。没有调用原模型替代已匹配的计算。

每个后端各执行 256 次整图推理、512 次 Dense。固定种子为 20261227。对每种输入，每条路径有 128 × 16 × 8 个输出。比较时将 FP32 位模式解释成整数，再独立统计绝对误差。

| 每条路径的输入和参数 | 与 PyTorch CPU 位模式不同 | 最大绝对误差 | 相对及绝对容差各 1e-5 时超限 |
|---|---:|---:|---:|
| FP32 表示的小整数 | 0 / 16,384 | 0 | 0 |
| 正态输入与均匀分布的权重、偏置 | 13,562 / 16,384 | 9.5367431640625e-7 | 0 |

CPU、asm CPU JIT、LLVM CPU JIT、Metal 的结果文件逐字节相同。PyTorch 参考文件也相同。Metal 路径使用 CPU 张量，层间回读并再次上传，未实现 PyTorch MPS 存储共享。没有测试吞吐或证明加速。浮点差异与不同累加次序相符，未通过本实验锁定唯一原因。PyTorch 的[数值说明](https://docs.pytorch.org/docs/stable/notes/numerical_accuracy.html)也列出非结合性和不同设备、批次引起的差异。

## 还需要哪些计算

另用 [torch.export](https://docs.pytorch.org/docs/stable/user_guide/torch_compiler/export.html) 和 AOTAutograd 提取三种模型的图。以下为各图中不同 `call_function` 目标数，含索引操作。此处原生 PyTorch 执行前向与反传，Parallix 没有运行这些训练图。图的拆分与模型、版本、设备和形状相关。

| 模型 | 导出 | 默认分解后 | 训练前向 | 训练反向 |
|---|---:|---:|---:|---:|
| 两层全连接 | 2 | 3 | 3 | 6 |
| 卷积、池化与全连接 | 6 | 8 | 8 | 11 |
| 单个因果自注意力块，4 头、宽 32 | 11 | 26 | 11 | 16 |

保留 linear、卷积、注意力等大算子，先尝试融合匹配，再有选择地分解。全连接反向要补矩阵乘、求和、视图和激活梯度。注意力图还出现 CPU 专用融合核，不能把它原样发给其他设备。

## 对架构的建议

1. 先对照 [Warp 与 PyTorch 互操作](https://nvidia.github.io/warp/latest/user_guide/interoperability/pytorch.html)，将 BVH、射线、粒子、可微几何用 [torch.library](https://docs.pytorch.org/docs/main/library.html) 暴露。明确别名和写入，提供 FakeTensor 元数据和反传，分别验证注册、梯度和数值。
2. 扩展通用张量描述，包括 dtype、形状、步长、存储偏移和所有权。现有 View 只借用 1 到 4 维 f32，Storage 生命周期止于同步调用。增加跨提交设备存储、每阶段不同的启动域、事件和流。在设备与上下文确实兼容时再用 [DLPack](https://docs.pytorch.org/docs/stable/generated/torch.from_dlpack.html) 等机制共享存储。单靠传递地址无法解决 GPU 同步。
3. 让 `torch.compile` 和离线 `torch.export` 共用张量图降级层。训练优先使用 AOTAutograd 输出的前后向图。对未支持的算子和布局明确报错。不能把 `fullgraph=True` 当作无回退证明，还要检查实际的内核提交、传输和设备。
4. 需要 `tensor.to("parallix:0")` 时再考虑 [PrivateUse1](https://docs.pytorch.org/tutorials/advanced/privateuseone.html) 与 [OpenReg](https://docs.pytorch.org/docs/main/accelerator/index.html)。需要分配器、拷贝、设备守卫、随机数、流和调度器等运行时支持。[同一进程只能重命名一次](https://docs.pytorch.org/docs/main/generated/torch.utils.backend_registration.rename_privateuse1_backend.html)，多后端需要统一设备索引。现有专用张量路径只接受单层 Dense，不能把整张模型图直接交给它。

## 可参考的开源项目

- [LuisaCompute](https://github.com/LuisaGroup/LuisaCompute) 用 C++ 构造计算表达式并映射到设备，最贴近当前前端。参考资源、命令、光追接口。
- [Dr.Jit](https://github.com/mitsuba-renderer/drjit) 适合参考按需融合、可微渲染和反向图。 [Taichi](https://github.com/taichi-dev/taichi) 适合参考物理模拟和数据布局。
- [SlangPy](https://github.com/shader-slang/slangpy) 适合参考跨平台着色器调用。 [OpenVINO](https://docs.openvino.ai/2026/openvino-workflow/torch-compile.html) 和 [ExecuTorch](https://docs.pytorch.org/executorch/stable/compiler-delegate-and-partitioner.html) 分别示范在线编译和离线委托。
- [Warp AMD HIP 移植讨论](https://github.com/NVIDIA/warp/discussions/1960) 是已有移植工作，提案记录了图执行等能力差异。未验证任何项目完整满足本项目的 Warp 语法、全部设备及逐位一致要求。
