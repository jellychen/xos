"""Count contiguous instruction sequences within lanes, without crossing program boundaries."""

import numpy as np


class Transitions:
    """Accumulate exact ordered triple frequencies and four-instruction coverage."""

    def __init__(self, operators):
        self.operators = operators
        self.triples = np.zeros(operators**3, np.int64)
        self.quads = np.zeros(operators**4, np.bool_)

    def observe(self, codes):
        """Include overlapping windows and repeated instructions in each independent row."""
        if codes.ndim != 2 or codes.shape[1] < 4 or codes.min() < 0 or codes.max() >= self.operators:
            raise ValueError("Invalid instruction stream")
        # Promote before combining bytes so large instruction sets cannot wrap.
        window = codes[:, :-2].astype(np.int32)
        window *= self.operators
        window += codes[:, 1:-1]
        window *= self.operators
        window += codes[:, 2:]
        self.triples += np.bincount(window.ravel(), minlength=len(self.triples))
        self.quads[window[:, :-1] * self.operators + codes[:, 3:]] = True

    def report(self, name, count, steps, require_all):
        """Reject missed windows or missing ordered triples in the million-program suites."""
        if self.triples.sum() != count * (steps - 2):
            raise ValueError(f"Incomplete instruction window count for {name}")
        covered = np.count_nonzero(self.triples)
        if require_all and covered != len(self.triples):
            raise ValueError(f"Missing ordered triples for {name}")
        print(f"Transitions {name} triples={covered}/{len(self.triples)} "
              f"frequency={self.triples.min()}..{self.triples.max()} "
              f"quads={np.count_nonzero(self.quads)}/{len(self.quads)}")
