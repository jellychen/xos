"""Split Figma's SVG exports into named view layers and unpack their original image resources.

Run with a directory of exported {blender,cinema,lava,glass,aidea}.svg files.
The paths below address the specific sample artboards documented in README.md.
"""
import base64
import copy
import hashlib
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

src = Path(sys.argv[1])
out = Path(__file__).parent / "assets"
out.mkdir(exist_ok=True)
resources = {}


def export(name):
    path = src / (name + ".svg")
    raw = path.read_text().replace(' xmlns="http://www.w3.org/2000/svg"', "").replace("xlink:", "")
    doc = ET.fromstring(raw)
    for i, image in enumerate(doc.iter("image")):
        mime, encoded = image.get("href").split(",", 1)
        ext = {"data:image/png;base64": ".png", "data:image/jpeg;base64": ".jpg"}[mime]
        data = base64.b64decode(encoded, validate=True)
        key = hashlib.sha256(data).digest()
        if key not in resources:
            resources[key] = f"{name}-{i}{ext}"
            (out / resources[key]).write_bytes(data)
        image.set("href", resources[key])
    return doc


def view(root, tag, name, bounds, **attrs):
    x, y, w, h = bounds
    return ET.SubElement(root, tag, id=name, position="absolute", left=str(x), top=str(y),
                         width=str(w), height=str(h),
                         **{k.replace("_", "-"): str(v) for k, v in attrs.items()})


class Board:
    def __init__(self, name, bg):
        self.name = name
        self.doc = export(name)
        self.w, self.h = self.doc.get("width"), self.doc.get("height")
        self.root = ET.Element("Flex", id=name, width=self.w, height=self.h, background=bg)
        self.defs = {n.get("id"): n for n in self.doc.iter() if n.get("id")}

    def save(self):
        ET.indent(self.root)
        ET.ElementTree(self.root).write(out / (self.name + ".xml"), encoding="utf-8")

    def layer(self, name, bounds, nodes, **attrs):
        """Keep original path data and viewBox coordinates local to each independently movable view."""
        file = self.name + "-" + name + ".svg"
        x, y, w, h = bounds
        svg = ET.Element("svg", width=str(w), height=str(h), viewBox=f"{x} {y} {w} {h}",
                         fill="none", xmlns="http://www.w3.org/2000/svg",
                         **{"xmlns:xlink": "http://www.w3.org/1999/xlink"})
        defs = ET.SubElement(svg, "defs")
        added = set()

        def resolve(node):
            if node.tag in ("mask", "foreignObject", "filter"):
                return None
            p = ET.Element(node.tag, dict(node.attrib))
            # HTML-only backdrop filters are implemented by the containing native view.
            for attr in ("filter", "style", "shape-rendering", "data-figma-bg-blur-radius"):
                p.attrib.pop(attr, None)
            mask = p.attrib.pop("mask", None)
            if mask and mask.startswith("url(#mask"):
                key = mask[5:-1]
                if key not in added:
                    added.add(key)
                    ET.SubElement(defs, "clipPath", id=key).append(copy.deepcopy(self.defs[key][0]))
                p.set("clip-path", mask)
            fill = p.get("fill", "")
            if fill.startswith("url(#pattern"):
                if self.name == "blender":
                    p.set("fill", "#2A2A2A")
                else:
                    use = self.defs[fill[5:-1]][0]
                    resource = self.defs[use.get("href")[1:]]
                    p.tag = "image"
                    p.set("preserveAspectRatio", "none")
                    p.set("href", resource.get("href"))
                    del p.attrib["fill"]
                    if "fill-opacity" in p.attrib:
                        alpha = p.attrib.pop("fill-opacity")
                        p.set("opacity", "0.035" if resource.get("width") == "3346" else alpha)
                    if use.get("transform", "").startswith("matrix("):
                        sx, _, _, sy, dx, dy = map(float, use.get("transform")[7:-1].split())
                        for axis, size, offset, scale in (("x","width",dx,sx), ("y","height",dy,sy)):
                            length = float(p.get(size))
                            p.set(axis, str(float(p.get(axis,"0")) + offset * length))
                            p.set(size, str(length * scale * float(resource.get(size))))
            for k, v in list(p.attrib.items()):
                if k == "href":
                    p.set("xlink:href", p.attrib.pop(k))
                key = v[5:-1] if v.startswith("url(#") else v[1:] if k == "href" else ""
                if key and key in self.defs and key not in added:
                    added.add(key)
                    item = resolve(self.defs[key])
                    if item is not None:
                        defs.append(item)
            for child in node:
                mapped = resolve(child)
                if mapped is not None:
                    p.append(mapped)
            return p

        for node in nodes:
            item = resolve(node)
            if item is not None:
                svg.append(item)
        ET.indent(svg)
        ET.ElementTree(svg).write(out / file, encoding="utf-8")
        return view(self.root, "SvgView", name, bounds, src=file, **attrs)


