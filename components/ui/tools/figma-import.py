"""Convert a local Figma REST node or document JSON into an editable desktop layout."""
import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

GRADIENTS = {"GRADIENT_" + k.upper(): k for k in ("linear", "radial", "angular", "diamond")}
BLENDS = {"multiply", "screen", "overlay", "darken", "lighten", "color-dodge", "color-burn",
          "hard-light", "soft-light", "difference", "exclusion", "hue", "saturation", "color",
          "luminosity", "plus"}
SHAPES = {"VECTOR", "BOOLEAN_OPERATION", "STAR", "REGULAR_POLYGON", "LINE"}


def number(value):
    value = float(value)
    if not math.isfinite(value) or abs(value) > 1e8:
        raise ValueError("invalid or unbounded coordinate")
    return format(value, ".8g")


def hex_color(color, alpha=1):
    def byte(value):
        return max(0, min(255, round(value * 255)))
    return "#" + "".join(f"{byte(value):02x}" for value in
                        (color.get("a", 1) * alpha, color["r"], color["g"], color["b"]))


def visible(items):
    return [item for item in items if item.get("visible", True) and item.get("opacity", 1) > 0]


def literal(value):
    return ("@" if value.startswith("@") else "") + value


def find_root(data, node_id):
    stack = [n["document"] for n in data.get("nodes", {}).values() if n] or [data.get("document", data)]
    stack.reverse()
    while stack:
        node = stack.pop()
        if node_id is None and node.get("absoluteBoundingBox") and node.get("visible", True):
            return node
        if node_id and node.get("id") == node_id:
            return node
        stack.extend(reversed(node.get("children", [])))
    raise ValueError("no matching node with geometry")


