"""Verify graph rejections against Warp compiler probes, without assigning numerical samples."""

from pathlib import Path

FAMILIES = ("indexedarray", "fabricarray", "indexedfabricarray")
OPERATIONS = ("atomic_add", "atomic_and", "atomic_cas", "atomic_exch", "atomic_max",
              "atomic_min", "atomic_or", "atomic_sub", "atomic_xor")
INDICES = ("int16", "int32", "int64", "int8", "uint16", "uint32", "uint64", "uint8")


def ranks():
    """Return the unimplemented native index signatures in fabric-ranks.py order."""
    for family, start in zip(FAMILIES[1:], (34, 46), strict=True):
        for rank in (3, 4):
            yield family, rank, start + rank - 3


def extrema():
    """Cover each concrete type, generic one-axis index and supported higher rank."""
    for group, family in enumerate(FAMILIES, 1):
        for name in ("atomic_min", "atomic_max"):
            for slot in range(12 if group == 1 else 10):
                yield family, name, 12 * group + slot, max(1, slot - 7)


def expected():
    """Describe the exact results of the four independent probes."""
    rank_lines, graph = [], []
    for family, rank, ordinal in ranks():
        rank_lines.append(f"{family} rank {rank} ordinal {ordinal} missing native index() " + " ".join(OPERATIONS))
        graph.extend(f"PARALLIX_REJECT,rank,{op},{ordinal},{family},{rank}" for op in OPERATIONS)
    regular, explicit = [], []
    for group, family in enumerate(FAMILIES, 1):
        for op in ("atomic_add", "atomic_sub", "atomic_min", "atomic_max"):
            failure = op in ("atomic_min", "atomic_max")
            for slot in range(12 if group == 1 else 10):
                rank, ordinal = max(1, slot - 7), 12 * group + slot
                index = INDICES[slot] if slot < 8 else "int32"
                status = "compile_error" if failure else "tape_missing_grad null_destination_control_passed"
                item = f"Observed {family} {op} {ordinal} {rank} {index} {status}"
                if slot != 8:
                    regular.append(item)
                elif failure:
                    explicit.append(item)
    graph.extend(f"PARALLIX_REJECT,adjoint,{op},{ordinal},{family},{rank}"
                 for family, op, ordinal, rank in extrema())
    regular.append("Observed 116 reverse signatures in Warp CPU only")
    explicit.append("Observed 6 reverse signatures in Warp CPU only")
    graph.append("Atomic rejection checks passed")
    return {"ranks.log": rank_lines, "views.log": regular, "explicit.log": explicit, "graph.log": graph}


def verify(path):
    """Reject omissions, changed failures, unverified statuses and duplicate results."""
    for name, desired in expected().items():
        lines = (Path(path) / name).read_text(encoding="utf-8").splitlines()
        if name == "graph.log":
            lines = [line for line in lines if not line.startswith("\x1b") or "warning:" not in line]
        if lines != desired:
            raise ValueError(f"Changed atomic rejection evidence in {name}")


def attach(signatures, evidence):
    """Record the reason and stage only, without claiming equivalent error text or values."""
    cases = [(family, op, ordinal, rank, "rank") for family, rank, ordinal in ranks() for op in OPERATIONS]
    cases.extend((*entry, "adjoint") for entry in extrema())
    for family, op, ordinal, rank, phase in cases:
        key = ("kernel", "warp." + op, ordinal)
        args = {"arr": f"{family}(ndim=1, dtype=Any)"}
        slot = ordinal % 12
        kind = INDICES[slot] if slot < 8 else "warp._src.types.Int"
        args.update({coord: kind for coord in "ijkl"[:rank]})
        if op == "atomic_cas":
            args["compare"] = "Any"
        args["value"] = "Any"
        match = "(" + ", ".join(args) + ")", ", ".join(f"{k}={v}" for k, v in args.items())
        if signatures.get(key) != match:
            raise ValueError(f"Changed rejected registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        if entry[4] != "unverified" or entry[2] != "unverified" or (phase == "rank" and entry[0] != "unverified"):
            raise ValueError(f"Contradictory atomic rejection evidence {key}")
        reason = ("Warp CPU u32 missing native index, graph rejects extra axes on Fabric rows" if phase == "rank"
                  else "Warp CPU f32 adjoint missing view data member, graph rejects view extremum adjoint")
        entry[4] = f"sampled atomic-rejection.{phase} ({reason})"
    if len(cases) != 100:
        raise ValueError("Incomplete rejected registration matrix")
