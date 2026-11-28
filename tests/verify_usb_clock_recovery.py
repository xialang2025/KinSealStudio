"""Verify the descriptor clock using independent inputs and a recorded whole-file digest."""
# 20261128-43 add
import argparse
from datetime import datetime
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from verify_amz_usb_media_descriptor import ROOT, clock_seconds
from rebuild_usb_metadata_fields import (
    LENGTH_FILES, build_fields, earliest_native_seed_time, native_seed_word,
    render_descriptor, verified_clock_candidate,
)

REVISION = "e3b72657c8be107392cb1a5d090dc9071cbe4a87"
SAMPLES = ROOT / "docs/文件规则/样例"


def digest(data):
    """Identify an entire archive or descriptor."""
    return hashlib.sha256(data).hexdigest()


def verify_pair(earlier, current, expected):
    """Predict from an earlier archive and current companion inputs before reading the target member."""
    with ZipFile(io.BytesIO(earlier)) as previous, ZipFile(io.BytesIO(current)) as z:
        prior = previous.read("Usbload.bin")
        metadata = z.read("load.bin")
        names = {i.filename.lower(): i for i in z.infolist()}
        lengths = {n: names[n].file_size for n in LENGTH_FILES if n in names}
        stamp = earliest_native_seed_time(z.read("SysPara.dat"), names["load.bin"].date_time)
        seconds = clock_seconds(stamp)
        first = render_descriptor(metadata, lengths, seconds, prior=prior)
        try:
            candidate, selected = verified_clock_candidate(first, seconds, True, expected)
        except ValueError as error:
            if str(error) != "No complete descriptor candidate matches the recorded SHA-256":
                raise
            candidate, selected = None, None
        original = z.read("Usbload.bin")
    if digest(original) != expected or (candidate is not None and candidate != original):
        raise AssertionError("The original byte comparison does not confirm the result")
    delta = [i for i in range(len(original)) if first[i] != original[i]]
    return dict(previousArchive=digest(earlier), currentArchive=digest(current), expectedSHA256=expected,
                earliestSecond=seconds, selectedSecond=selected, earlierEstimateExact=(first == original),
                verifiedWholeFile=(candidate is not None), earlierEstimateDifferentOffsets=delta)


