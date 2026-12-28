"""Check evidence rejection on copies of a successful Parallix trace and Warp inventory."""

import argparse
from collections import Counter
import csv
import os
from pathlib import Path
import re
import runpy
import sys
from tempfile import TemporaryDirectory

audit = runpy.run_path(str(Path(__file__).with_name("audit.py")))


def reject(operation, reason):
    """Reject unexpected failures as well as false passes."""
    try:
        operation()
    except ValueError as error:
        if reason in str(error):
            return
        raise
    raise AssertionError(f"Accepted invalid evidence, expected {reason}")


def special_checks(path):
    """Ensure a second adapter, a full CPU prefix and unchanged workload bytes are required."""
    special = runpy.run_path(str(Path(__file__).with_name("special-audit.py")))
    devices = ["CPU,0", "Metal,1"]
    for family, records in special["RECORDS"].items():
        size, digest = special["FIXTURES"][family]
        header = f"PARALLIX_FIXTURE,{size},{digest}"
        data = [record.format(device=device) for device in devices for record in records]

        def verify(rows):
            path.write_text("\n".join(rows) + "\n", encoding="utf-8")
            special["verify"](path, family, devices)

        verify([header, *data])
        for case, rows, reason in [
            ("reference", [header.replace(digest, "0" * 64), *data], "Warp reference bytes differ"),
            ("adapter", [header, *data[:len(records)]], "missing"),
            ("duplicate", [header, *data, data[0]], "unexpected"),
            ("error", [header, *data[:-1], data[-1][:-1] + "1"], "unexpected"),
            ("order", [header, *data[len(records):], *data[:len(records)]], "compare CPU first"),
            ("failure", [header, *data, "Traceback (most recent call last)"], "Failed test"),
        ]:
            reject(lambda: verify(rows), reason)
            print(f"Rejected {family} log {case}")


def atomic_checks(path):
    """Reject changed values, missing devices and concatenated or incomplete supplemental logs."""
    atomic = audit["ATOMIC_ADJOINTS"]
    devices = [("CPU", 0), ("Metal", 1)]
    words = atomic["reference"]()
    records = [f"PARALLIX_ATOMIC_ADJOINT,{name},{index},{key},{op}," + ",".join(map(str, raw))
               for name, index in devices for key, op, raw in words]
    passed = "Atomic adjoint checks passed"

    def verify(rows):
        path.write_text("\n".join(rows) + "\n", encoding="utf-8")
        atomic["verify"](path, devices, audit["BACKENDS"])

    verify([*records, passed])
    for column in (5, 5 + atomic["UNIQUE"], -1):
        row = records[-1].split(",")
        row[column] = str(int(row[column]) ^ 1)
        reject(lambda: verify([*records[:-1], ",".join(row), passed]), "Warp mismatch")
    for rows, reason in [
        (records, "Missing atomic adjoint"),
        ([*records[:-1], passed], "Incomplete or repeated"),
        ([*records, passed, passed], "Incomplete or repeated"),
        ([*records, records[0], passed], "Duplicate atomic adjoint"),
        ([*records[:len(words)], passed], "Missing atomic adjoint"),
        ([*records[len(words):], passed], "Expected CPU first"),
        ([records[1], *records[1:], passed], "Out-of-order"),
        ([*records, passed, "Atomic gradient mismatch"], "Failed atomic adjoint"),
    ]:
        reject(lambda: verify(rows), reason)
    print("Rejected changed atomic old values, final storage, operand gradients and malformed runs")


def ray_checks(path):
    """Require both result layouts, every field and a device matching the primary log."""
    rays = audit["RAYS"]
    rows = [f"PARALLIX_RAY_WORDS,{i}," + ",".join(map(str, words))
            for i, words in enumerate(rays["reference"]())]
    host, device = (f"PARALLIX_RAY_STRESS,CPU,0,{kind},347921,4097,159783,0" for kind in rays["STAGES"])

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        rays["verify"](path, required, audit["BACKENDS"])

    full = [*rows, host, *rows, device]
    verify(full)
    reject(lambda: verify(full, (("CPU", 0), ("Metal", 0))), "Incomplete ray evidence")
    for index in (0, 2, 6, 8, 9, 12, 15, 16, 22, 26, 32, 35, 38):
        fields = rows[-1].split(",")
        fields[index + 2] = str(int(fields[index + 2]) ^ 1)
        reject(lambda: verify([*full[:-2], ",".join(fields), device]), "Warp ray mismatch")
    for lines, reason in [
        ([*rows, host], "Incomplete ray evidence"),
        ([*rows, device], "Invalid ray summary"),
        ([*rows, host, rows[1]], "Incorrect ray lane order"),
        ([*rows, host.replace("347921", "0")], "Invalid ray summary"),
        ([*rows, host.replace("CPU", "Metal")], "CPU first"),
        ([*full[:-1], device.replace("CPU", "Metal")], "Different ray devices"),
        ([*full, *full], "Duplicate ray device"),
        ([*full, "Ray mismatch"], "Failed ray run"),
    ]:
        reject(lambda: verify(lines), reason)
    print("Rejected changed ray coordinates, derivatives, attributes and malformed device logs")


def factor_checks(path):
    """Require all typed factors, both halves of binary64 and independent gradient columns."""
    layout = audit["FACTOR"]
    prefix = "PARALLIX_FACTOR,CPU,0,"
    lines = [prefix + row for row in layout["reference"]()]

    def verify(rows, required=()):
        path.write_text("\n".join(rows + ["Factor checks passed"]) + "\n", encoding="ascii")
        return layout["verify"](path, required, audit["BACKENDS"])

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing matrix factor CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated factor")
    reject(lambda: verify(lines, (("Metal", 0),)), "Missing factor results")
    reject(lambda: verify(lines[:3] + lines[4:]), "Factor Warp mismatch")
    reject(lambda: verify(lines + lines), "Unexpected factor record")
    for index, column in ((0, 10), (2, 11), (4, -1), (7, -2), (13, -1), (17, -1), (19, 9)):
        damaged = lines.copy()
        fields = damaged[index].split(",")
        fields[column] = str(int(fields[column]) ^ 1)
        damaged[index] = ",".join(fields)
        reject(lambda: verify(damaged), "Factor Warp mismatch")
    polar = runpy.run_path(str(Path(__file__).with_name("factor.py")))["check_polar"]
    roster = (("CPU", 0), ("Metal", 0))
    records = [f"PARALLIX_POLAR,{name},{index},1000000,3290129123,18000000,0,0"
               for name, index in roster] + ["Polar checks passed"]

    def compare(rows):
        path.write_text("\n".join(rows) + "\n", encoding="ascii")
        polar(path, roster)

    compare(records)
    for rows in (records[1:], records[:-1], records * 2, [*records[1::-1], records[-1]],
                 [records[0][:-1] + "1", *records[1:]]):
        reject(lambda: compare(rows), "Incomplete polar results")
    reject(lambda: compare([*records, "Polar mismatch"]), "Failed polar run")
    print("Rejected corrupted factors, gradients, polar results, missing overloads and devices")


def rotation_checks(path):
    """Reject lost integer adjoints, half or double cases, bad raw words and false host rosters."""
    layout = audit["ROTATION"]
    lines = ["PARALLIX_HOST_ROTATION,CPU,0," + row for row in layout["reference"]()]

    def verify(rows, required=()):
        path.write_text("\n".join(rows + ["Host rotation checks passed"]) + "\n", encoding="ascii")
        return layout["verify"](path, required)

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing rotation CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated rotation")
    reject(lambda: verify(lines, (("CPU JIT", 0),)), "Missing rotation results")
    reject(lambda: verify([lines[0].replace("CPU", "Metal"), *lines[1:]]), "Unexpected rotation record")
    reject(lambda: verify(lines[:-3] + lines[-2:]), "Rotation Warp mismatch")
    for index, column in ((0, -1), (1, 10), (-3, 11), (-2, -1), (-1, -2)):
        damaged = lines.copy()
        fields = damaged[index].split(",")
        fields[column] = str(int(fields[column]) ^ 1)
        damaged[index] = ",".join(fields)
        reject(lambda: verify(damaged), "Rotation Warp mismatch")


def quaternion_checks(path):
    """Reject dropped overloads, corrupted gradients and hardware presented as host evidence."""
    layout = audit["QUATERNION"]
    lines = ["PARALLIX_QUATERNION,CPU,0," + row for row in layout["reference"]()]

    def verify(rows, required=()):
        path.write_text("\n".join(rows + ["Quaternion angle checks passed"]) + "\n", encoding="ascii")
        return layout["verify"](path, required)

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing quaternion CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated quaternion")
    reject(lambda: verify(lines, (("CPU JIT", 0),)), "Missing quaternion results")
    reject(lambda: verify([lines[0].replace("CPU", "Metal"), *lines[1:]]), "Unexpected quaternion record")
    reject(lambda: verify(lines[:12] + lines[13:]), "Quaternion Warp mismatch")
    for column in (10, 11, -2, -1):
        damaged = lines.copy()
        fields = damaged[-2].split(",")
        fields[column] = str(int(fields[column]) ^ 1)
        damaged[-2] = ",".join(fields)
        reject(lambda: verify(damaged), "Quaternion Warp mismatch")


    portable = ["PARALLIX_PORTABLE_ROTATION,CPU,0," + row
                for row, case in zip(layout["reference"](), layout["cases"]()) if case[2] != 64]
    portable += ["Portable CPU vs Warp 0/7772 unequal", "Portable rotation checks passed on 1 devices"]

    def check_portable(rows):
        path.write_text("\n".join(rows) + "\n", encoding="ascii")
        return layout["verify_portable"](path, (), audit["BACKENDS"])

    check_portable(portable)
    reject(lambda: check_portable(portable[:-2] + portable[-1:]), "Missing or unequal portable")
    reject(lambda: check_portable(portable[:-1] + [portable[-1].replace("1 devices", "7 devices")]),
           "Wrong portable rotation device count")
    reject(lambda: check_portable(portable[1:]), "Missing first portable rotation")
    reject(lambda: check_portable(portable[:1] + portable[2:]), "Portable rotation Warp mismatch")


def texture_checks(path):
    """Do not merge channel widths or drop LOD derivatives."""
    layout = audit["TEXTURE"]
    lines = ["PARALLIX_TEXTURE,CPU,0," + row for row in layout["reference"]()]

    def verify(rows):
        path.write_text("\n".join(rows + ["Texture adjoint checks passed"]) + "\n", encoding="ascii")
        return layout["verify"](path, (), audit["BACKENDS"])

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing texture adjoint CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated texture adjoint")
    reject(lambda: verify(lines[:1] + lines[2:]), "Texture adjoint Warp mismatch")
    damaged = lines.copy()
    damaged[-1] = damaged[-1].rsplit(",", 1)[0] + ",4294967296"
    reject(lambda: verify(damaged), "Texture adjoint Warp mismatch")


