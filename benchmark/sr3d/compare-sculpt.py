"""Compare paired native and Blender runs by asset, domain, footprint and value difference."""
import csv
import json
import math
import sys
from collections import Counter
from pathlib import Path
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[2]
EPS = 1e-5


def read_native(path):
    """Check the complete toolbar order as well as stable asset names."""
    with path.open() as stream:
        rows = csv.reader(stream)
        for item in rows:
            mark, tool, name, kind, strength, ui, spacing, changed, vertices, faces = item
            if mark != "B":
                raise ValueError(item)
            pts = [list(map(float, next(rows))) for _ in range(int(vertices))]
            sets = [int(next(rows)[0]) for _ in range(int(faces))]
            yield int(tool), name, kind, float(strength), ui, spacing, dict(
                verts=[p[:3] for p in pts], color=[p[3:6] for p in pts],
                mask=[p[6] for p in pts], sets=sets, changed=bool(int(changed)))


def channels(index, data):
    """Use the edited domain. Face labels are compared by membership, not arbitrary ID."""
    if index == 38:
        return "面组", [(0,)]*1024, [(int(i != 1),) for i in data["sets"]]
    if index == 37:
        return "遮罩", [(0,)]*1089, [(w,) for w in data["mask"]]
    paint = index in (22, 23) or 39 <= index <= 49
    initial = []
    for j in range(-16, 17):
        for i in range(-16, 17):
            x, y = i/16, j/16
            if paint:
                contrast = index in (22, 23, 40, 41, 42, 43, 44)
                initial.append((.45+.3*x, .5+.3*y, (.1 if x < .125 else .9) if contrast else .3))
            else:
                initial.append((x, y, .09*math.sin(7*x)*math.sin(7*y)))
    return ("颜色", initial, data["color"]) if paint else ("位置", initial, data["verts"])


