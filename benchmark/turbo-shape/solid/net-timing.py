"""Time the in-memory control net check, excluding input parsing and output formatting."""

import argparse
import hashlib
import json
from pathlib import Path
import random
from statistics import median
import subprocess

from nets import encode, make


def replay(program, data):
    raw = subprocess.check_output([program,"--time"], input=data, timeout=120)
    return [tuple(map(int,line.split())) for line in raw.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native","rust","out"):
        parser.add_argument("--"+key, type=Path, required=True)
    args = parser.parse_args()
    seed, count, repeats, rounds = 761504, 512, 8, 9
    rng = random.Random(seed)
    rows = [make(i,rng) for i in range(count)]
    data = encode(rows)
    times = {"native":[], "rust":[]}
    for turn in range(rounds+1):
        results = {}
        for key in (("native","rust") if turn%2==0 else ("rust","native")):
            values = replay(getattr(args,key),data)
            if len(values)!=count or any(n<=0 or checksum<=0 for n,checksum in values):
                raise ValueError((key,"missing timing or empty result"))
            results[key] = [checksum for _,checksum in values]
            if turn:
                times[key].append(sum(n for n,_ in values))
        if results["native"]!=results["rust"]:
            raise ValueError("observed counts differ")
    elapsed = {k:median(v) for k,v in times.items()}
    output = dict(seed=seed,count=count,repeats=repeats,rounds=rounds,times_ns=times,
                  median_ns=elapsed,ratio=elapsed["rust"]/elapsed["native"],
                  input_sha256=hashlib.sha256(data).hexdigest())
    args.out.write_text(json.dumps(output,sort_keys=True,indent=2)+"\n")
    print(elapsed, output["ratio"])


if __name__=="__main__":
    main()