def blender():
    b = Board("blender", "#161616")
    a = b.doc[0]
    b.layer("workspace", (0, 0, 1920, 41), a[1:29])
    viewport = a[29]
    scene = viewport[1]
    b.layer("viewport", (0, 41, 1583, 887), [viewport[0], *scene[:149], *scene[155:]])
    b.layer("cube", (700, 379, 182, 200), scene[149:155])
    b.layer("tools", (0, 41, 1583, 395), viewport[2:])
    b.layer("timeline", (0, 932, 1583, 114), a[30][:68])
    b.layer("playhead", (34, 972, 40, 74), a[30][68:])
    b.layer("outliner", (1587, 41, 333, 334), [a[31]])
    b.layer("properties", (1587, 379, 333, 667), [a[32]])
    b.layer("footer", (0, 1050, 1920, 30), a[33:])
    b.save()


def cinema(name):
    b = Board(name, "#0E0E10")
    names = (["tools", "menu", "viewport", "material", "timeline", "swatches",
              "outliner", "tabs", "fields", "transform"] if name == "cinema" else
             ["material", "timeline", "swatches", "fields", "viewport", "tools", "menu", "layout", "window"])
    for i, key in enumerate(names, 1):
        group = b.doc[i]
        rect = b.defs[group.get("clip-path")[5:-1]][0]
        x, y = map(float, rect.get("transform")[10:-1].split())
        bounds = tuple(int(round(v)) for v in (x, y, float(rect.get("width")), float(rect.get("height"))))
        if key == "viewport" and name == "cinema":
            bounds = (109, 140, 1234, 685)
        if key == "timeline" and name == "lava":
            bounds = (73, 825, 989, 53)
        attrs = {}
        if name == "cinema" and key in ("material", "transform"):
            attrs = dict(backdrop_blur=9, corner_radius=22 if key == "material" else 17,
                         clip_to_outline="true", background="#59191A1D")
        if key == "menu" and name == "cinema":
            group.remove(group[83])  # The blurred reflection is painted separately in the design.
        if key == "material":
            controls = [67, 71, 75] if name == "cinema" else [73, 75, 81]
            for idx in reversed(controls):
                group.remove(group[idx])
        if key == "swatches":
            slot = 13 if name == "cinema" else 21
            for part in group[slot:slot+3]:
                group.remove(part)
        if name == "cinema" and key == "timeline":
            for part in group[62:65]:
                group.remove(part)
        b.layer(key, bounds, [group], **attrs)
    b.save()


def glass():
    b = Board("glass", "transparent")
    a = b.doc[0]
    b.layer("wallpaper", (24, 23, 402, 874), [a[0], *a[18:21]],
            clip_to_outline="true", corner_radius=42)
    # Figma exports the two ambient glows as large blurred shapes.
    view(b.root, "CanvasView", "glow", (24, 23, 402, 874), corner_radius=42,
         clip_to_outline="true", layer_blend_mode="plus")
    b.layer("rail", (397, 341, 20, 236), [a[21]])
    b.layer("status", (24, 23, 402, 874), [a[24], *a[80:]])
    # Glass panels are separate native objects, with live filtered content behind them.
    cells = [
        ("connectivity", 66, 153, 151, 151, 30, a[61:79]),
        ("music", 233, 153, 151, 151, 30, [*a[48:53], a[56]]),
        ("camera", 66, 319, 68, 68, 34, [a[32]]),
        ("silent", 149, 319, 68, 68, 34, [a[44]]),
        ("focus", 66, 402, 151, 68, 34, [a[40], a[41], a[42]]),
        ("light", 66, 485, 151, 151, 30, [a[34], a[35], a[36]]),
        ("lock", 233, 485, 68, 68, 34, [a[46]]),
        ("mirror", 316, 485, 68, 68, 34, [a[29], a[30]]),
        ("battery", 233, 568, 68, 68, 34, [a[26], a[27]]),
    ]
    for name, x, y, w, h, r, art in cells:
        b.layer(name, (x, y, w, h), art, background="#22FFFFFF", border_width=.8,
                border_color="#5EFFFFFF", backdrop_blur=12, corner_radius=r, clip_to_outline="true")
    for name, x, i in [("brightness", 233, 38), ("volume", 316, 37)]:
        control = view(b.root, "Flex", name, (x, 319, 68, 151), background="#26FFFFFF",
                       border_width=.8, border_color="#5EFFFFFF", corner_radius=34,
                       backdrop_blur=12, clip_to_outline="true")
        view(control, "Flex", name+"-fill", (0, int(a[i][1].get("y"))-319, 68, 151), background="#CFFFFFFF")
        b.layer(name+"-icon", (x, 400, 68, 67), [a[i][5]], opacity=.65)
    b.layer("frame", (0, 0, 450, 920), [b.doc[1]])
    b.save()


if __name__ == "__main__":
    export("aidea")
    blender()
    cinema("cinema")
    cinema("lava")
    glass()