def main(blender_file, native_file, out):
    data = json.loads(blender_file.read_text())
    names = {s.attrib["id"]: s.attrib["value"] for s in ElementTree.parse(
        ROOT / "app/sr3d/assets/strings/zh.xml").iter("String")}
    records = list(read_native(native_file))
    if ([r[0] for r in records] != list(range(63)) or len(data["presets"]) != len(records)
            or {r[1] for r in records} != data["presets"].keys()):
        raise ValueError("Toolbar and Blender collections differ")
    out.mkdir(parents=True, exist_ok=True)
    items, counts = [], Counter()
    for i, name, family, engine, strength, spacing, sr in records:
        default = data["presets"][name]
        ref = data["results"][name]
        if ref.get("status") != ["FINISHED"]:
            raise ValueError((name, ref.get("error")))
        if family != default["sculpt_brush_type"] or abs(engine-default["strength"]) > 1e-6:
            raise ValueError((name, "engine preset mismatch"))
        domain, initial, expected = channels(i, ref)
        actual = channels(i, sr)[2]
        if not len(initial) == len(expected) == len(actual):
            raise ValueError((name, "topology changed, cannot pair by element index"))
        first, second = set(), set()
        errors = []
        for j, (base, b, s) in enumerate(zip(initial, expected, actual, strict=True)):
            if not all(math.isfinite(x) for x in (*b, *s)):
                raise ValueError((name, "nonfinite output"))
            if math.dist(base, b) > EPS:
                first.add(j)
            if math.dist(base, s) > EPS:
                second.add(j)
            errors.append(math.dist(b, s))
        union = first | second
        overlap = len(first & second)/len(union) if union else None
        status = ("无有效样本" if not union else "仅 Sr3D" if not first else "仅 Blender" if not second
                  else "容差内" if max(errors) <= EPS else "数值有差异")
        counts[status] += 1
        note = "按原厂笔触与实际射线重采样分别测量"
        if i in (24, 25):
            note = "Blender 用一级多分辨率，仅读基础网格。Sr3D 用会话参考面，需预置位移后另测"
        elif i == 17:
            note = "本例未打开 Blender 动态拓扑，Sr3D 网格已满足默认边长。另有细化测试"
        elif i in (26, 50, 62):
            note = "靠近开放边界落笔，需再核对向内传播和边界约束"
        elif i >= 50:
            note = "局部布料约束，需对照连续时间步和碰撞"
        elif i in (27, 28, 32):
            note = "需补长拖拽、变形衰减与姿势链对照"
        elif domain == "颜色":
            note = "核对线性颜色与笔触混合，未比较材质或纹理"
        elif i == 37:
            note = "对照每个顶点的遮罩权重"
        elif i == 38:
            note = "对照每个面是否属于新面组"
        preset_strength = round(default["strength"]*100, 4)
        counts["strength"] += round(preset_strength) != int(strength)
        counts["spacing"] += 2 * default["spacing"] != int(spacing)
        items.append({"编号":i,"工具":names["brush"+str(i)],"Blender":name,"算子类型":family,
            "原厂笔触":default["stroke_method"],"原厂强度%":preset_strength,
            "引擎预设强度%":round(engine*100, 4),"Sr3D初始强度%":strength,
            "原厂间距":default["spacing"],"Sr3D初始间距":spacing,
            "原厂半径压感":default["use_pressure_size"],"原厂强度压感":default["use_pressure_strength"],
            "原厂仅正面":default["use_frontface"],"数据域":domain,
            "Blender变化数":len(first),"Sr3D变化数":len(second),
            "覆盖交并比":f"{overlap:.3f}" if union else "—",
            "最大偏差":f"{max(errors):.6g}","均方根偏差":f"{math.sqrt(sum(x*x for x in errors)/len(errors)):.6g}",
            "结果":status,"复核重点":note})
    with (out/"brushes.csv").open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.DictWriter(stream, list(items[0]))
        writer.writeheader()
        writer.writerows(items)
    lines = ["# Sr3D 与 Blender 的网格雕刻实测", "",
        f"以本机 Blender {data['version']}（{data['hash']}）出厂配置为基准。63 支笔刷全部激活并执行完成。名称、算子类型与 Turbo Shape 内置强度逐项相符。", "",
        f"Sr3D 界面强度使用整数百分比，按原厂预设四舍五入后有 {counts['strength']} 支不一致。间距转成半径百分比后有 {counts['spacing']} 支不一致。","",
        f"5 个采样点的重放中，双方都有变化、数值不同的有 {counts['数值有差异']} 支，容差内有 {counts['容差内']} 支，仅一侧变化的有 {counts['仅 Sr3D']+counts['仅 Blender']} 支。另有 {counts['无有效样本']} 支两侧基础数据都未变，不能据此判定等效。","",
        "## 如何读表","",
        "固定同一份 33 × 33 起伏网格、强度 50%、满压、无镜像，沿模型局部 X 轴取 5 点。边界类靠近开放边缘，混色类加入色阶。Sr3D 用半径 0.5 的垂直射线，Blender 用原有单笔基准的场景尺寸设置和视区投影。两边保留原有采样、相机和笔触逻辑。差异反映整条输入路径，不能只归因于几何内核。","",
        "按索引对齐顶点或面，变化阈值为 0.00001。覆盖率取两边变化集合的交并比。位置用模型单位，颜色用线性 RGB，遮罩用权重，面组比较归属。最大偏差只适合在同一数据域内比较。","",
        "多分辨率笔刷只读取基础网格，未测位移网格。密度笔刷需要超出边长阈值的独立用例。此表没有覆盖长笔触、实际数位板或布料碰撞。","",
        "[完整测量表](brushes.csv) · [操作与缺口](operators.md)","","## 逐笔结果","",
        "| 编号 | Sr3D | Blender | 数据域 | Blender 变化数 | Sr3D 变化数 | 覆盖率 | 最大偏差 | 结果 |",
        "|---:|---|---|---|---:|---:|---:|---:|---|"]
    for item in items:
        keys=("编号","工具","Blender","数据域","Blender变化数","Sr3D变化数","覆盖交并比","最大偏差","结果")
        lines.append("| "+" | ".join(str(item[k]) for k in keys)+" |")
    (out/"comparison.md").write_text("\n".join(lines)+"\n")
    print(counts)


if __name__ == "__main__":
    main(*(Path(p) for p in sys.argv[1:]))
