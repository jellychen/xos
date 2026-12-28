"""Reproduce nominal thread inputs. Geometry and tolerance calculations run in C++."""

import argparse
import json
from pathlib import Path
import re
import subprocess


def tag(s):
    return re.sub(r"([a-z])([A-Z])", r"\1_\2", s).upper()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    rows, details, groups = [], [], []
    names = {}
    data = subprocess.check_output([args.reference, "--catalogue"], text=True)
    for line in data.splitlines():
        op, *fields = line.split("|")
        if op == "item":
            groups.append((len(rows), fields))
            continue
        if op != "size":
            raise ValueError(line)
        name, d, p, mask, more = fields
        key = name.lower()
        if key in names:
            raise ValueError(f"ambiguous size {name}")
        names[key] = len(rows)
        if more:
            details.append("    {" + more + "},")
        extra = f", {len(details) if more else 0}, {mask}" if more or mask != "3" else ""
        rows.append(f"    {{{json.dumps(name)}, {d}, {p}{extra}}},")
    if len(groups) != 31 or len(rows) != 2204:
        raise ValueError("review the upstream catalogue revision")
    cards = []
    for i, (start, fields) in enumerate(groups):
        item, name, group, label, family, ext, internal, unit, shape, special, tip, x, y = fields
        stop = groups[i+1][0] if i+1 < len(groups) else len(rows)
        flags = ", ".join([str(unit == "Inch").lower(), ext, internal, special, str(tip != "None").lower()])
        family = tag(family.removeprefix("Some(").removesuffix(")"))
        cards.append(f'    {{Item::{tag(item)}, "{name}", Group::{tag(group)}, "{label}",\n'
                     f'     Family::{family}, Profile::{tag(shape)}, {{{x}, {y}}}, {flags},\n'
                     f'     std::span(kSizes).subspan({start}, {stop-start})}},')
    order = [str(names[key]) for key in sorted(names)]
    indexes = ["    " + ", ".join(order[i:i+16]) + "," for i in range(0, len(order), 16)]
    text = ["/*", " * Nominal inputs from SolidCore 1.0.1. See solid/NOTICE.",
            " * Rebuild with benchmark/turbo-shape/solid/thread-tables.py.", " */"]
    for title, decl, values in [
        ("Native major diameters and pitches.", "Size kSizes", rows),
        ("Supplementary dimensions keyed by family.", "std::array<double, 5> kExtra", details),
        ("Series metadata and immutable spans.", "Series kItems", cards),
        ("Indices sorted by ASCII-folded designation.", "std::uint16_t kByName", indexes),
    ]:
        text.extend(["", "/**", " * @brief " + title, " */", "constexpr " + decl + "[] = {", *values, "};"])
    tables = {}
    for row in subprocess.check_output([args.reference, "--stock"], text=True).splitlines():
        table, *fields = row.split()
        tables.setdefault(table, []).append(tuple(map(int, fields)))
    stock = ["/* Nominal drills and oversize steps from SolidCore. See solid/NOTICE. */"]
    for table, data in tables.items():
        if table == "Handbook":
            data.sort(key=lambda x: x[:2])
        else:
            assert data == sorted(data)
        stock.extend(["", "/**", " * @brief " + table + " table in native integer units.", " */",
                      f"constexpr std::array<unsigned, {len(data[0])}> k{table}[] = {{"])
        stock.extend("    {" + ", ".join(map(str, fields)) + "}," for fields in data)
        stock.append("};")
    args.out.with_name("stock.inc").write_text("\n".join(stock) + "\n")
    args.out.write_text("\n".join(text) + "\n")


if __name__ == "__main__":
    main()