class Importer:
    def __init__(self, destination, images=None):
        self.destination = destination
        self.images = images
        self.counts = Counter()
        self.review = Counter()
        self.seen = set()

    def blend(self, mode):
        if mode in ("NORMAL", "PASS_THROUGH"):
            return None
        token = mode.lower().replace("_", "-")
        if token in BLENDS:
            return token
        self.review["unmapped blend"] += 1
        return None

    def layer(self, parent, kind, paint):
        style = paint["type"]
        if style not in GRADIENTS and style != "SOLID":
            self.review["missing or unsupported paint " + style] += 1
            return None
        item = ET.SubElement(parent, kind)
        if style == "SOLID":
            item.set("color", hex_color(paint["color"]))
        else:
            stops, points = paint["gradientStops"], paint["gradientHandlePositions"]
            if len(points) < 2 or not stops:
                raise ValueError("gradient without handles or colors")
            origin, end = points[:2]
            dx, dy = end["x"] - origin["x"], end["y"] - origin["y"]
            degenerate = dx == 0 and dy == 0
            if len(points) > 2:
                axis = points[2]
                degenerate |= abs(dx * (axis["y"] - origin["y"]) - dy * (axis["x"] - origin["x"])) < 1e-10
            if degenerate:
                item.set("color", hex_color(stops[0]["color"]))
                self.review["degenerate gradient"] += 1
            else:
                item.set("kind", GRADIENTS[style])
                for key, point in zip(("from", "to", "axis"), points):
                    item.set(key, number(point["x"]) + " " + number(point["y"]))
                for stop in sorted(stops, key=lambda x: x["position"]):
                    ET.SubElement(item, "Stop", offset=number(stop["position"]), color=hex_color(stop["color"]))
        if paint.get("opacity", 1) != 1:
            item.set("opacity", number(paint["opacity"]))
        blend = self.blend(paint.get("blendMode", "NORMAL"))
        if blend:
            item.set("blend", blend)
        self.counts[kind] += 1
        return item

    def effects(self, result, node):
        shadows = []
        for effect in visible(node.get("effects", [])):
            kind = effect["type"]
            if kind in ("DROP_SHADOW", "INNER_SHADOW"):
                offset = effect["offset"]
                if effect["radius"] > 256:
                    self.review["shadow blur limited to 256"] += 1
                lengths = [offset["x"], offset["y"], min(256, effect["radius"]), effect.get("spread", 0)]
                shadows.append(("inset " if kind == "INNER_SHADOW" else "") +
                               " ".join(map(number, lengths)) + " " + hex_color(effect["color"]))
            elif kind in ("LAYER_BLUR", "BACKGROUND_BLUR"):
                key = "layer-blur" if kind == "LAYER_BLUR" else "backdrop-blur"
                sigma = effect["radius"] / 2
                if key in result.attrib or sigma > 64:
                    self.review["combined or clipped blur"] += 1
                result.set(key, number(min(64, sigma)))
            else:
                self.review["unsupported effect " + kind] += 1
        if shadows:
            result.set("box-shadow", ", ".join(shadows))

    def text(self, result, node, fills):
        style = node.get("style", {})
        result.set("text", literal(node.get("characters", "")))
        result.set("wrap", "true")
        if style.get("fontFamily"):
            result.set("font-family", literal(style["fontFamily"]))
        for key, prop in (("fontSize", "font-size"), ("lineHeightPx", "line-height"),
                          ("letterSpacing", "letter-spacing")):
            if style.get(key) and (key == "letterSpacing" or style[key] > 0):
                result.set(prop, number(style[key]))
        if style.get("fontWeight"):
            result.set("font-weight", str(max(1, min(1000, round(style["fontWeight"])))))
        align = style.get("textAlignHorizontal", "LEFT").lower()
        if align in ("left", "center", "right"):
            result.set("text-align", align)
        else:
            self.review["text alignment"] += 1
        if any(node.get("characterStyleOverrides", [])) or style.get("textDecoration", "NONE") != "NONE":
            self.review["rich spans or decoration"] += 1
        solid = next((p for p in fills if p["type"] == "SOLID"), None)
        if solid:
            result.set("text-color", hex_color(solid["color"], solid.get("opacity", 1)))
        if len(fills) != 1 or not solid:
            self.review["text paint"] += 1

    def convert(self, node, parent=None, depth=0):
        box = node["absoluteBoundingBox"]
        if depth >= 124 or len(self.seen) >= 50000:
            raise ValueError("select a smaller subtree for the XML editor")
        kind = node["type"]
        children = visible(node.get("children", []))
        fills = visible(node.get("fills", []))
        identifier = "fig-" + node["id"]
        if identifier in self.seen:
            raise ValueError("duplicate Figma node id")
        self.seen.add(identifier)
        result = ET.Element("ViewGroup" if children else "Text" if kind == "TEXT" else "View",
                            id=identifier, width=number(box["width"]), height=number(box["height"]))
        if parent:
            result.attrib.update(position="absolute", left=number(box["x"] - parent["x"]),
                                 top=number(box["y"] - parent["y"]))
        if node.get("rotation") or node.get("isMask") or node.get("cornerSmoothing"):
            self.review["rotation, mask or smoothing"] += 1
        if children and not node.get("clipsContent"):
            self.review["check overflow clipping"] += 1
        if node.get("layoutMode", "NONE") != "NONE":
            self.review["auto layout captured at fixed size"] += 1
        if node.get("opacity", 1) != 1:
            result.set("opacity", number(node["opacity"]))
        blend = self.blend(node.get("blendMode", "NORMAL"))
        if blend:
            result.set("layer-blend-mode", blend)
        if kind == "ELLIPSE":
            w, h = box["width"], box["height"]
            if w > 0 and h > 0:
                rx, ry = number(w / 2), number(h / 2)
                result.set("clip-path", f"M0 {ry} A{rx} {ry} 0 1 0 {number(w)} {ry} A{rx} {ry} 0 1 0 0 {ry} Z")
            if node.get("arcData"):
                self.review["ellipse arc"] += 1
        elif node.get("rectangleCornerRadii"):
            result.set("corner-radii", " ".join(map(number, node["rectangleCornerRadii"])))
        elif node.get("cornerRadius", 0) > 0:
            result.set("corner-radius", number(node["cornerRadius"]))
        if kind in SHAPES and not (kind == "BOOLEAN_OPERATION" and children):
            geometry = node.get("fillGeometry", [])
            if len(geometry) == 1 and geometry[0].get("path"):
                path = geometry[0]
                result.set("clip-path", ("evenodd " if path.get("windingRule") == "EVENODD" else "") + path["path"])
            else:
                self.review["missing or compound vector geometry"] += 1
                fills = []
        if kind == "TEXT":
            self.text(result, node, fills)
        paint = ET.Element("Paint")
        for fill in reversed(fills if kind != "TEXT" else []):
            ref = fill.get("imageRef", "")
            if (self.images and fill["type"] == "IMAGE" and not children and len(fills) == 1
                    and isinstance(ref, str) and re.fullmatch(r"[a-zA-Z0-9_-]+", ref)):
                image = next((self.images / (ref + ext) for ext in (".png", ".jpg", ".webp")
                              if (self.images / (ref + ext)).is_file()), None)
                if image:
                    result.tag = "ImageView"
                    result.set("src", literal(Path(os.path.relpath(image, self.destination.parent)).as_posix()))
                    result.set("object-fit", {"FIT": "contain", "TILE": "tile"}.get(fill.get("scaleMode"), "cover"))
                    result.set("opacity", number(fill.get("opacity", 1) * node.get("opacity", 1)))
                    self.review["check image crop and filters"] += 1
                    continue
            self.layer(paint, "Fill", fill)
        for stroke in visible(node.get("strokes", [])):
            if kind == "TEXT" or result.get("clip-path") or node.get("strokeWeight", 1) <= 0:
                self.review["path or text stroke"] += 1
                continue
            item = self.layer(paint, "Stroke", stroke)
            if item is not None:
                item.set("width", number(node.get("strokeWeight", 1)))
                item.set("align", node.get("strokeAlign", "CENTER").lower())
                dashes = node.get("strokeDashes", [])
                if dashes and all(x > 0 for x in dashes):
                    item.set("dashes", " ".join(map(number, dashes * (1 + len(dashes) % 2))))
        if len(paint):
            result.append(paint)
        self.effects(result, node)
        self.counts[result.tag] += 1
        for child in children:
            if not child.get("absoluteBoundingBox"):
                self.review["missing child bounds"] += 1
                continue
            result.append(self.convert(child, box, depth + 1))
        return result

    def write(self, data, node_id=None):
        source = find_root(data, node_id)
        root = self.convert(source)
        ET.indent(root)
        xml = ET.tostring(root, encoding="unicode")
        ET.fromstring(xml)
        with self.destination.open("x", encoding="utf-8") as out:
            out.write(xml + "\n")
        return {"id": source["id"], "nodes": len(self.seen), "mapped": dict(self.counts),
                "review": dict(self.review)}


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path, help="New XML file")
    cli.add_argument("--node", help="Figma node id, default first visible node with bounds")
    cli.add_argument("--images", type=Path, help="Directory of previously exported imageRef.png/.jpg/.webp files")
    args = cli.parse_args()
    data = json.loads(args.source.read_text(encoding="utf-8"))
    report = Importer(args.output, args.images).write(data, args.node)
    print(json.dumps(report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError, TypeError, AttributeError, OverflowError,
            RecursionError, ET.ParseError) as error:
        sys.exit("Import failed: " + str(error))
