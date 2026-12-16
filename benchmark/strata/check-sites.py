"""Verify every calibrated engine location, including the thread role of each interruption."""

import argparse
import csv
from pathlib import Path
import re
import runpy
import sys


FAULTS = runpy.run_path(str(Path(__file__).with_name("check-faults.py")))


def check(directory, census, index, job):
    """Every attempt must have reached an engine guard or a confirmed return and passed recovery."""
    with (directory / f"test-{index}.csv").open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    seeds = {row["seed"] for row in rows}
    if len(seeds) != 1:
        raise ValueError(f"empty sweep or multiple seeds for {job}")
    sites, hits, prior = set(), set(), None
    attempt = 0
    for row in rows:
        site = (int(row["guard"]), int(row["worker"]))
        if site != prior:
            if site in sites or site[0] <= 0 or site[1] not in (0, 1):
                raise ValueError(f"invalid site {site} in {job}")
            sites.add(site)
            attempt = 0
            prior = site
        attempt += 1
        if (row["job"] != job or int(row["attempt"]) != attempt or attempt > 32
                or site in hits or row["hit"] not in ("0", "1")):
            raise ValueError(f"invalid replay at {site} in {job}")
        if int(row["hit"]):
            hits.add(site)
        elif not int(row["state"]):
            raise ValueError(f"lost acknowledgement in {job}")
        state = int(row["state"])
        if state not in (0, 1, 2) or (state == 2) != (job in FAULTS["UNCHANGED"]):
            raise ValueError(f"invalid workspace in {job}")
        expected = 2 + (state == 1 and job == "snapshot") - (state == 1 and job == "prune")
        if expected != int(row["history"]):
            raise ValueError(f"invalid version catalogue in {job}")
    if len(sites) != census[job, "calibrated"] or len(sites - hits) != census[job, "missed"]:
        raise ValueError(f"incomplete sweep for {job}")
    return sites, hits, len(rows)


def main():
    """Keep job-site pairs separate from distinct compiler guard numbers."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    census = {}
    for job, kind, count in re.findall(r"job=(\w+) (calibrated|missed)=(\d+)", args.log.read_text()):
        if (job, kind) in census:
            raise ValueError(f"duplicate count for {job}")
        census[job, kind] = int(count)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("job", "calibrated", "hit", "missed", "worker_hits", "kills", "reopens"))
    totals = [0] * 6
    all_sites, all_hits = set(), set()
    for index, job in enumerate(FAULTS["JOBS"]):
        sites, hits, kills = check(args.directory, census, index, job)
        data = [len(sites), len(hits), len(sites - hits), sum(role for _, role in hits),
                kills, 2 * kills]
        writer.writerow((job, *data))
        totals = [x + y for x, y in zip(totals, data)]
        all_sites.update(number for number, _ in sites)
        all_hits.update(number for number, _ in hits)
    writer.writerow(("all", *totals))
    print(f"Distinct compiler guards hit {len(all_hits)}/{len(all_sites)}", file=sys.stderr)
    if totals[2]:
        raise SystemExit("Some calibrated guard and worker combinations were not interrupted")


if __name__ == "__main__":
    main()