def sampling_checks(path):
    """Reject omitted seeds, mismatched backends and corrupted voxel accumulations."""
    layout = audit["SAMPLING"]
    reference = layout["reference"]()
    lines = ["PARALLIX_SAMPLING,CPU,0," + row for row in reference]
    done = "Volume sampling checks passed"

    def verify(rows):
        path.write_text("\n".join(rows + [done]) + "\n", encoding="ascii")
        return layout["verify"](path, (), audit["BACKENDS"])

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing sampling CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated volume sampling")
    damaged = lines.copy()
    damaged[-1] = damaged[-1].rsplit(",", 1)[0] + ",4294967296"
    reject(lambda: verify(damaged), "Volume sampling Warp mismatch")
    damaged[0] = damaged[0].rsplit(",", 1)[0]
    reject(lambda: verify(damaged), "Volume sampling Warp mismatch")
    changed = lines.copy()
    changed[4] = changed[4].replace(",CPU,", ",Metal,")
    reject(lambda: verify(changed), "Changed volume sampling device order")
    reject(lambda: verify(lines[:4] + lines), "Volume sampling Warp mismatch")


def affine_checks(path):
    """Check the complete FP32 and FP64 roster, including late derivative columns."""
    layout = audit["AFFINE"]
    reference = layout["reference"]()
    lines = ["PARALLIX_AFFINE,CPU,0," + row for row in reference]
    done = "Volume affine checks passed"

    def verify(rows):
        path.write_text("\n".join(rows + [done]) + "\n", encoding="ascii")
        return layout["verify"](path, (), audit["BACKENDS"])

    if verify(lines) != (("CPU", 0),):
        raise AssertionError("Missing affine CPU")
    reject(lambda: verify(lines[:-1]), "Incomplete or repeated volume affine")
    damaged = lines.copy()
    damaged[-1] = damaged[-1].rsplit(",", 1)[0] + ",4294967296"
    reject(lambda: verify(damaged), "Volume affine Warp mismatch")
    reject(lambda: verify(lines[:4] + lines), "Volume affine Warp mismatch")


def aggregate_checks(path):
    """Reject a single changed result or seed derivative, missing devices and false totals."""
    layout = audit["AGGREGATE"]
    devices = (("CPU", 0), ("Metal", 1))
    rows = [f"PARALLIX_AGGREGATE,{name},{index},{record}" for record in layout["reference"]()
            for name, index in devices]
    total = "Compared aggregate words 182508"
    done = "Aggregate checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, total, done])
    for index in (0, 1, 75, -4, -1):
        for word in (11, -1):
            changed = rows.copy()
            fields = changed[index].split(",")
            fields[word] = str(int(fields[word]) ^ 1)
            changed[index] = ",".join(fields)
            reject(lambda: verify([*changed, total, done]), "Warp mismatch")
    reject(lambda: verify([*rows[::2], total, done]), "Missing aggregate results")
    reject(lambda: verify([*rows[:4], *rows[6:], total, done]), "Warp mismatch")
    reject(lambda: verify([*rows, total, total, done]), "Invalid aggregate total")
    reject(lambda: verify([*rows, total, done, done]), "Incomplete or repeated")
    reject(lambda: verify([*rows, total, done, "Aggregate comparison failed"]), "Failed aggregate run")
    print("Rejected altered aggregate values, gradients, device rosters and totals")


def generic_checks(path):
    """Enforce all shapes, raw words and adapter rosters, including negative zero."""
    layout = audit["GENERIC"]
    devices = (("CPU", 0), ("Metal", 1))
    rows = [f"PARALLIX_GENERIC,{name},{ordinal},{record}" for record in layout["reference"]()
            for name, ordinal in devices]
    done = "Generic checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, done])
    for i in range(len(rows)):
        changed = rows.copy()
        fields = rows[i].split(",")
        fields[-1] = str(int(fields[-1]) ^ 1)
        changed[i] = ",".join(fields)
        reject(lambda: verify([*changed, done]), "Warp mismatch")
    reject(lambda: verify([*rows[::2], done]), "Missing generic results")
    reject(lambda: verify([*rows[:4], *rows[6:], done]), "Warp mismatch")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated")
    reject(lambda: verify([*rows, done, "Generic comparison failed"]), "Failed generic run")
    print("Rejected altered generic results, shapes and missing devices")


def print_checks(path):
    """Reject plausible but partial, stale, reordered and bit-corrupted logs."""
    layout = audit["PRINT"]
    devices = (("CPU", 0), ("Metal", 1))
    rows = [f"PARALLIX_PRINT,{name},{ordinal},{row}" for row in layout["reference"]()
            for name, ordinal in devices]
    done = "Print checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify(rows), "Missing print results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated")
    reject(lambda: verify([*rows[::2], done]), "Missing print results")
    reject(lambda: verify([*rows[:2], rows[3], rows[2], *rows[4:], done]), "Changed print device order")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated")
    for index, column in ((0, 4), (1, 15), (2, 16), (3, 17), (4, -15), (5, -1)):
        changed = rows.copy()
        fields = rows[index].split(",")
        fields[column] = str(int(fields[column]) ^ 1)
        changed[index] = ",".join(fields)
        reject(lambda: verify([*changed, done]), "Print Warp mismatch")
    print("Rejected changed print logs, missing adjoints, altered gradients and incomplete devices")


def launch_checks(path):
    """Reject omitted shapes, changed unpacking, member lengths and hidden width differences."""
    layout = audit["LAUNCH"]
    devices = (("CPU", 0), ("Metal", 1))
    rows = [f"PARALLIX_LAUNCH,{name},{ordinal},{record}" for record in layout["reference"]()
            for name, ordinal in devices]
    wide = ["PARALLIX_WIDE,CPU,0," + row for row in layout["width_records"]()[1]]
    finished = "Wide checks passed"
    done = "Launch checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, *wide, finished, done])
    reject(lambda: verify([*rows, done]), "Missing wide results")
    reject(lambda: verify([*rows, *wide[:-1], finished, done]), "Incomplete or repeated wide")
    reject(lambda: verify([*rows, wide[0], wide[1][:-1] + "9", finished, done]), "Wide Warp mismatch")
    reject(lambda: verify([*rows, *wide, finished, finished, done]), "Incomplete or repeated wide")
    reject(lambda: verify([*rows[:12], *rows[24:], *wide, finished, done]), "Warp mismatch")
    for i, col in ((0, 5), (1, 6), (1, 7), (2, -14), (5, -10), (6, -6), (-1, -1), (-2, -2), (13, -1), (24, -3)):
        changed = rows.copy()
        fields = rows[i].split(",")
        fields[col] = str(int(fields[col]) ^ 1)
        changed[i] = ",".join(fields)
        reject(lambda: verify([*changed, done]), "Warp mismatch")
    reject(lambda: verify([*rows[::2], done]), "Missing launch results")
    reject(lambda: verify([*rows[:4], *rows[6:], done]), "Warp mismatch")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated")
    print("Rejected altered thread coordinates, lengths, device lists and physical block sizes")


def near_checks(path):
    """Reject altered messages, missing comparisons and duplicate CPU anchors."""
    layout = audit["NEAR"]
    devices = (("CPU", 0), ("Vulkan", 1))
    rows = [f"PARALLIX_NEAR,{name},{ordinal},{record}" for record in layout["reference"]()
            for name, ordinal in devices]
    done = "Near checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, done])
    for i in (0, 3, 6, 9, 20, 34, 43, 51, 60, 66, 69):
        changed = rows.copy()
        changed[i] = rows[i][:-2] + "20"
        reject(lambda: verify([*changed, done]), "Warp mismatch")
    for trace, reason in [
        ([*rows[::2], done], "Missing near results"),
        ([rows[0], *rows, done], "Duplicate or unexpected"),
        ([*rows[:8], *rows[10:], done], "Warp mismatch"),
        ([*rows[:-1], done], "Incomplete or repeated"),
        ([*rows, done, done], "Incomplete or repeated"),
        ([*rows, done, "Near comparison failed"], "Failed near run"),
    ]:
        reject(lambda: verify(trace), reason)
    print("Rejected changed diagnostic bytes, missing typed cases and omitted adapters")


def rejection_checks(root, rows):
    """Ensure a failed compiler probe cannot add forward, gradient or device coverage."""
    layout = audit["REJECTIONS"]
    expected = layout["expected"]()
    for filename, lines in expected.items():
        (root / filename).write_text("\n".join(lines) + "\n", encoding="utf-8")
    layout["verify"](root)
    for filename, lines in expected.items():
        path = root / filename
        for changed in (lines[1:], lines + lines[:1], [*lines[:-1], "different failure"]):
            path.write_text("\n".join(changed) + "\n", encoding="utf-8")
            reject(lambda: layout["verify"](root), "Changed atomic rejection evidence")
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    evidence = {}
    signatures = {row[:3]: row[3:5] for row in rows}
    layout["attach"](signatures, evidence)
    if len(evidence) != 100 or any(row[:4] != ["unverified"] * 4 for row in evidence.values()):
        raise AssertionError("Unexpected credit for negative tests")
    reject(lambda: layout["attach"](signatures, evidence), "Contradictory atomic rejection")
    del signatures[next(iter(evidence))]
    reject(lambda: layout["attach"](signatures, {}), "Changed rejected registration")
    print("Rejected incomplete atomic probes, substituted failures and duplicate evidence")


def field_checks(path):
    """Reject forged Warp values, mismatched modes and incomplete device lists."""
    layout = audit["FIELDS"]
    devices = (("CPU", 0), ("CPU JIT", 0), ("Metal", 1))
    rows = [f"PARALLIX_FIELD,{name},{index},{case}"
            for label, case in layout["reference"]().items() for name, index in devices
            if label != "angular.host" or name in layout["HOSTS"]]
    done = "Field checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, done])
    for i, column in ((0, -1), (1, 5), (3, -2), (-7, -5), (-6, -1), (-5, -1),
                      (-4, -2), (-3, 7), (-2, 9), (-1, -2)):
        parts = rows[i].split(",")
        parts[column] = str(int(parts[column]) ^ 1)
        altered = rows.copy()
        altered[i] = ",".join(parts)
        reject(lambda: verify([*altered, done]), "word or counter mismatch")
    copied = rows[-5].replace("CPU,0", "Metal,1", 1)
    for trace, reason in [
        ([*rows[1:], done], "Missing field results"),
        ([*rows[:2], rows[1], *rows[2:], done], "Duplicate or unexpected"),
        ([*rows[:-3], copied, *rows[-3:], done], "device or program order"),
        ([*rows[:-4], *rows[-3:], done], "device or program order"),
        ([*rows[:-1], done], "device or program order"),
        ([*rows, done, done], "Repeated field completion"),
        ([*rows, done, rows[-1]], "Unexpected field record"),
        ([*rows, done, "Field comparison failed"], "Failed field run"),
    ]:
        reject(lambda: verify(trace), reason)
    print("Rejected altered field gradients, states, portable counts and false host evidence")


