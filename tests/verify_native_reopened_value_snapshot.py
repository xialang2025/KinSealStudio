"""Compare V122 value preview archive reconstruction with independent native KNRs."""
# 20261129-4 add

import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile
import zipfile
import zlib

from verify_native_drawing_drafts import ROOT, git_blob
from verify_native_reopened_scene import inspect, snapshot


FAMILIES = ("time", "number", "ascii")
LIVE = (
    ("time", "AMZ-TIME-RTC.sm"),
    ("number-limits", "AMZ-NUMBER-LIMITS.sm"),
    ("ascii", "AMZ-ASCII-READ.sm"),
)
CACHE = "child[0].text.end.1"
CACHE_FLAG = "child[0].text.end.0"
OPENED = "--native-opened-project"
REOPEN_PATH = r"Z:\value-preview\case.sm"


def unpack(archive):
    """Read a native KNR and validate the entire Qt compression envelope."""
    raw = zlib.decompress(archive[4:])
    assert struct.unpack(">I", archive[:4])[0] == len(raw)
    return raw


def compare(exe, scratch, source, original, opened_path):
    """Require the exact original source delta and byte-for-byte compressed archive."""
    before, _ = inspect(exe, scratch, source)
    after, _ = inspect(exe, scratch, unpack(original))
    assert len(before) == len(after) == 1 and before[0].keys() == after[0].keys()
    changed = {key for key in before[0] if before[0][key] != after[0][key]}
    assert changed == {CACHE}, (opened_path, changed)
    assert before[0][CACHE] == struct.pack(">d", 3.0)
    assert after[0][CACHE] == struct.pack(">d", 1.0)
    actual = snapshot(exe, scratch, source, OPENED, opened_path)
    assert actual == original, (opened_path, hashlib.sha256(actual).hexdigest(), hashlib.sha256(original).hexdigest())
    return {"openedProject": opened_path, "archiveSha256": hashlib.sha256(actual).hexdigest(), "knrExact": True}


def historical(exe, scratch):
    """Replay six independent 2026-11-12 original lifecycle and baseline archives."""
    results = []
    for family in FAMILIES:
        for kind in ("lifecycle", "native-baseline"):
            label = f"{family}-{kind}-r1"
            directory = f"docs/stage4-evidence/{family}/physical/{label}"
            compiled = directory + "/compiled/physical-native-reference"
            log = json.loads(git_blob(directory, f"native-probe-{label}.json"))
            source = git_blob(compiled, "input-native.sm")
            opened = log["workingCopyAfter"]
            assert opened["sha256"] == log["nativeCompilations"][0]["sourceSha256"] == hashlib.sha256(source).hexdigest()
            results.append(compare(exe, scratch, source, git_blob(compiled, "upLoad.knr"), opened["path"]))
    return results


def live(exe, scratch, directory):
    """Verify the three 2026-11-29 original load.kns members without accessing a device."""
    results = []
    for folder, filename in LIVE:
        source = directory / filename
        with zipfile.ZipFile(directory / f"{folder}-native-out" / "compile/load.kns") as archive:
            member, = [name for name in archive.namelist() if Path(name).name.lower() == "upload.knr"]
            original = archive.read(member)
        results.append(compare(exe, scratch, source.read_bytes(), original, str(source.resolve())))
    return results


def negatives(exe, scratch):
    """Verify that directory-only, unrelated, already normalized, and multi-root inputs are preserved."""
    source = (ROOT / "tests/fixtures/native-source/data-display/time-amz-v51.sm").read_bytes()
    before, spans = inspect(exe, scratch, source)
    for options in ((), ("--native-work-directory", r"Z:\directory-only")):
        after, _ = inspect(exe, scratch, unpack(snapshot(exe, scratch, source, *options)))
        assert after == before

    # A different cached value or nonzero flag does not belong to the observed reopen rule.
    for key, changed in ((CACHE, struct.pack(">d", 1.0)), (CACHE, struct.pack(">d", 2.0)), (CACHE_FLAG, b"\x01")):
        altered = bytearray(source)
        altered[spans["object[0]." + key]] = changed
        expected, _ = inspect(exe, scratch, altered)
        after, _ = inspect(exe, scratch, unpack(snapshot(exe, scratch, altered, OPENED, REOPEN_PATH)))
        assert after == expected

    # Give the unrelated scale text child exactly the same old cache bytes.
    unrelated = bytearray(git_blob("docs/stage4-evidence/scale/native", "scale-default.sm"))
    _, scale_spans = inspect(exe, scratch, unrelated)
    unrelated[scale_spans["object[0].child[2].text.end.1"]] = struct.pack(">d", 3.0)
    expected, _ = inspect(exe, scratch, unrelated)
    after, _ = inspect(exe, scratch, unpack(snapshot(exe, scratch, unrelated, OPENED, REOPEN_PATH)))
    assert after == expected

    # Match every preview guard except the root type with a static text root.
    static = bytearray((ROOT / "tests/fixtures/native-source/static/level3.sm").read_bytes())
    _, static_spans = inspect(exe, scratch, static)
    static[static_spans["object[0].text.end.1"]] = struct.pack(">d", 3.0)
    static[static_spans["object[0].children.count"]] = struct.pack(">I", 1)
    del static[static_spans["object[0].rectangle.type"].start:static_spans["object[0].text.type"].start]
    expected, _ = inspect(exe, scratch, static)
    assert expected[0][CACHE] == struct.pack(">d", 3.0)
    after, _ = inspect(exe, scratch, unpack(snapshot(exe, scratch, static, OPENED, REOPEN_PATH)))
    assert after == expected

    # Repeat the same root to exercise the total root count without introducing different cache fields.
    begin = spans["object[0].movable"].start
    end = spans["object[0].z"].stop
    mixed = bytearray(source[:end] + source[begin:end] + source[end:])
    mixed[spans["page.objects.count"]] = struct.pack(">I", 2)
    expected, _ = inspect(exe, scratch, mixed)
    after, _ = inspect(exe, scratch, unpack(snapshot(exe, scratch, mixed, OPENED, REOPEN_PATH)))
    assert len(after) == 2 and after == expected
    return ["ordinary", "directoryOnly", "alreadyNormalized", "otherCacheValue", "nonzeroFlag", "scale", "static", "multipleRoots"]


def main():
    """Run the pinned original cases and optional same-session archive cases."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--live-dir", type=Path)
    parser.add_argument("--receipt", type=Path)
    options = parser.parse_args()
    exe = options.exe.resolve(strict=True)
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="value-reopened-", dir=build) as space:
        scratch = Path(space)
        results = {"historical": historical(exe, scratch), "negatives": negatives(exe, scratch)}
        if options.live_dir is not None:
            results["live"] = live(exe, scratch, options.live_dir.resolve())
    if options.receipt is not None:
        options.receipt.write_text(json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: len(value) for key, value in results.items()}))


if __name__ == "__main__":
    main()
