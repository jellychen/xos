# 管网与控制笼

[接口](../../../components/turbo-shape/solid/pipe/pipe-geometry.h) · [测试](pipe.py) · [原版驱动](pipe-reference.rs) · [本地驱动](../solid-pipe-compare.cc) · [逐项结果](results/release/pipe.json)

参考版本为 SolidCraft `2e34587e` 的 `solidcore_ops::form_pipe`。独立 Rust 程序链接原版库，C++ 产品独立编译。本组对应 7 个 SolidCraft 入口，尚未找到同输入输出约定的 SMLib 接口。未计入 SMLib 已验证声明。

| 调用 | 总数 | 成功并逐位相同 | 共同拒绝 |
| --- | ---: | ---: | ---: |
| PrepareNetwork | 10,002 | 9,411 | 591 |
| Sample | 10,001 | 9,091 | 910 |
| Clearance | 10,002 | 9,022 | 980 |
| Trim | 10,002 | 7,273 | 2,729 |
| OutwardPort | 10,001 | 6,438 | 3,563 |
| Sweep | 1,256 | 1,250 | 6 |
| Junction | 403 | 378 | 25 |
| 合计 | 51,667 | 42,863 | 8,804 |

串行、TBB、ASan 与 UBSan 联合插桩版本在这组输入上均与原库逐字节一致。报告的摘要依次对应输入、Rust 原版、串行、TBB、插桩输出。拒绝项单独计数。对 1,250 个扫掠和 378 个接头另查索引、端口、四边面、半边互反、预期边界和顶点扇区。未对扫掠后的曲面作全局自交认证。控制笼可能保留开口，发布为实体前还需要做几何和水密检查。

## 复测

按[构建说明](README.md)生成 `pipe-reference` 和两套 `ts-solid-pipe-compare`。在本目录执行下列命令，另有插桩构建时追加 `--also "$OUT/pipe-check"`。

```bash
python3 -B pipe.py "$OUT/pipe-reference" "$OUT/pipe-serial" "$OUT/pipe.json" \
    --also "$OUT/pipe-tbb"
```