def dispatch_checks(path):
    """Require full fixed array storage, both cotangents and the CPU anchor."""
    layout = audit["ATOMIC_DISPATCH"]
    devices = (("CPU", 0), ("Metal", 1))
    rows = [f"PARALLIX_ATOMIC_DISPATCH,{name},{index},{case}"
            for case in layout["reference"]() for name, index in devices]
    done = "Atomic dispatch checks passed"

    def verify(trace):
        path.write_text("\n".join(trace) + "\n", encoding="utf-8")
        layout["verify"](path, devices, audit["BACKENDS"])

    verify([*rows, done])
    for i, column in ((0, 5), (0, 6), (16, -1), (-10, -1), (-1, -1), (-1, -38), (-1, -75)):
        fields = rows[i].split(",")
        fields[column] = str(int(fields[column]) ^ 1)
        changed = rows.copy()
        changed[i] = ",".join(fields)
        reject(lambda: verify([*changed, done]), "Warp mismatch")
    for trace, reason in [
        ([*rows[::2], done], "Missing atomic dispatch results"),
        ([*rows[1:], done], "Duplicate or unexpected"),
        ([*rows[:4], *rows[6:], done], "Warp mismatch"),
        ([*rows[:-1], done], "Incomplete or repeated"),
        ([*rows, done, done], "Incomplete or repeated"),
        ([*rows, done, "Atomic dispatch comparison failed"], "Failed atomic dispatch run"),
    ]:
        reject(lambda: verify(trace), reason)
    print("Rejected damaged atomic traces, gradients, omitted programs and false device evidence")


def contact_checks(path):
    """Reject any changed intersection, weight, distance or gradient and incomplete reports."""
    layout = audit["CONTACT"]
    rows = ["PARALLIX_CONTACT,CPU,0," + line for line in layout["reference"]()]
    done = "Contact checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing contact results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated contact")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated contact")
    for i, line in enumerate(rows):
        for index in (*range(8, 24 if i == 0 else 9), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Contact Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first contact program")
    print("Rejected changed contact results and incomplete device logs")


def state_checks(path):
    """Reject any changed slot, count, payload or draw and incomplete reports."""
    layout = audit["TILE_STATE"]
    rows = ["PARALLIX_TILE_STATE,CPU,0," + line for line in layout["reference"]()]
    done = "Tile state checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing tile state results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated tile state")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated tile state")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Tile state Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first tile state program")
    print("Rejected changed tile state results and incomplete device logs")


def pivot_checks(path):
    """Reject any changed factor, pivot, status or gradient and incomplete reports."""
    layout = audit["PIVOT"]
    rows = ["PARALLIX_PIVOT,CPU,0," + line for line in layout["reference"]()]
    done = "Pivot checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing pivot results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated pivot")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated pivot")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Pivot Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first pivot program")
    print("Rejected changed pivot results and incomplete device logs")


def spectrum_checks(path):
    """Reject any changed complex component or gradient and incomplete reports."""
    layout = audit["SPECTRUM"]
    rows = ["PARALLIX_SPECTRUM,CPU,0," + line for line in layout["reference"]()]
    done = "Spectrum checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing spectrum results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated spectrum")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated spectrum")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Spectrum Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first spectrum program")
    print("Rejected changed spectrum results and incomplete device logs")


def elements_checks(path):
    """Reject any changed element or scattered gradient and incomplete reports."""
    layout = audit["ELEMENTS"]
    rows = ["PARALLIX_ELEMENTS,CPU,0," + line for line in layout["reference"]()]
    done = "Elements checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing elements results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated elements")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated elements")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Elements Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first elements program")
    print("Rejected changed elements results and incomplete device logs")


def tile_atomic_checks(path):
    """Reject any changed destination, previous value or gradient and incomplete reports."""
    layout = audit["TILE_ATOMIC"]
    rows = ["PARALLIX_TILE_ATOMIC,CPU,0," + line for line in layout["reference"]()]
    done = "Tile-atomic checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing tile-atomic results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated tile-atomic")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated tile-atomic")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Tile-atomic Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first tile-atomic program")
    print("Rejected changed tile-atomic results and incomplete device logs")


def presence_checks(path):
    """Reject any changed predicate, branch or gradient and incomplete reports."""
    layout = audit["PRESENCE"]
    rows = ["PARALLIX_PRESENCE,CPU,0," + line for line in layout["reference"]()]
    done = "Presence checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing presence results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated presence")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated presence")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Presence Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first presence program")
    print("Rejected changed presence results and incomplete device logs")


def gemm_checks(path):
    """Reject any changed matrix element or gradient and incomplete reports."""
    layout = audit["GEMM"]
    rows = ["PARALLIX_GEMM,CPU,0," + line for line in layout["reference"]()]
    done = "Gemm checks passed"

    errors = layout["errors"]()

    def verify(lines, required=(("CPU", 0),), header=errors):
        path.write_text("\n".join([*header, *lines]) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    for header in (errors[1:], [*errors, errors[-1]], [*errors[:-1], errors[-1] + "!"]):
        reject(lambda: verify([*rows, done], header=header), "Missing or changed complex rejection")
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing gemm results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated gemm")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated gemm")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Gemm Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first gemm program")
    print("Rejected changed gemm results and incomplete device logs")


def triangular_checks(path):
    """Reject any changed solution, factor or gradient and incomplete reports."""
    layout = audit["TRIANGULAR"]
    rows = ["PARALLIX_TRIANGULAR,CPU,0," + line for line in layout["reference"]()]
    done = "Triangular checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    i = layout["KINDS"].index("chain")
    tape = 'PARALLIX_SOLVE_TAPE,CPU,0,256,2855771,768,0,0,0'
    verify([*rows[:i], tape, *rows[i:], done])
    for extra in ([], [tape, tape]):
        reject(lambda: verify([*rows[:i], *extra, *rows[i:], done]), "Invalid resident triangular")
    for col in range(2, 9):
        fields = tape.split(",")
        fields[col] = str(int(fields[col]) + 1)
        reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i:], done]), "Invalid resident triangular")
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing triangular results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated triangular")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated triangular")
    for i, line in enumerate(rows):
        for index in (*range(8, 8 + layout["OUTPUTS"][i]), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Triangular Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first triangular program")
    print("Rejected changed triangular results and incomplete device logs")


def cursor_checks(path):
    """Reject any changed mask, count or exhaustion status and incomplete reports."""
    layout = audit["CURSOR"]
    rows = ["PARALLIX_CURSOR,CPU,0," + line for line in layout["reference"]()]
    legacy = ["PARALLIX_CURSOR,CPU,0," + line for line in layout["reference"](True)]
    done = "Cursor checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*legacy, done]), "Cursor Warp mismatch")
    layout["verify"](path, (), audit["BACKENDS"], legacy=True)
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing cursor results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated cursor")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated cursor")
    for i, line in enumerate(rows):
        for index in (*range(8, 11), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Cursor Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first cursor program")
    resident = ["PARALLIX_CURSOR,CPU,0," + line for line in layout["reference"](resident=True)]

    def retained(lines, refit=False):
        path.write_text("\n".join([*lines, done]) + "\n", encoding="utf-8")
        layout["verify"](path, (), audit["BACKENDS"], resident=not refit, refit=refit)

    retained(resident)
    reject(lambda: retained(rows), "Missing first cursor program")
    reject(lambda: retained(resident[:-1]), "Incomplete or repeated cursor")
    reject(lambda: retained([*resident[:-1], resident[-1][:-1] + "1"]), "Cursor Warp mismatch")
    moved = ["PARALLIX_CURSOR,CPU,0," + line for line in layout["reference"](refit=True)]
    retained(moved, True)
    reject(lambda: retained(resident, True), "Missing first cursor program")
    reject(lambda: retained(moved[:-1], True), "Incomplete or repeated cursor")
    reject(lambda: retained([*moved[:-1], moved[-1][:-1] + "1"], True), "Cursor Warp mismatch")
    print("Rejected changed cursor walks and incomplete device logs")


def point_checks(path):
    """Reject any changed coordinate, gradient, face or sign and incomplete reports."""
    layout = audit["POINT"]
    rows = ["PARALLIX_POINT,CPU,0," + line for line in layout["reference"]()]
    done = "Mesh point checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing mesh point results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated mesh point")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated mesh point")
    for i, line in enumerate(rows):
        for index in (*range(8, 17), -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Mesh point Warp mismatch")
    reject(lambda: verify([rows[1], rows[0], *rows[2:], done]), "Missing first mesh point program")
    print("Rejected changed point queries, derivatives and incomplete device logs")


def grid_checks(path):
    """Reject omitted cursors, reordered candidates, incorrect filters and truncated records."""
    layout = audit["GRID"]
    rows = ["PARALLIX_GRID,CPU,0," + line for line in layout["reference"]()]
    done = "Grid precision checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing grid precision results")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated grid precision")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated grid precision")
    for i, line in enumerate(rows):
        for index in (9, 10, 11, 12, 13, 14, -1):
            fields = line.split(",")
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]),
                   "Grid precision Warp mismatch")
    fields = rows[0].split(",")
    fields[14], fields[15] = fields[15], fields[14]
    reject(lambda: verify([",".join(fields), *rows[1:], done]), "Grid precision Warp mismatch")
    print("Rejected changed grid permutations, cursors, candidate order and incomplete device logs")


