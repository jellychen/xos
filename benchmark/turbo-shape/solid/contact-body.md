# HeldBody 实体接触与穿透

[对照程序](contact-reference.rs)直接调用 SolidCraft 固定提交 [2e34587e 的 solidcore-ops](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/contact.rs)。[contact.rs](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/query/contact.rs)及其平面重叠证明标注为独立扩展。此轮没有找到直接对应的 NVIDIA SMLib 入口，未计入 SMLib 验收。

## 实现边界

- `Meets` 先排除确定分离的包围盒。轴对齐长方体使用矩形面片的距离下界、投影见证及包含分类。球体使用轴向支撑、双向投影和球面参数细分搜索，细分顺序与通用曲面优先队列有差别。
- `InteriorsDisjoint` 区分相切和共享材料。长方体检查分离平面、顶点、分段直边及面内见证。球体无法证明分离时保留未决。[圆柱、套筒和箱体](contact-round.md)新增端面、径向和内孔分离检查。圆柱只支持沿同一坐标轴的完整回转体，方向可相反。
- `Penetration` 支持完整球体的对称边界穿透区间和轴对齐长方体在三个方向的浅交叠上界。包围盒取球面控制网，平移后由双线性控制点恢复平面导数。深度零可能表示两条边界重合，不能据此判定内部互不相交。
- 尚未支持任意裁剪面片的通用细分、斜轴柱面分离证明和深交叠长方体的后续搜索。缺失分支返回 `UNSUPPORTED`，不发布未经证明的结果。空快照、无效容差、无法判定和超出预算有独立状态。

## 复测结果

[生成器](contact-body.py)把同一输入交给原库与 [C++ 程序](../solid-contact-compare.cc)。每行比较状态、剩余预算、两个双精度端点的原始位和两体的面边点计数。C++ 另查操作前后的闭合流形与快照身份。

| 接口 | 输入 | 是 | 否 | 未决 | 区间 | 无效 | 超预算 | 分批差异 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Meets | 420 | 245 | 166 | 1 | 0 | 8 | 0 | 0 |
| InteriorsDisjoint | 411 | 203 | 91 | 117 | 0 | 0 | 0 | 0 |
| Penetration | 660 | 0 | 0 | 0 | 603 | 16 | 41 | 0 |

1,491 行分批原库结果与串行 C++ 逐字节一致。优化版和未优化版原库的分批结果与 126 行连续执行记录分别逐字节相同。新增圆柱分离证明后再次复测，三项接口保持相同输出。插桩与泄漏结果见[扩展回归](contact-round.md)。

### 连续执行差异

126 个平移长方体样本逐个启动原版，与同进程连续执行的数值、状态、拓扑相同。但连续执行时有 63 行多扣 12 次预算，21 行多扣 16 次。C++ 使用独立查询的计数，未模拟原库跨请求的计数变化。运行 `shifted()` 的前 42 行后，以下第 43 行将预算固定为 740。原版单独执行得到区间，连续执行返回超预算。C++ 两次均返回区间。该分支仍有行为差异。

```text
P 4517329193108106637 740 B 3 9 9 3 1 3 B 3 10 9 3 1 3
bracket 0 0 4409956421056069633 6 12 8 6 12 8
work-limit 0 0 0 6 12 8 6 12 8
```

### 命令与摘要

```bash
python3 -B contact-body.py --native "$OUT/ref" --local "$OUT/local" --jobs 4 \
    --write "$OUT/contact.in" --results "$OUT/contact.ref" --batch "$OUT/contact.batch"
```

| SHA-256 | 内容 |
|---|---|
| `bc59e49fcde52241a90cdf72a477c32a19dbf641a9340960153cceaf78ed13f8` | 1,491 行输入 |
| `b2c5e2898f7aa742fd87b9422203ce847a5b805eea03e2e7696956ddf19f8654` | 分批原库输出 |
| `23be62a5777fde7197538cb89eedc45bd13da0690b502302e403b041001cab21` | 126 行原版独立进程 |
| `a00e50f4062229b3456b3110d099f07cddd14cae0f478f68342046b374871bd0` | 126 行原版同进程 |
