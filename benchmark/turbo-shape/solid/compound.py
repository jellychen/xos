"""Compare retained native solids with SolidCore compound topology and source identities."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','reference','report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=56569)
    parser.add_argument('--count', type=int, default=1000)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive count required')
    rng = random.Random(args.seed)
    pieces = Counter()
    hashes = {k: hashlib.sha256() for k in ('input','source','native','reference')}
    for first in range(0, args.count, 50):
        rows = []
        for _ in range(first,min(first+50,args.count)):
            count = rng.randrange(2,10)
            words = [count]
            for _ in range(count):
                kind = rng.randrange(4)
                pieces[('box','cylinder','frustum','tube')[kind]] += 1
                words.extend([kind, rng.randrange(50,1000)])
            rows.append(' '.join(map(str,words)))
        params = ('\n'.join(rows)+'\n').encode()
        run = subprocess.run([args.native,'--compound'],input=params,
                             capture_output=True,check=True,timeout=120)
        source, actual = zip(*(line.split(b'#') for line in run.stdout.splitlines()))
        source = b'\n'.join(source)+b'\n'
        expected = subprocess.run([args.reference,'--compound'],input=source,
                                  capture_output=True,check=True,timeout=120).stdout
        if len(actual) != len(rows):
            raise ValueError(('incomplete', first))
        for i, (a,b) in enumerate(zip(actual,expected.splitlines(),strict=True)):
            if a != b:
                raise ValueError((first+i, rows[i], a[:150], b[:150]))
        for k, data in dict(input=params,source=source,native=b'\n'.join(actual)+b'\n',
                            reference=expected).items():
            hashes[k].update(data)
    result = dict(reference='SolidCraft 2e34587e cad-values part::compound', count=args.count,
                  seed=args.seed,pieces=pieces,sha256={k:h.hexdigest() for k,h in hashes.items()},
                  mismatches=0)
    args.report.write_text(json.dumps(result,indent=2)+'\n')
    print(args.count, pieces)


if __name__ == '__main__':
    main()