def search_checks(path):
    """Reject missing types, modified bounds, omitted high halves or stale atomic summaries."""
    layout = audit["SEARCH"]
    rows = [f"PARALLIX_SEARCH,CPU,0,{label},257,393482651,{width},0,{words}"
            for label, width, words in layout["reference"]()]
    done = "Search checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing search results")
    for i, (_, size, _) in enumerate(layout["reference"]()):
        for column in range(size // 257):
            fields = rows[i].split(",")
            index = 8 + column
            fields[index] = str(int(fields[index]) ^ 1)
            reject(lambda: verify([*rows[:i], ",".join(fields), *rows[i+1:], done]), "Search Warp mismatch")
    reject(lambda: verify([*rows[:-1], done]), "Incomplete or repeated search")
    reject(lambda: verify([*rows, done, done]), "Incomplete or repeated search")
    reject(lambda: verify(rows), "Missing search results")
    reject(lambda: verify([*rows, done, "Search comparison failed"]), "Failed search run")
    def generic(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"], generic=True)

    explicit = [f"PARALLIX_SEARCH,CPU,0,{label},257,{layout['GENERIC_SEED']},{width},0,{words}"
                for label, width, words in layout["reference"](True)]
    generic([*explicit, done])
    reject(lambda: generic([*rows, done]), "Search Warp mismatch")
    reject(lambda: verify([*explicit, done]), "Search Warp mismatch")
    reject(lambda: generic([*explicit[:-1], done]), "Incomplete or repeated search")
    reject(lambda: generic([*explicit, done], (("Metal", 0),)), "Missing search results")
    for i, line in enumerate(explicit):
        for column in (8, 9, 10, -1):
            fields = line.split(",")
            fields[column] = str(int(fields[column]) ^ 1)
            reject(lambda: generic([*explicit[:i], ",".join(fields), *explicit[i+1:], done]), "Search Warp mismatch")
    print("Rejected changed generic search results, ordinary overloads and missing devices")

    atomic = [f"PARALLIX_ATOMIC16,CPU,0,{dtype},{op},2983216147,327680,0,0,0"
              for dtype, ops in (("f16", ("add", "sub")), ("bf16", ("add", "sub", "min", "max")))
              for op in ops]

    def verify_atomic(data, *, dual=False):
        path.write_text("\n".join(data) + "\nAtomic16 checks passed\n", encoding="utf-8")
        layout["verify_atomics"](path, (), audit["BACKENDS"], dual=dual)

    verify_atomic(atomic)
    variants = [line.replace("ATOMIC16", prefix + "ATOMIC16")
                for prefix in ("", "RAW_", "IR_", "RAW_IR_") for line in atomic]
    verify_atomic(variants, dual=True)
    for i in range(5, len(variants), 6):
        reject(lambda: verify_atomic(variants[:i] + variants[i+1:], dual=True), "Incomplete or repeated atomic16")
        changed = variants.copy()
        changed[i] = changed[i][:-1] + "1"
        reject(lambda: verify_atomic(changed, dual=True), "Atomic16 Warp mismatch")
    reject(lambda: verify_atomic(atomic[:-1]), "Incomplete or repeated atomic16")
    for i in range(3):
        fields = atomic[-1].split(",")
        fields[-1-i] = "1"
        reject(lambda: verify_atomic([*atomic[:-1], ",".join(fields)]), "Atomic16 Warp mismatch")
    print("Rejected changed search columns, missing types and stale atomic16 counters")


def tile_checks(path):
    """Drop one result or change each of the three independently seeded derivatives."""
    layout = audit["TILE_ADJOINTS"]
    rows = [f"PARALLIX_TILE_ADJOINT,CPU,0,{label},5,2915847923,{width},0,0,{words}"
            for label, width, words in layout["reference"]()]
    done = "Tile adjoint checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing tile adjoint results")
    for i, (_, width, _) in enumerate(layout["reference"]()):
        for column in range(width):
            fields = rows[i].split(",")
            fields[9 + column] = str(int(fields[9 + column]) ^ 1)
            changed = rows.copy()
            changed[i] = ",".join(fields)
            reject(lambda: verify([*changed, done]), "Tile adjoint Warp mismatch")
    for lines, reason in [
        (rows[1:], "Missing first tile adjoint"),
        ([rows[0], *rows], "Duplicate or unexpected tile adjoint device"),
        ([rows[0], rows[1].replace("CPU,0", "Metal,0")], "Changed tile adjoint device order"),
        ([rows[0].replace("2915847923", "1")], "Tile adjoint Warp mismatch"),
        ([rows[0].split(",0,0,")[0] + ",0,0"], "Tile adjoint Warp mismatch"),
        ([*rows[:-1], done], "Incomplete or repeated tile adjoint"),
        ([*rows, done, done], "Incomplete or repeated tile adjoint"),
        ([*rows, done, "Tile adjoint comparison failed"], "Failed tile adjoint run"),
        (rows, "Missing tile adjoint results"),
    ]:
        reject(lambda: verify(lines), reason)
    print("Rejected changed tile columns, derivative omissions and incomplete device logs")


def view_checks(path):
    """Require the view seed, isolated gradients and live control for every family."""
    layout = audit["ATOMIC_VIEWS"]
    rows = [f"PARALLIX_ATOMIC_VIEW,CPU,0,{label},{seed},{data}" for label, seed, data in layout["reference"]()]
    done = "Atomic view checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, required, audit["BACKENDS"])

    verify([*rows, done])
    reject(lambda: verify([*rows, done], (("Metal", 0),)), "Missing atomic view results")
    for index in (0, 21, 22, 39, 40, 57):
        for offset in (5, 21, -111, -74, -1):
            changed = rows.copy()
            fields = changed[index].split(",")
            fields[offset] = str(int(fields[offset]) ^ 1)
            changed[index] = ",".join(fields)
            reject(lambda: verify([*changed, done]), "Atomic view Warp mismatch")
    for lines, reason in [
        (rows[1:], "Missing first atomic view"),
        ([rows[0], *rows], "Duplicate or unexpected atomic view"),
        ([rows[0], rows[1].replace("CPU,0", "Metal,0")], "Changed atomic view device order"),
        ([rows[0].replace("CPU,0", "CPU,1")], "Unexpected atomic view host index"),
        ([rows[0].replace(str(layout["SEED"]), "1")], "Atomic view Warp mismatch"),
        ([*rows[:-1], done], "Incomplete or repeated atomic view"),
        ([*rows, done, rows[0]], "Unexpected atomic view record"),
        ([*rows, done, done], "Incomplete or repeated atomic view"),
        ([*rows, done, "Atomic view mismatch"], "Failed atomic view run"),
        (rows, "Missing atomic view results"),
    ]:
        reject(lambda: verify(lines), reason)
    print("Rejected changed atomic view primals, seeds, isolated and mixed gradients and incomplete runs")


def rigid_checks(path):
    """Reject partial matrices, mismatched adapters and invented zero totals."""
    rigid = audit["RIGID"]
    cases = rigid["reference"]()
    rows, count = [], 0
    for label, width, gradients, expected in cases:
        rows.append(f"PARALLIX_RIGID,CPU,0,{label},37,3544800181,{width},{gradients},0,0,{expected}")
        count += 37 * (width + gradients)
    if count != 84545:
        raise AssertionError("Changed rigid output or derivative widths")
    total = "PARALLIX_RIGID_TOTAL,1,84545,0"
    done = "Rigid precision checks passed"

    def check(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        rigid["verify"](path, required, audit["BACKENDS"])

    full = [*rows, total, done]
    check(full)
    reject(lambda: check(full, (("CPU", 0), ("Metal", 0))), "Incomplete rigid evidence")
    for precision in (16, 32, 64):
        for name in ("transform_point.av", "quat_from_matrix.a"):
            index = next(i for i, case in enumerate(cases) if case[0] == f"rigid{precision}.{name}")
            for offset in (0, cases[index][1], -1):
                fields = rows[index].split(",")
                column = 10 + offset if offset >= 0 else offset
                fields[column] = str(int(fields[column]) ^ 1)
                changed = full.copy()
                changed[index] = ",".join(fields)
                reject(lambda: check(changed), "Warp rigid mismatch")
    for lines, reason in [
        (full[1:], "Missing first rigid program"),
        ([rows[0], *full], "Duplicate or unexpected rigid device"),
        ([rows[0], rows[1].replace("CPU,0", "Metal,0")], "Rigid device order changed"),
        ([rows[0].replace("3544800181", "1")], "Incorrect rigid summary"),
        ([*rows[:-1], total, done], "Invalid rigid totals"),
        ([*rows, total[:-1] + "1", done], "Invalid rigid totals"),
        ([*rows, done], "Invalid rigid completion"),
        ([*full, total], "Trailing rigid record"),
        ([*full, "Rigid precision mismatch"], "Failed rigid run"),
        (full[:-1], "Incomplete rigid evidence"),
    ]:
        reject(lambda: check(lines), reason)
    print("Rejected changed rigid outputs, input gradients, omitted programs and false device evidence")


def double_checks(path):
    """Reject false zero counts, incorrect overloads and device labels."""
    layout = audit["DOUBLES"]
    prefix = layout["markers"]()
    counter = "PARALLIX_DOUBLE_COUNTS,CPU,0,1807354091,8193,acos,0,0,0"
    words = "PARALLIX_DOUBLE_WORDS,CPU,0,0" + ",0" * 120

    def check(lines):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        layout["verify"](path, (("CPU", 0),))

    for lines, reason in [
        (prefix[1:], "Incorrect double math registration"),
        ([prefix[0].replace(",3,", ",4,")], "Incorrect double math registration"),
        ([*prefix[:-1], prefix[-1][:-1] + "0"], "Incorrect double math registration"),
        ([*prefix, words.replace("CPU", "Metal")], "Invalid double math adapter"),
        ([*prefix, words, words], "Invalid double math row"),
        ([*prefix, words[:-2]], "Invalid double math row"),
        ([*prefix, words + "4294967296"], "Invalid double math word"),
        ([*prefix, counter], "Warp binary64 output mismatch"),
        ([*prefix, words, "Double math checks passed"], "Invalid double math completion"),
    ]:
        reject(lambda: check(lines), reason)
    # A full stream of zeros with perfect counters must still fail the independent digest.
    rows = [f"PARALLIX_DOUBLE_WORDS,CPU,0,{i}" + ",0" * 120 for i in range(layout["LANES"])]
    reject(lambda: check([*prefix, *rows, counter]), "Warp binary64 output mismatch")
    print("Rejected invalid binary64 bindings, encodings, counters and adapters")


def scalar_checks(path):
    """Refuse device relabelling, partial derivatives and spoofed zero totals."""
    scalars = audit["SCALARS"]
    rows = scalars["reference"]()
    totals = [f"PARALLIX_SCALAR_ADJOINT,host,CPU,0,735219,4097,{row['symbol'][5:]},0,0,0,0"
              for row in scalars["manifest"]()]
    done = "Scalar adjoint checks passed"

    def verify(lines, required=(("CPU", 0),)):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        scalars["verify"](path, required)

    full = [*rows, *totals, done]
    verify(full)
    markers = scalars["generic_selection"]()

    def pinned(lines):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        scalars["verify_generic"](path, (("CPU", 0),))

    pinned([*markers, *full])
    reject(lambda: verify([*markers, *full]), "Cannot count generic Tape")
    for altered in ([], markers[1:], markers[::-1], [*markers, markers[-1]],
                    [markers[0].replace(",12,", ",2,"), *markers[1:]],
                    [*markers[:-1], markers[-1][:-1] + "0"]):
        reject(lambda: pinned([*altered, *full]), "generic Tape selections")
    reject(lambda: pinned([*markers, *full, markers[0]]), "generic Tape selections")
    reject(lambda: pinned([*markers, *full[:-1]]), "Incomplete scalar evidence")
    reject(lambda: verify(full, (("CPU", 0), ("CPU JIT", 0))), "Incomplete scalar evidence")
    for index in (0, 1, 2, 3, 151):
        words = rows[-1].split(",")
        words[2 + index] = str(int(words[2 + index]) ^ 1)
        reject(lambda: verify([*rows[:-1], ",".join(words), *totals, done]), "Warp scalar mismatch")
    for lines, reason in [
        ([rows[1]], "Warp scalar mismatch"),
        ([*rows[:-1], totals[0]], "Invalid scalar summary"),
        ([*rows, totals[1]], "Invalid scalar summary"),
        ([*rows, totals[0].replace("host", "portable")], "Invalid scalar summary"),
        ([*rows, totals[0].replace("CPU", "Metal")], "Invalid scalar device"),
        ([*rows, totals[0].replace("735219", "123")], "Invalid scalar summary"),
        ([*rows, totals[0][:-1] + "1"], "Invalid scalar summary"),
        ([*rows, *totals[:-1], done], "Invalid scalar completion"),
        ([*full[:-1], *full], "Unexpected scalar device"),
        (full[:-1], "Incomplete scalar evidence"),
        ([*full, "Scalar mismatch"], "Failed scalar run"),
    ]:
        reject(lambda: verify(lines), reason)

    compare = runpy.run_path(str(Path(__file__).with_name("scalar-compare.py")))
    oracle = compare["reference"]("fixed")

    def portable(lines):
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return compare["check"](path, "portable", "fixed", oracle)

    warp = [line.replace(",host,", ",portable,") for line in totals]
    cross = [line.replace("SCALAR_ADJOINT", "SCALAR_CPU") for line in warp]
    total = "PARALLIX_SCALAR_TOTAL,735219,4097,1,0,0"
    group = [*rows, *warp, *cross]
    changed = rows[-1].split(",")
    changed[2] = str(int(changed[2]) ^ 1)
    assert list(portable([*group, total, done])) == [("CPU", 0)]
    for lines, reason in [
        ([*rows[:-1], ",".join(changed), *warp, *cross], "Warp counts disagree"),
        ([*group[:-1], cross[-1][:-1] + "1"], "CPU counts disagree"),
        ([*group, total[:-1] + "1"], "Incorrect scalar totals"),
        ([*group, warp[0]], "Duplicate or unexpected scalar adapter"),
        ([*group, total], "Inconsistent scalar completion marker"),
        ([*group, total, done, total], "Trailing scalar data"),
        ([*group, total, done, "Scalar mismatch"], "Inconsistent scalar completion marker"),
        ([*group, warp[0].replace("CPU,0", "CPU JIT,1")], "Duplicate or unexpected scalar adapter"),
    ]:
        reject(lambda: portable(lines), reason)
    print("Rejected changed scalar values, derivatives, totals and incorrect host evidence")


def filtered_checks():
    """A signature can have different selection and math modes in either direction."""
    missing = audit["missing_filtered_sample"]
    base = "sampled linear.vec5 0"
    direct = "sampled aggregate.explicit.add.53.qq 0"
    host = "sampled scalar-adjoint.host 0"
    mixed = {"warp_differentiable": "True", "forward": base, "gradient": host + " | " + direct}
    if (missing(mixed, omit_host=True) or missing(mixed, omit_explicit=True)
            or not missing(mixed, omit_host=True, omit_explicit=True)):
        raise AssertionError("Did not retain independent alternatives in both directions")
    mixed["gradient"] += " | " + base
    if missing(mixed, omit_host=True, omit_explicit=True):
        raise AssertionError("Lost an ordinary gradient after two restricted alternatives")
    mixed.update(forward="sampled generic-tape.host 0", gradient="unverified", warp_differentiable="False")
    if not missing(mixed, omit_host=True) or not missing(mixed, omit_explicit=True) or missing(mixed):
        raise AssertionError("Explicit host-only sample counted incorrectly")
    mixed["forward"] = "sampled near.3 (explicit Warp overload, 67 comparisons, full stdout)"
    if missing(mixed, omit_host=True) or not missing(mixed, omit_explicit=True):
        raise AssertionError("Explicit diagnostic treated as ordinary selection")


def check(log, inventory):
    """Isolate the CPU stream and test malformed partial evidence without altering user files."""
    with inventory.open(encoding="utf-8") as source:
        kernel = [r for r in csv.DictReader(source) if r["scope"] == "kernel"]
        rows = [("kernel", r["symbol"], int(r["ordinal"]), r["signature"], r["inputs"]) for r in kernel]
        extra = sum(r["gradient"].startswith("sampled atomic-adjoint.") for r in kernel)
        scalar_count = sum("sampled scalar-adjoint.host" in r["forward"] for r in kernel)
        if scalar_count not in (0, 38) or sum("sampled scalar-adjoint.host" in r["gradient"]
                                              for r in kernel) != scalar_count:
            raise AssertionError("Partial scalar adjoint manifest")
        host = bool(scalar_count)
        pinned = sum("sampled generic-tape.host" in r["forward"] for r in kernel)
        if pinned not in (0, 38) or sum("sampled generic-tape.host" in r["gradient"]
                                       for r in kernel) != pinned:
            raise AssertionError("Partial generic Tape evidence")
        doubles = sum("sampled double-math.host" in r["forward"] for r in kernel)
        if doubles not in (0, 20) or sum("sampled double-math.host" in r["gradient"]
                                         for r in kernel) != doubles:
            raise AssertionError("Partial binary64 math evidence")
        factor_rows = [r for r in kernel if "sampled factor." in r["forward"]]
        factors = {(r["symbol"], int(r["ordinal"])) for r in factor_rows}
        if factors and (factors != {("warp." + name, i) for name, i, *_ in audit["FACTOR"]["cases"]()}
                        or any("sampled factor." not in r["gradient"] for r in factor_rows)
                        or sum("explicit Warp overload" in r["forward"] for r in factor_rows) != 4
                        or sum("output parameters" in r["gradient"] for r in factor_rows) != 4):
            raise AssertionError("Incomplete factor samples")
        rotations = set()
        for mode in ("host", "portable"):
            label = f"sampled quaternion-angle.{mode}"
            observed = [r for r in kernel if label in r["forward"]]
            keys = {(r["symbol"], int(r["ordinal"])) for r in observed}
            if keys and (keys != {("warp." + name, i) for name, i, bits, _ in audit["QUATERNION"]["cases"]()
                                 if mode == "host" or bits != 64}
                         or any(label not in r["gradient"] for r in observed)
                         or sum("explicit Warp overload" in r["forward"] for r in observed) != 4):
                raise AssertionError("Incomplete quaternion samples")
            rotations.update(keys)
            layout = audit["ROTATION"]
            label = f"sampled rotation.{mode}"
            observed = [r for r in kernel if label in r["forward"]]
            keys = {(r["symbol"], int(r["ordinal"])) for r in observed}
            if keys and (keys != {("warp." + name, 0) for name, *_ in layout["cases"]()
                                 if mode == "host" or name not in layout["CPU_ONLY"]}
                         or any(label not in r["gradient"] for r in observed)):
                raise AssertionError("Incomplete rotation evidence")
            rotations.update(keys)
        textures = [r for r in kernel if "sampled texture-adjoint." in r["forward"]]
        if textures and ({(r["symbol"], int(r["ordinal"])) for r in textures}
                         != {("warp.texture_sample", 1), ("warp.texture_sample", 3)}
                         or any(r["gradient"].count("sampled texture-adjoint.") != 2 for r in textures)):
            raise AssertionError("Incomplete texture adjoints")
        samples = [r for r in kernel if "sampled volume-sampling." in r["forward"]]
        if samples and ({(r["symbol"], int(r["ordinal"])) for r in samples}
                        != {("warp." + name, 0) for name, _ in audit["SAMPLING"]["cases"]()}
                        or any("sampled volume-sampling." not in r["gradient"] for r in samples)
                        or sum("512 accumulated voxel adjoints" in r["gradient"] for r in samples) != 2):
            raise AssertionError("Incomplete volume sampling observations")
        affine = [r for r in kernel if "sampled volume-affine." in r["forward"]]
        if affine and ({(r["symbol"], int(r["ordinal"])) for r in affine}
                       != {("warp." + name, i) for name, i in audit["AFFINE"]["cases"]()}
                       or any("sampled volume-affine." not in r["gradient"] for r in affine)):
            raise AssertionError("Incomplete affine observations")
        aggregates = [r for r in kernel if "sampled aggregate." in r["forward"]]
        if aggregates:
            actual = {(r["symbol"], int(r["ordinal"])): r for r in aggregates}
            expected = {("warp." + n, i) for n, i, _, _, _ in audit["AGGREGATE"]["cases"]()}
            if (set(actual) != expected or len(actual) != 101
                    or sum("sampled aggregate." in r["gradient"] for r in aggregates) != 98
                    or sum("sampled aggregate.explicit." in r["forward"] for r in aggregates) != 49):
                raise AssertionError("Partial or mislabeled aggregate evidence")
        generic = sum(r["forward"].startswith("sampled generic.") for r in kernel)
        if (generic not in (0, 43) or sum(r["forward"].startswith("sampled generic.explicit.")
                                          for r in kernel) != (23 if generic else 0)):
            raise AssertionError("Partial or mislabeled generic evidence")
        rigid = re.compile(r"sampled rigid(?:16|32|64)\.")
        rigid_count = sum(bool(rigid.search(r["forward"])) for r in kernel)
        rigid_gradients = sum(bool(rigid.search(r["gradient"])) for r in kernel)
        if (rigid_count, rigid_gradients) not in ((0, 0), (127, 118)):
            raise AssertionError("Partial typed rigid manifest")
        typed = bool(rigid_count)
        tiled_queries = [r for r in kernel if r["forward"].startswith("sampled tiled.visits ")]
        if len(tiled_queries) != 12:
            raise AssertionError("Incomplete cooperative query trace")
        products = [r for r in kernel if "sampled gemm." in r["forward"]]
        complex_errors = [r for r in kernel if "sampled gemm.reject" in r["errors"]]
        if products or complex_errors:
            if {r["ordinal"] for r in products if "sampled gemm." in r["gradient"]} != {"0", "1"}:
                raise AssertionError("Unexpected real matrix products")
            if {r["ordinal"] for r in complex_errors} != {"2", "3"} or any(
                    r["forward"] != "unverified" or r["gradient"] != "unverified" for r in complex_errors):
                raise AssertionError("Complex rejection counted as numerical evidence")
        presence = [r for r in kernel if "sampled presence." in r["forward"]]
        if presence:
            observed = {(r["symbol"], r["ordinal"], "sampled presence." in r["gradient"]) for r in presence}
            if len(presence) != 2 or observed != {("warp.unot", "9", False), ("warp.where", "9", True)}:
                raise AssertionError("Unexpected array condition samples")
        additions = [r for r in kernel if "sampled tile-atomic." in r["forward"]]
        if additions:
            gradients = {(r["symbol"], r["ordinal"]) for r in additions if "sampled tile-atomic." in r["gradient"]}
            if len(additions) != 3 or gradients != {("warp.tile_atomic_add", "0"), ("warp.tile_atomic_add", "1"),
                                                    ("warp.tile_atomic_add_indexed", "0")}:
                raise AssertionError("Unexpected tile atomic samples")
        extracts = [r for r in kernel if "sampled elements." in r["forward"]]
        if extracts:
            gradients = {(r["symbol"], r["ordinal"]) for r in extracts if "sampled elements." in r["gradient"]}
            if len(extracts) != 2 or gradients != {("warp.tile_extract", "4"), ("warp.tile_extract", "5")}:
                raise AssertionError("Unexpected element extraction samples")
        spectra = [r for r in kernel if "sampled spectrum." in r["forward"]]
        if spectra:
            gradients = {r["symbol"] for r in spectra if "sampled spectrum." in r["gradient"]}
            if len(spectra) != 2 or gradients != {"warp.tile_fft", "warp.tile_ifft"}:
                raise AssertionError("Unexpected spectrum samples")
        pivots = [r for r in kernel if "sampled pivot." in r["forward"]]
        if pivots:
            gradients = {r["symbol"] for r in pivots if "sampled pivot." in r["gradient"]}
            if len(pivots) != 2 or gradients != {"warp.tile_lu", "warp.tile_ldlt"}:
                raise AssertionError("Unexpected pivot samples")
            if any("singular," in r["gradient"] or "-singular " in r["gradient"] for r in pivots):
                raise AssertionError("Singular gradient reported")
        triangular = [r for r in kernel if "sampled triangular." in r["forward"]]
        if triangular:
            gradients = {r["symbol"] for r in triangular if "sampled triangular." in r["gradient"]}
            if len(triangular) != 8 or gradients != {"warp.tile_cholesky", "warp.tile_lower_solve"}:
                raise AssertionError("Unexpected triangular samples")
        states = [r for r in kernel if "sampled tile-state." in r["forward"]]
        if states and (len(states) != 9 or sum("sampled tile-state.random" in r["forward"] for r in states) != 4):
            raise AssertionError("Partial tile state manifest")
        contacts = [r for r in kernel if "sampled contact." in r["forward"]]
        if contacts and (len(contacts) != 3 or sum("sampled contact.edges" in r["gradient"] for r in contacts) != 1):
            raise AssertionError("Partial contact manifest")
        cursor_count = sum(r["forward"].startswith("sampled cursor.") for r in kernel)
        if cursor_count not in (0, 5):
            raise AssertionError("Partial cursor manifest")
        point_count = sum(r["gradient"].startswith("sampled mesh-point.") for r in kernel)
        if point_count not in (0, 12) or sum("sampled mesh-point." in r["forward"] for r in kernel) != point_count:
            raise AssertionError("Partial mesh point manifest")
        grid_count = sum(r["forward"].startswith("sampled grid-precision.") for r in kernel)
        if grid_count not in (0, 10):
            raise AssertionError("Partial hash grid manifest")
        tile_count = sum("sampled tile-adjoint." in r["forward"] for r in kernel)
        tile_gradients = sum("sampled tile-adjoint." in r["gradient"] for r in kernel)
        if (tile_count, tile_gradients) not in ((0, 0), (68, 45)):
            raise AssertionError("Partial tile adjoint manifest")
        tile = bool(tile_count)
        launch_count = sum(r["forward"].startswith("sampled launch.") for r in kernel)
        widths = [r for r in kernel if r["symbol"] == "warp.block_dim"]
        if launch_count not in (0, 9) or len(widths) != 1:
            raise AssertionError("Partial launch evidence")
        width = widths[0]["forward"]
        if (launch_count and not width.startswith("sampled launch.block_dim 14 ")) or (
                not launch_count and width != "unverified"):
            raise AssertionError("Incorrect block width credit")
        printed = [r for r in kernel if "sampled print.tape " in r["forward"]]
        reverse = [r for r in kernel if r["gradient"].startswith("sampled print.tape ")]
        if printed != reverse or (printed and [(r["symbol"], r["ordinal"]) for r in printed] != [("warp.print", "0")]):
            raise AssertionError("Incorrect tape print evidence")
        near_count = sum("sampled near." in r["forward"] for r in kernel)
        if near_count not in (0, 35) or sum(r["boundaries"].startswith("sampled near.") for r in kernel) != near_count:
            raise AssertionError("Partial typed diagnostic manifest")
        rejected = [r for r in kernel if r["errors"].startswith("sampled atomic-rejection.")]
        if rejected and (len(rejected) != 100 or any(r["gradient"] != "unverified" for r in rejected)
                         or sum("atomic-rejection.rank" in r["errors"] and r["forward"] == "unverified"
                                for r in rejected) != 36):
            raise AssertionError("Incorrect atomic rejection manifest")
        field_count = sum("sampled field." in r["forward"] for r in kernel)
        field_gradients = sum("sampled field." in r["gradient"] for r in kernel)
        if (field_count, field_gradients) not in ((0, 0), (27, 11)):
            raise AssertionError("Partial field manifest")
        dispatch_count = sum(r["forward"].startswith("sampled atomic-dispatch.") for r in kernel)
        dispatch_grads = sum(r["gradient"].startswith("sampled atomic-dispatch.") for r in kernel)
        if (dispatch_count, dispatch_grads) not in ((0, 0), (144, 58)):
            raise AssertionError("Partial explicit atomic manifest")
        search_count = sum(r["forward"].startswith("sampled search.") for r in kernel)
        if search_count not in (0, 27):
            raise AssertionError("Partial search manifest")
        pinned_search = [r for r in kernel if r["forward"].startswith("sampled search-generic.")]
        if pinned_search:
            keys_found = {(r["symbol"], r["ordinal"]) for r in pinned_search}
            if (len(pinned_search) != 2 or keys_found != {("warp.lower_bound", "12"), ("warp.lower_bound", "25")}
                    or not all("explicit Warp overload" in r["forward"] for r in pinned_search)):
                raise AssertionError("Invalid explicit generic searches")
            search_count += len(pinned_search)
        views = sum(r["gradient"].startswith("sampled atomic-view.") for r in kernel)
        if views not in (0, 58) or sum("sampled atomic-view." in r["forward"] for r in kernel) != views:
            raise AssertionError("Partial explicit view adjoint manifest")
        has_rays = sum("sampled ray." in r["forward"] for r in kernel)
        if has_rays not in (0, 9) or sum("sampled ray." in r["gradient"] for r in kernel) != (4 if has_rays else 0):
            raise AssertionError("Partial ray manifest")
        if extra not in (0, 44):
            raise AssertionError("Partial atomic adjoint manifest")
    if not audit["streams"](log)[1]:
        raise ValueError("Supply a successful PARALLIX_BITS=1 trace")
    full = log.read_text(encoding="utf-8")
    cpu = full[full.index("PARALLIX_DEVICE,CPU,0"):]
    cpu = cpu.split("\nPARALLIX_DEVICE,", 1)[0].split("\nParallix checks passed", 1)[0]
    cpu = cpu.rstrip() + "\nParallix checks passed\n"
    sample = audit["samples"]
    with TemporaryDirectory() as directory:
        original = Path(directory) / "original.log"
        copy = Path(directory) / "copy.log"
        original.write_text(cpu, encoding="utf-8")
        copy.write_text(cpu, encoding="utf-8")

        # The portable reference must catch a shared error even when no direct
        # Warp column is available for this particular word.
        words = audit["streams"](original)[0][0][2]
        audit["check_cpu"](words)
        # Restore the old one-ULP distance error and the flipped on-face
        # zero sign independently. Reject both without using the CPU baseline.
        for label, index, bits in (("spatial", 111, 0), ("spatial", 120, 0x40a00000), ("views", 8, 0x80000000)):
            changed = words.copy()
            positions = [i for i, (name, _) in enumerate(words) if name == label]
            changed[positions[index]] = (label, bits)
            reject(lambda: audit["verify_reference"](changed), f"Warp reference mismatch at {label}")
        for label, index in (("erf", 0), ("erf", 5), ("erfc", 5), ("erfinv", 0), ("erfcinv", 1),
                             ("atan2.axes", 63), ("asin.sweep", 0), ("tanh.sweep", 3),
                             ("volume_sample_grad_index", 119), ("volume-store", 68)):
            changed = words.copy()
            position = [i for i, (name, _) in enumerate(words) if name == label][index]
            changed[position] = (label, words[position][1] ^ 1)
            reject(lambda: audit["verify_reference"](changed), f"Warp reference mismatch at {label}")
        changed = words.copy()
        changed[-1] = (words[-1][0], words[-1][1] ^ 1)
        reject(lambda: audit["check_cpu"](changed), "CPU mismatch")
        reject(lambda: audit["check_cpu"](words[:-1]), "Incomplete CPU log")
        changed[0] = ("wrong-label", words[0][1])
        reject(lambda: audit["check_cpu"](changed), "CPU trace order")
        reject(lambda: audit["export_cpu"]([original, original], copy), "two distinct successful logs")
        baseline = Path(directory) / "portable.txt"
        baseline.write_text("Parallix CPU v1 Warp 1.20.1 937619\nx 0000000z\n", encoding="ascii")
        reject(lambda: audit["check_cpu"](words, baseline), "Invalid CPU reference row")
        worklist = Path(directory) / "missing.csv"
        filtered_checks()
        totals = audit["coverage_report"](inventory, Path(directory) / "groups.csv", worklist)
        with worklist.open(encoding="utf-8") as source:
            missing = list(csv.DictReader(source))
        keys = {(r["symbol"], r["ordinal"]) for r in missing}
        counts = Counter(r["missing"] for r in missing)
        expected_counts = {"forward": 320 if has_rays else 325, "both": (456 if has_rays else 458) - 21 * host,
                           "gradient": (212 if has_rays else 214) - extra - 15 * host - views}
        # One complete NanoVDB leaf covers 22 calls. Eleven still
        # require an independent adjoint, including the gradient outputs.
        expected_counts["forward"] -= 11 + launch_count + generic
        expected_counts["both"] -= 11
        expected_counts["gradient"] += 11 - len(printed)
        expected_counts["both"] -= pinned + doubles + len(rotations) + len(factors)
        if near_count:
            expected_counts["forward"] -= 33
        if field_count:
            expected_counts["forward"] -= 16
            expected_counts["both"] -= 3
            expected_counts["gradient"] -= 8
        if dispatch_count:
            expected_counts["forward"] -= 80
            expected_counts["both"] -= 64
            expected_counts["gradient"] += 6
        if triangular:
            # Only the returning Cholesky and lower solve have Warp adjoints.
            expected_counts["forward"] -= 6
            expected_counts["both"] -= 2
        if presence:
            expected_counts["forward"] -= 1
            expected_counts["both"] -= 1
        expected_counts["both"] -= len(pivots) + len(spectra) + len(extracts) + len(additions)
        expected_counts["forward"] -= len(tiled_queries) + len(states)
        if contacts:
            expected_counts["both"] -= 1
            expected_counts["forward"] -= 1
        if point_count:
            expected_counts["both"] -= 10
            expected_counts["gradient"] -= 2
        expected_counts["forward"] -= search_count + grid_count + cursor_count
        if tile:
            expected_counts["forward"] -= 23
            expected_counts["both"] -= 39
            expected_counts["gradient"] -= 6
        if typed:
            expected_counts["forward"] -= 9
            expected_counts["both"] -= 88
        expected_counts["gradient"] -= len(samples) + len(textures)
        if affine:
            expected_counts["both"] -= 4
            expected_counts["gradient"] -= 4
        if aggregates:
            # Seventeen forwards already appeared in the base samples.
            # The empty quaternion constructor still has no data operand.
            expected_counts["both"] -= 82
            expected_counts["forward"] -= 2
            expected_counts["gradient"] -= 16
        if len(keys) != len(missing) or counts != expected_counts:
            raise AssertionError("Incorrect missing sample list")
        if any(r["symbol"] == "warp.select" or (r["missing"] != "forward" and
               r["warp_differentiable"] != "True") for r in missing):
            raise AssertionError("Removed or inapplicable item in missing sample list")
        if (totals["active"], totals["removed"], totals["marked_differentiable"]) != (2924, 10, 1847):
            raise AssertionError("Changed active Warp registration counts")
        remaining = (986 - len(printed) - len(presence) - len(additions) - len(extracts) - len(spectra) - len(pivots) - len(triangular) - len(states) - len(tiled_queries) - len(textures) - len(samples) - len(affine) - (100 if aggregates else 0) - extra - has_rays - 36 * host - 97 * typed - views - tile_count
                     - (2 if contacts else 0) - search_count - grid_count - cursor_count - point_count - field_count - launch_count - pinned - generic - doubles - len(rotations) - len(factors)
                     - (33 if near_count else 0) - (138 if dispatch_count else 0))
        if (totals["missing_both_samples"], totals["missing_either_sample"]) != (expected_counts["both"], remaining):
            raise AssertionError("Incorrect overlap of forward and gradient gaps")
        with (Path(directory) / "groups.csv").open(encoding="utf-8") as source:
            for row in csv.DictReader(source):
                expected = (int(row["no_forward_sample"]) + int(row["no_gradient_sample"])
                            - int(row["missing_both_samples"]))
                host_gap, explicit_gap, both_gap = (int(row["missing_without_" + suffix])
                                                     for suffix in ("host", "explicit", "both"))
                if not (expected <= min(host_gap, explicit_gap)
                        and max(host_gap, explicit_gap) <= both_gap <= int(row["active"])):
                    raise AssertionError("Inconsistent restricted sample coverage")
                if expected != int(row["missing_either_sample"]) or expected > int(row["active"]):
                    raise AssertionError(f"Incorrect registration gap count for {row}")

        producers = audit["producers"]
        producers(original)
        copy.write_text(cpu.replace(",atomic_cas,", ","), encoding="utf-8")
        reject(lambda: producers(copy), "producer operator difference")
        copy.write_text(cpu.replace("PARALLIX_PRODUCER,Precision,0,", "PARALLIX_PRODUCER,Precision,1,"),
                        encoding="utf-8")
        reject(lambda: producers(copy), "Invalid producer range")
        copy.write_text(cpu, encoding="utf-8")

        # Repeating a CPU observation cannot establish cross-device agreement.
        entries = sample([original, copy], rows)
        if len(entries) != 2175 or sum(r[2] != "unverified" for r in entries.values()) != 1175:
            raise AssertionError("Unexpected sample or gradient coverage")
        volumes = [r for k, r in entries.items() if k[1].startswith("warp.volume_")]
        if len(volumes) != 22 or any(r[2] != "unverified" for r in volumes):
            raise AssertionError("Volume probes are forward observations only")
        integer = [r for r in entries.values() if "sampled intgrad." in r[2]]
        if len(integer) != 512 or any("independent seed" not in r[2] for r in integer):
            raise AssertionError("Incomplete integer input gradients")
        if any(r[3] != "unverified" for r in entries.values()):
            raise AssertionError("Duplicate CPU log credited as another backend")

        changed = [(*r[:4], "unexpected") if r[1] == "warp.cast" else r for r in rows]
        reject(lambda: sample([original], changed), "changed Warp signature")
        missing = [r for r in rows if r[1] != "warp.array"]
        reject(lambda: sample([original], missing), "changed Warp signature")

        changed = [(*r[:4], "unexpected") if r[1] == "warp.spatial_vector" else r for r in rows]
        reject(lambda: sample([original], changed), "changed Warp signature")

        # Compare the bad observation both with a good device and in isolation
        # against a reference. A shared bug in all devices must still fail.
        for label in (*audit["FACTORS"], "dense", "fixed.array", "tile.view", "texture.channel", "texture.gradient",
                      "diagnostic.bytes", "scalar.extrema", "linear.vec3", "linear.mat23", "linear.mat44",
                      "rigid.quaternion", "rigid.rotation", "rigid.transform", *audit["INTEGER_SHAPES"],
                      *audit["ATOMIC_SHAPES"], *audit["INTEGER_VECTOR_SHAPES"],
                      "intgrad.int8.1", "intgrad.uint32.2", "intgrad.int64.3", "intgrad.uint64.4",
                      *audit["FABRIC_SHAPES"], *audit["FLOAT16_SHAPES"], *audit["FLOAT_VECTOR_SHAPES"],
                      *audit["FLOAT32_SHAPES"], "halfmat.2.neg.m", "halfmat.6.mul.mm",
                      "doublemat.4.inverse.m", "doublemat.6.mul.mm", "doublemat.3.ddot.mm",
                      "vectorgrad.float64.6.normalize.v", "spatial.float64.spatial_adjoint.mm",
                      "floatmat.6.mul.mm", "vectorgrad.float16.3.normalize.v", "vectorgrad.float32.6.outer.vv",
                      "spatial.float16.spatial_adjoint.mm", "spatial.float32.transform_wrench.tx",
                      "aabb", "mesh-sphere", "tiled.visits", "triangle-contact", "signed-distance", "random.stream", "random.field"):
            pattern = rf"^PARALLIX_WORD,{re.escape(label)},\d+"
            altered = re.sub(pattern, f"PARALLIX_WORD,{label},2139095040", cpu, count=1, flags=re.M)
            copy.write_text(altered, encoding="utf-8")
            reject(lambda: sample([original, copy], rows), "Nonidentical trace")
            reject(lambda: sample([copy], rows), "Warp reference mismatch")

        # Empty-tree slots alternate with Warp groups. Check the final
        # device word independently so no zero padding is counted as a hit.
        empty = list(re.finditer(r"^PARALLIX_WORD,tiled\.visits,0$", cpu, re.M))[-1]
        copy.write_text(cpu[:empty.end()-1] + "1" + cpu[empty.end():], encoding="utf-8")
        reject(lambda: sample([copy], rows), "Unexpected empty-tree hits")
        label = "intgrad.uint64.4"
        _, width, _ = audit["INTEGER_ADJOINT_SHAPES"][label]
        pattern = rf"^PARALLIX_WORD,{re.escape(label)},(\d+)$"
        matches = list(re.finditer(pattern, cpu, flags=re.M))
        first_gradient = matches[37 * width]
        changed = str(int(first_gradient[1]) ^ 1)
        copy.write_text(cpu[:first_gradient.start(1)] + changed + cpu[first_gradient.end(1):], encoding="utf-8")
        reject(lambda: sample([copy], rows), "Warp reference mismatch")
        reject(lambda: sample([original, copy], rows, [copy]), "one atomic adjoint log")
        reject(lambda: sample([original, copy], rows, ray_logs=[copy]), "one ray log")
        reject(lambda: sample([original, copy], rows, view_logs=[copy]), "one atomic view log")
        reject(lambda: sample([original, copy], rows, tile_logs=[copy]), "one tile adjoint log")
        reject(lambda: sample([original, copy], rows, generic_search_logs=[copy]), "one generic search log")
        reject(lambda: sample([original, copy], rows, search_logs=[copy]), "one typed search log")
        reject(lambda: sample([original, copy], rows, dispatch_logs=[copy]), "one atomic dispatch log")
        dispatch_checks(copy)
        reject(lambda: sample([original, copy], rows, field_logs=[copy]), "one field log")
        field_checks(copy)
        reject(lambda: sample([original, copy], rows, near_logs=[copy]), "one near log")
        near_checks(copy)
        reject(lambda: sample([original, copy], rows, launch_logs=[copy]), "one launch log")
        launch_checks(copy)
        reject(lambda: sample([original, copy], rows, print_logs=[copy]), "one print log")
        print_checks(copy)
        reject(lambda: sample([original, copy], rows, generic_logs=[copy]), "one generic log")
        generic_checks(copy)
        quaternion_checks(copy)
        rotation_checks(copy)
        factor_checks(copy)
        texture_checks(copy)
        sampling_checks(copy)
        affine_checks(copy)
        aggregate_checks(copy)
        rejection_checks(Path(directory), rows)
        reject(lambda: sample([original, copy], rows, grid_logs=[copy]), "one grid log")
        grid_checks(copy)
        reject(lambda: sample([original, copy], rows, point_logs=[copy]), "one point log")
        point_checks(copy)
        reject(lambda: sample([original, copy], rows, cursor_logs=[copy]), "one cursor log")
        cursor_checks(copy)
        reject(lambda: sample([original, copy], rows, contact_logs=[copy]), "one contact log")
        contact_checks(copy)
        reject(lambda: sample([original, copy], rows, state_logs=[copy]), "one tile-state log")
        state_checks(copy)
        reject(lambda: sample([original, copy], rows, triangular_logs=[copy]), "one triangular log")
        triangular_checks(copy)
        reject(lambda: sample([original, copy], rows, pivot_logs=[copy]), "one pivot log")
        pivot_checks(copy)
        reject(lambda: sample([original, copy], rows, spectrum_logs=[copy]), "one spectrum log")
        spectrum_checks(copy)
        reject(lambda: sample([original, copy], rows, elements_logs=[copy]), "one elements log")
        elements_checks(copy)
        reject(lambda: sample([original, copy], rows, tile_atomic_logs=[copy]), "one tile-atomic log")
        tile_atomic_checks(copy)
        reject(lambda: sample([original, copy], rows, presence_logs=[copy]), "one presence log")
        presence_checks(copy)
        reject(lambda: sample([original, copy], rows, gemm_logs=[copy]), "one gemm log")
        gemm_checks(copy)
        search_checks(copy)
        tile_checks(copy)
        view_checks(copy)
        atomic_checks(copy)
        reject(lambda: sample([original, copy], rows, rigid_logs=[copy]), "one rigid log")
        rigid_checks(copy)
        ray_checks(copy)
        double_checks(copy)
        scalar_checks(copy)

        # A numerical tolerance would miss both of these raw-word errors.
        for label, before, after in [("scalar.extrema", 2147483648, 0), ("linear.vec3", 0, 2147483648),
                                     ("transform_from_matrix", 1061997773, 1061997772),
                                     ("transform_decompose", 1077936128, 1077936129),
                                     ("quat_from_matrix", 1061997773, 1061997772),
                                     ("texture.gradient", 0, 1), ("rigid.rotation", 0, 2147483648),
                                     ("integer.int8", 0, 1), ("integer.uint64", 0, 2147483648),
                                     ("atomic.float", 2147483648, 0),
                                     ("atomic.float", 2143363909, 2143363908),
                                     ("floatvec.float16.3", 32768, 0), ("floatvec.float32.6", 2147483648, 0),
                                     ("random.field", 2147483648, 0), ("random.stream", 559532304, 559532305),
                                     ("scalar.float32", 4290917462, 2143363909),
                                     ("scalar64.div", 1, 0), ("scalar64.smoothstep", 0, 1),
                                     ("scalar16.float16", 32768, 0), ("scalar16.bfloat16", 0, 1),
                                     ("vec4.int64", 0, 1), ("vec2.uint64", 0, 2147483648)]:
            pattern = rf"^PARALLIX_WORD,{re.escape(label)},{before}$"
            altered, count = re.subn(pattern, f"PARALLIX_WORD,{label},{after}", cpu,
                                     count=1, flags=re.M)
            if count != 1:
                raise AssertionError(f"Missing zero sample for {label}")
            copy.write_text(altered, encoding="utf-8")
            reject(lambda: sample([copy], rows), "Warp reference mismatch")

        # The last component of the 4x4 inverse VJP is outside the forward
        # block. A correct trace with only that derivative corrupted must fail.
        last = list(re.finditer(r"^PARALLIX_WORD,linear\.mat44,\d+", cpu, re.M))[-1]
        copy.write_text(cpu[:last.start()] + "PARALLIX_WORD,linear.mat44,2139095040" +
                        cpu[last.end():], encoding="utf-8")
        reject(lambda: sample([copy], rows), "Warp reference mismatch")

        # Corrupt just one input gradient of the largest half contraction.
        last = list(re.finditer(r"^PARALLIX_WORD,halfmat\.6\.mul\.mm,\d+", cpu, re.M))[-1]
        copy.write_text(cpu[:last.start()] + "PARALLIX_WORD,halfmat.6.mul.mm,65536" +
                        cpu[last.end():], encoding="utf-8")
        reject(lambda: sample([copy], rows), "Warp reference mismatch")

        short = re.sub(r"^PARALLIX_WORD,fixed\.array,\d+\n", "", cpu, count=1, flags=re.M)
        copy.write_text(short, encoding="utf-8")
        reject(lambda: sample([copy], rows), "observations")
        copy.write_text(cpu.replace("fixed.array", "unknown", 1), encoding="utf-8")
        reject(lambda: sample([copy], rows), "Probe label counts")
        copy.write_text(cpu.replace("Parallix checks passed", "Parallix bit comparison failed"),
                        encoding="utf-8")
        reject(lambda: sample([copy], rows), "failed run")
        # A truncated, mixed-seed or incomplete workload must never pass
        # the stress gate merely because its reported mismatch count is zero.
        pressure = audit["stress_samples"]
        summary = ("PARALLIX_WARP_STRESS,CPU,0,12001,4097,2962131,0,grid\n"
                   "PARALLIX_WARP_STRESS,Metal,0,12001,4097,2962131,0,grid\n"
                   "Warp stress mismatched words 0\n")
        copy.write_text(summary, encoding="utf-8")
        if len(pressure([copy])) != 2:
            raise AssertionError("Missing stress adapter")
        # A complete zero-mismatch file from a different batch cannot
        # substitute for the one requested by the smoke runner.
        for case in [(12002, 4097, "grid"), (12001, 4096, "grid"), (12001, 4097, "uniform")]:
            reject(lambda: pressure([copy], case), "Different stress workloads")
        # A compiler diagnostic can land between two writes in one record.
        # Keep it available for inspection without damaging the bit stream.
        smoke = runpy.run_path(str(Path(__file__).with_name("smoke.py")))
        invoke = smoke["invoke"]
        identity = smoke["fixture_identity"]
        copy.write_text("PARALLIX_FIXTURE,42," + "a" * 64 + "\n", encoding="ascii")
        if identity(copy, (42, "a" * 64)) != (42, "a" * 64):
            raise AssertionError("Wrong stress fixture checksum")
        reject(lambda: identity(copy, (42, "b" * 64)), "reference bytes differ")
        reject(lambda: identity(copy, (41, "a" * 64)), "reference bytes differ")
        copy.write_text(copy.read_text(encoding="ascii") * 2, encoding="ascii")
        reject(lambda: identity(copy), "malformed fixture identity")
        program = (f"import os; os.write(1, {summary[:4].encode()!r}); "
                   f"os.write(2, b'warning'); os.write(1, {summary[4:].encode()!r})")
        invoke([sys.executable, "-I", "-c", program], copy, os.environ)
        if copy.read_text(encoding="utf-8") != summary or copy.with_suffix(".stderr").read_bytes() != b"warning":
            raise AssertionError("Diagnostic output interrupted a numeric record")
        for bad, text in [(summary.split("Warp stress")[0], "Unfinished Warp stress"),
                          (summary.replace("2962131,0", "2962131,1"), "mismatched Warp stress"),
                          (summary.replace("2962131,0", "2962130,0"), "mismatched Warp stress"),
                          (summary.replace("grid", "uniform", 1), "Different stress workloads"),
                          (summary.replace("12001", "12002", 1), "Different stress workloads")]:
            copy.write_text(bad, encoding="utf-8")
            reject(lambda: pressure([copy]), text)

        particles = summary.replace("4097,2962131,0,grid", "215215,1291290,0,particles")
        copy.write_text(particles, encoding="utf-8")
        if len(pressure([copy])) != 2:
            raise AssertionError("Missing particle device")
        for wrong, reason in [("215214,1291284", "Different stress workloads"),
                              ("215215,1291289", "mismatched Warp stress")]:
            copy.write_text(particles.replace("215215,1291290", wrong), encoding="utf-8")
            reject(lambda: pressure([copy]), reason)

        # Every intermediate, rather than only the final register, counts.
        for kind, lanes, width in (("combo", 1_000_000, 16), ("feedback", 1_000_000, 64),
                                   ("float16", 1_000_000, 78), ("atomic", 1_000_000, 64),
                                   ("integer", 1_000_000, 44), ("rigid", 65536, 373)):
            row = summary.replace("4097,2962131,0,grid", f"{lanes},{lanes * width},0,{kind}")
            copy.write_text(row, encoding="utf-8")
            if len(pressure([copy], (12001, lanes, kind))) != 2:
                raise AssertionError(f"Missing {kind} adapter")
            copy.write_text(row.replace(f",{lanes * width},", f",{lanes},"), encoding="utf-8")
            reject(lambda: pressure([copy]), "mismatched Warp stress")
            copy.write_text(row.replace(f",{lanes},", f",{lanes + 1},"), encoding="utf-8")
            reject(lambda: pressure([copy]), "Different stress workloads")

        # Tensor-only devices cannot satisfy general backend traces.
        # Independently require per-word evidence and a concrete runtime.
        reference = audit["tensor_reference"]()
        tensor = "PARALLIX_TENSOR_DEVICE,OpenVINO,0,CPU\n"
        tensor += "".join(f"PARALLIX_TENSOR_WORD,{v}\n" for v in reference)
        tensor += f"PARALLIX_TENSOR,OpenVINO,0,{len(reference)}\nParallix checks passed\n"
        parse = audit["tensor_streams"]
        copy.write_text(tensor, encoding="utf-8")
        if parse(copy) != {("OpenVINO", "0", "CPU")}:
            raise AssertionError("Incorrect OpenVINO device identity")
        copy.write_text(tensor.replace(",CPU", ",AUTO", 1), encoding="utf-8")
        reject(lambda: parse(copy), "Invalid OpenVINO target")
        copy.write_text(tensor.replace(f"_WORD,{reference[0]}", "_WORD,4294967295", 1), encoding="utf-8")
        reject(lambda: parse(copy), "Dense reference mismatch")
        copy.write_text(tensor.replace(f",0,{len(reference)}", ",0,1", 1), encoding="utf-8")
        reject(lambda: parse(copy), "Incomplete tensor trace")
        copy.write_text(tensor.split("PARALLIX_TENSOR,")[0], encoding="utf-8")
        reject(lambda: parse(copy), "Unfinished tensor trace")
        special_checks(copy)
    print("Evidence checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="A successful PARALLIX_BITS=1 log")
    parser.add_argument("inventory", type=Path, help="CSV exported by audit.py --inventory")
    args = parser.parse_args()
    check(args.log, args.inventory)
