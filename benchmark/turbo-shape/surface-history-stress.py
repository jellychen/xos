"""Check per-transition records separately from the Layer3D compatibility stream."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import gzip
import io
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
LIMIT = ("steps", "restores", "evictions", "disabled", "retained")
SCHEMA = "seed,operation,target,before,after,branch"
EXTRA = "attributes_before,attributes_after,attributes_branch"


def capture(folder):
    """Execute a single Release build without time measurements or production probes."""
    def run(name, *args):
        return subprocess.check_output([folder / f"ts-{name}-test", *args], text=True)

    limits = run("history-limit", "10000").splitlines()
    if limits[1:] != ["10000 history steps verified"]:
        raise ValueError("Incomplete bounded history")
    stats = dict(token.split("=") for token in limits[0].split())
    return {
        "history-limit.csv": ",".join(LIMIT) + "\n10000," +
                             ",".join(stats[key] for key in LIMIT[1:]) + "\n",
        "history-attributes.csv.gz": f"{SCHEMA},{EXTRA}\n" +
                                     run("surface-history", "1024", "0", "--attributes"),
        "history-operators.csv.gz": f"{SCHEMA}\n" + run("surface-history", "1024", "0"),
        "history-large.csv": run("surface-version", "100", "reference"),
        "removal.csv": run("surface-removal", "--stress"),
        "mirror-sequence.csv": run("mirror-sequence", "1000"),
    }


def read(folder, name):
    """Read a small record or one of the two compressed operator streams."""
    if name.endswith(".gz"):
        return gzip.decompress((folder / name).read_bytes()).decode()
    return (folder / name).read_text()


def validate(folder):
    """Check every key, show reference-only rows and reconcile the independent large fixture."""
    def rows(name):
        return list(csv.DictReader(io.StringIO(read(folder, name))))

    def index(name, fields):
        records = {}
        for row in rows(name):
            key = int(row["seed"]), row["operation"], int(row["target"])
            values = [row[field] for field in fields]
            if (key in records or any(len(v) != 16 or int(v, 16) < 0 for v in values) or
                    row["before"] in (row["after"], row["branch"])):
                raise ValueError(f"Invalid {name} record at {key}")
            records[key] = row
        return records

    fields = SCHEMA.split(",")[3:]
    actual = index("history-attributes.csv.gz", fields + EXTRA.split(","))
    compatibility = index("history-operators.csv.gz", fields)
    if (len(actual) != 20011 or len(compatibility) != 20097 or
            {key[0] for key in actual} != set(range(1024)) or
            not actual.keys() <= compatibility.keys() or
            any(r["attributes_before"] == r["attributes_branch"] for r in actual.values())):
        raise ValueError("Incomplete history or unchanged sibling attributes")
    counts = Counter(key[1] for key in actual)
    excluded = sorted(compatibility.keys() - actual.keys())
    skipped = Counter(key[1] for key in excluded)
    if len(counts) != 23 or skipped != Counter({"vertex-delete": 14, "edge-delete": 26,
                                                "delete": 23, "compact": 23}):
        raise ValueError("Review changed deletion behavior")
    large = rows("history-large.csv")
    if (large != rows_from_reference() or len(large) != 100 or
            min(int(row["faces"]) for row in large) <= 100000):
        raise ValueError("Large history differs from Layer3D")
    limit, = rows("history-limit.csv")
    steps, restores, evicted, disabled, retained = (int(limit[k]) for k in LIMIT)
    if (steps != 10000 or steps != evicted + disabled + retained or
            not disabled or restores < steps - disabled):
        raise ValueError("Missing checkpoint, eviction or rollback")
    removed = rows("removal.csv")
    totals = tuple(sum(int(r[key]) for r in removed) for key in ("accepted", "rejected"))
    mirror, = rows("mirror-sequence.csv")
    if totals != (338255, 319158) or (mirror["count"], mirror["welded"], mirror["rejected"]) != (
            "1000", "665", "335"):
        raise ValueError("Removal or mirror corpus changed")
    lines = [
        "# Surface 历史逐步压力测试", "",
        "[限量记录](history-limit.csv) · [带属性的实际编辑](history-attributes.csv.gz) · "
        "[仅兼容性复现的 86 条](history-reference-only.csv) · [大模型](history-large.csv) · "
        "[镜像](mirror-sequence.csv) · [局部删除](removal.csv) · [性能对照](history-cost.md)", "",
        "串行和并行分别运行，每组记录逐字节相同，表中只统计一组。"
        "测试程序在每次编辑和回滚后检查有向边唯一性、双向半边连接、面环、边界环和单一顶点扇区。"
        "允许位置重合，不做穿模检查。回滚后逐字比对独立值副本，包含已删除槽位。"
        "CSV 中的摘要只用于跨进程复核。", "",
        "[23 类操作的几何验收](../../surface-history-effects.h)在恢复之前独立检查编辑效果。"
        "检查选中点和未选点的位移、边中点与环切路径、接缝两侧 UV、挤出高度和内插宽度、"
        "删除后保留的有向面环、对角线更换、三角形所属面、细分位置和辐射边。"
        "恢复测试独立于几何验收。镜像详见[各模式的效果](mirror-effects.md)。", "",
        f"- 限量历史共 {steps:,} 步，{disabled:,} 步关闭保存，{steps-disabled:,} 次成功保存，"
        f"{restores:,} 次按编号恢复，{evicted:,} 次淘汰并验证过期编号失效，结束时保留 {retained} 个。"
        "每个成功保存的版本都在编辑后实际恢复，另有随机分支回滚。"
        "验证同一外部副本仍持有的属性页不会提前销毁。",
        f"- [100 个大模型](../../surface-version-test.cc)共 {sum(int(r['faces']) for r in large):,} 面。"
        "原始、分边和删面压缩后三组摘要与 [Layer3D 基线](../../surface-large-reference.csv) 的 300 条记录一致。"
        "另测 64 个带属性版本，按倒序、顺序和置换顺序共恢复 192 次。",
        "- [局部编辑](../../surface-removal-test.cc)共 657,413 例，338,255 例通过，319,158 例按预期拒绝。"
        "接受后验证撤销和重做，拒绝后核对输入不变。[镜像序列](../../mirror-sequence-test.cc)中"
        " 665 次接缝操作完成焊接，335 次拒绝。", "",
        "## 实际编辑与原版记录分开统计", "",
        "1,024 个模型有 20,011 次实际编辑。除坐标、连接、删除状态、属性名和点、边、半边、面标签，"
        "还比较四类选择标记、顶点与面角 UV、顶点颜色以及点、面法线。"
        "[压力测试](../../surface-history-test.cc)使用 `--attributes`，删除只走公开算子。", "",
        "[原版兼容性对照](history-operators.csv.gz)为复核旧基准使用原始四列标签，保留 20,097 条记录。"
        f"多出的 86 条涉及 {len({key[0] for key in excluded})} 个模型，仅在对照测试里用临时网格复现旧版的拆点结果。"
        "当前公开删除拒绝会把同一点的面切成多个扇区的选区，拒绝后检查原数据未改动。"
        "不会把这 86 条计入成功编辑。", "",
        "例如第 204 号模型是 17 × 12 的三角网格片。第 204 号面只有顶点 108 位于已有边界。"
        "在临时网格上删除该面后，顶点 108 拆出同位置的顶点 234，网格变为 235 点、407 面。"
        "公开删除返回 `false`，原网格保持 234 点、408 面，数据和属性与操作前相同。", "",
        "| 操作 | 实际编辑 | 仅原版对照 |", "| --- | ---: | ---: |",
    ]
    for name, count in sorted(counts.items()):
        lines.append(f"| `{name}` | {count:,} | {skipped[name]} |")
    lines += ["", "在基准目录执行以下命令，传入两套 Release 测试程序所在的目录。", "",
              "```sh", "python3 -B surface-history-stress.py surface-operator-report/direct-edits "
              '--programs "$serial" "$parallel"', "```"]
    return {"history-reference-only.csv": "seed,operation\n" +
            "".join(f"{seed},{op}\n" for seed, op, _ in excluded),
            "history-stress.md": "\n".join(lines) + "\n"}


def rows_from_reference():
    """Load the independently archived large Surface cases."""
    with (HERE / "surface-large-reference.csv").open() as source:
        return list(csv.DictReader(source))


def main():
    """Validate the checked-in evidence or collect both builds before replacing artifacts."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--programs", nargs=2, type=Path, metavar=("SERIAL", "PARALLEL"))
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    if args.programs:
        with ThreadPoolExecutor(max_workers=2) as pool:
            serial, parallel = pool.map(capture, (p.resolve() for p in args.programs))
        if serial != parallel:
            raise ValueError("Serial and parallel histories diverged")
        for name, text in serial.items():
            data = text.encode()
            if name.endswith(".gz"):
                data = gzip.compress(data, mtime=0)
            (args.folder / name).write_bytes(data)
    for name, text in validate(args.folder).items():
        target = args.folder / name
        if args.programs or args.write:
            target.write_text(text)
        elif target.read_text() != text:
            raise ValueError(f"Stale history report {target}")
    print("Verified 23 operations, 20011 edit histories, 86 reference-only rows and 100 large models")


if __name__ == "__main__":
    main()
