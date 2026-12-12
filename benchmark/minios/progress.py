#!/usr/bin/env python3
"""Summarize the reviewed MiniOS milestones without estimating time or compliance."""

import argparse
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2] / "components" / "minios"


def summarize(source):
    groups = {}
    title = ""
    for line in source.splitlines():
        if line.startswith("## "):
            title = line[3:]
            if re.match(r"P[0-3] ", title):
                if title in groups:
                    raise ValueError(f"Duplicate milestone group {title}")
                groups[title] = []
        if line.startswith("- [") and "] " in line:
            if not re.fullmatch(r"- \[[ x]\] .+", line) or title not in groups:
                raise ValueError(f"Unexpected milestone {line}")
            groups[title].append(line.startswith("- [x]"))
    if not groups or not all(groups.values()):
        raise ValueError("Missing milestone groups or criteria")
    done = sum(map(sum, groups.values()))
    total = sum(map(len, groups.values()))
    complete = sum(map(all, groups.values()))
    by_priority = []
    for key in ("P0", "P1", "P2", "P3"):
        items = [item for name, group in groups.items() if name.startswith(key) for item in group]
        by_priority.append(f"{key} {sum(items)}/{len(items)}")
    return (f"[功能清单](MILESTONES.md)已验证 {done}/{total} 项，还差 {total - done} 项。"
            f"其中 {'，'.join(by_priority)}。全部清单项通过的模块有 {complete}/{len(groups)} 个。")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="refresh the STATUS.md summary")
    args = parser.parse_args()
    summary = summarize((ROOT / "MILESTONES.md").read_text())
    status = ROOT / "STATUS.md"
    text = status.read_text()
    updated, count = re.subn(r"^\[功能清单\].*$", summary, text, flags=re.MULTILINE)
    if count != 1:
        raise SystemExit("Expected one milestone summary in STATUS.md")
    print(summary)
    if args.write:
        status.write_text(updated)
    elif text != updated:
        raise SystemExit("Stale milestone summary. Run progress.py --write")


if __name__ == "__main__":
    main()