def frozen_cases():
    """Check every frozen native archive and resolve paired run hashes from native compilation logs."""
    history = json.loads((SAMPLES / "AMZ离线描述符固件读字段与同进程整件复验_20261128.json").read_bytes())
    labels = history["chronologicalPairs"]
    needed = {r[k] for r in labels for k in ("previousArchive", "currentArchive")}
    listing = subprocess.check_output(["git", "ls-tree", "-rz", REVISION], cwd=ROOT)
    blobs = {entry.split(b"\t", 1)[0].split()[2] for entry in listing.split(b"\0")
             if entry.lower().endswith(b"/load.kns")}
    native = {}
    archives = 0
    with subprocess.Popen(["git", "cat-file", "--batch"], cwd=ROOT, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as git:
        for blob in sorted(blobs):
            git.stdin.write(blob + b"\n")
            git.stdin.flush()
            oid, kind, size = git.stdout.readline().split()
            raw = git.stdout.read(int(size))
            if oid != blob or kind != b"blob" or len(raw) != int(size) or git.stdout.read(1) != b"\n":
                raise ValueError("Incomplete frozen Git package")
            with ZipFile(io.BytesIO(raw)) as pack:
                original = pack.read("Usbload.bin")
                fields = build_fields(pack.read("load.bin"), {})
                if fields[6] != original[6:8] or 4 in fields:
                    raise AssertionError("Unexpected high bytes without a clock")
            archive_hash = digest(raw)
            if archive_hash in needed:
                native[archive_hash] = raw
            archives += 1
        git.stdin.close()
    results = []
    logs = {}
    for row in labels:
        name = row["log"]
        if name not in logs:
            data = subprocess.check_output(["git", "show", REVISION + ":" + name], cwd=ROOT)
            logs[name] = json.loads(gzip.decompress(data) if data.startswith(b"\x1f\x8b") else data)
        builds = logs[name]["nativeCompilations"]
        pairs = [(a, b) for a, b in zip(builds, builds[1:])
                 if a["label"] == row["previousBuild"] and b["label"] == row["currentBuild"]]
        if len(pairs) != 1 or logs[name]["pid"] != row["pid"]:
            raise ValueError("Ambiguous or missing consecutive native builds")
        first, second = ({f["path"].lower(): f["sha256"] for f in b["files"] if "sha256" in f} for b in pairs[0])
        if [first["load.kns"], second["load.kns"]] != [row["previousArchive"], row["currentArchive"]]:
            raise ValueError("Log and archived input identities disagree")
        checked = verify_pair(native[first["load.kns"]], native[second["load.kns"]], second["usbload.bin"])
        results.append(dict(log=name, currentBuild=row["currentBuild"], **checked))
    return archives, results


def field_cases(work):
    """Use independent pre-existing capture receipts as target digests for the two later field builds."""
    names = ("native-runtime-2103.kns", "native-runtime-2115.kns", "native-01-reopen.kns")
    raw = [(work / n).read_bytes() for n in names]
    fresh = json.loads((work / "native-fresh-2115.json").read_bytes())
    reopen = json.loads((work / "native-01-reopen-verified.json").read_bytes())
    expected = (fresh["outputDifferences"]["Usbload.bin"]["sha256"][1],
                reopen["nativeArchiveComparedTo"][names[1]]["Usbload.bin"]["shaReopen"])
    rows = [verify_pair(raw[i], raw[i + 1], expected[i]) for i in range(2)]
    if not all(r["verifiedWholeFile"] for r in rows):
        raise AssertionError("Field descriptor changed")
    return raw, expected, rows


def verify_cli(archives, expected):
    """Exercise disk-only success, mismatch, midnight rollover and old-file alias rejection."""
    cli = [sys.executable, "-B", str(ROOT / "tools/rebuild_usb_metadata_fields.py")]
    with TemporaryDirectory(dir=ROOT / "build") as tmp:
        dest = Path(tmp)
        with ZipFile(io.BytesIO(archives[0])) as initial, ZipFile(io.BytesIO(archives[1])) as second:
            prior = dest / "prior.bin"
            prior.write_bytes(initial.read("Usbload.bin"))
            for item in second.infolist():
                if item.filename.lower() in {*LENGTH_FILES, "load.bin", "syspara.dat"}:
                    (dest / item.filename.lower()).write_bytes(second.read(item))
            date = datetime(*second.getinfo("load.bin").date_time).isoformat()
        args = cli + [str(dest), "--prior-descriptor", str(prior), "--preceding-load-time", date]
        good, wrong = dest / "verified.bin", dest / "wrong.bin"
        result = subprocess.check_output(args + ["--expected-sha256", expected.upper(), "--comparison-bin", str(good)])
        if json.loads(result)["verifiedSha256"] != expected or digest(good.read_bytes()) != expected:
            raise AssertionError("A published descriptor must match the external digest")
        negative = args + ["--expected-sha256", "0" * 64, "--comparison-bin", str(wrong)]
        if subprocess.run(negative, capture_output=True).returncode == 0 or wrong.exists():
            raise AssertionError("Published from wrong context")
        os.link(prior, dest / "Usbload.bin")
        conflict = subprocess.run(args + ["--comparison-bin", str(wrong)], capture_output=True)
        if conflict.returncode == 0 or b"earlier build" not in conflict.stderr or wrong.exists():
            raise AssertionError("Target alias admitted as earlier context")
    sample = b"\x33" * 1704
    midnight = sample[:4] + native_seed_word(0) + sample[8:]
    if verified_clock_candidate(sample, 86399, True, digest(midnight)) != (midnight, 0):
        raise AssertionError("Clock did not wrap at midnight")
    try:
        verified_clock_candidate(sample, 86399, False, digest(midnight))
    except ValueError as error:
        if str(error) != "No complete descriptor candidate matches the recorded SHA-256":
            raise
    else:
        raise AssertionError("An explicit second was substituted")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--field-captures", required=True, type=Path)
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    count, historical = frozen_cases()
    raw, expected, field = field_cases(args.field_captures.resolve())
    verify_cli(raw, expected[0])
    report = dict(revision=REVISION, clockHighBytesVerifiedInHistoricalArchives=count,
                  possibleSeedWords=32768, elapsedLocalSecondsChecked=86400,
                  allSecondsHaveZeroHighWord=all(native_seed_word(s)[2:] == bytes(2) for s in range(86400)),
                  historicalVerified=sum(r["verifiedWholeFile"] for r in historical),
                  historicalEarlierEstimateExact=sum(r["earlierEstimateExact"] for r in historical),
                  historicalPairs=historical, fieldPairs=field,
                  cliChecks=["verified upper-case digest", "mismatch unpublished", "prior hardlink rejected",
                             "midnight wrap", "explicit second never substituted"])
    if not report["allSecondsHaveZeroHighWord"] or count != 441 or len(historical) != 27:
        raise AssertionError("Frozen corpus or time evidence changed")
    if args.receipt:
        args.receipt.write_text(json.dumps(report, ensure_ascii=False, indent=1) + "\n", encoding="utf8")
    print(count, "clock-free field checks;", report["historicalVerified"], "of", len(historical),
          "historical transitions and both field transitions matched completely")
